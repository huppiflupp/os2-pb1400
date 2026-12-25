// SPDX-License-Identifier: GPL-2.0-only
// disk.c -- the registers of the stand-in SCSI adapter: SCSI commands on the PowerBook's IDE channels.
//
// OS/2's NCR driver (patches/src/dd-scsi-pb.c) runs a command as a thread that polls these registers (emulated by the trap,
// offsets in its page $80FFF000). Nothing here waits: every access does at most one block of PIO.
//   +$00 w  target | lun << 8 | CDB length << 16: a new command     +$04, +$08, +$0C w  the CDB
//   +$10 w  go                                                    +$14 r  the state, see DS_*
//   +$18 w  physical address for the next piece of data        +$1C w  its length: moves it (at most what DS_DATA offers)
#include "ksvc.h"
#include "dev.h"
#include "drive.h"

#define DS_BUSY 0x10000u
#define DS_DATA 0x20000u   /* low half: bytes that can move now */
#define DS_DONE 0x40000u   /* low byte: the SCSI status */
#define DS_NODEV 0x80000u
#define DS_FAIL 0x100000u
#define IDE_BASE(ch) (0x1A000u + (ch) * 0x80u)
enum { R_ERR = 1, R_CNT, R_SEC, R_CLO, R_CHI, R_DEV, R_ST, R_CTL = 14 };
enum { S_ERR = 1, S_DRQ = 8, S_DF = 0x20, S_BSY = 0x80 };
enum { IDLE, SELECT, ISSUE, SECTOR, ENDING, PACKET, PDATA, REPLY, DONE, NODEV, FAIL };

static struct {
    u8 state, id, lun, cdblen, status, out, mine, pad;
    u32 cdb[3], lba, left, avail, pa, t0, limit, rpos, rlen;
} c;
static u8 buf[2048] __attribute__((aligned(32)));
extern void phys_copy(u32 to, u32 from, u32 n);

#define CH (c.id >= 2)
#define UNIT ((c.id == 1 || c.id == 2) ? 0x10 : 0)
#define DRV (&INFO->drv[c.id])
static u8 rd(u32 r) { return io_rd8(IDE_BASE(CH) + 4 * r); }
static void wr(u32 r, u32 v) { io_wr8(IDE_BASE(CH) + 4 * r, (u8)v); }
#define DATA (*(volatile u16 *)((KS_IO + IDE_BASE(CH)) ^ 6u))
#define CDB(n) (((u8 *)c.cdb)[n])

static void wait(u32 state, u32 sec) { c.state = (u8)state; c.t0 = tb(); c.limit = sec * TB_HZ; delay_us(1); }
static void done(u32 st) { c.state = DONE; c.status = (u8)st; }
static void refuse(u32 key, u32 asc) { DRV->sense = (u8)key; DRV->asc = (u8)asc; done(2); }
static void reply(u32 n) {
    u32 alloc = CDB(0) == 0x25 ? 8 : CDB(4);
    c.rpos = 0; c.rlen = n < alloc ? n : alloc; c.out = 0;
    if (c.rlen) c.state = REPLY; else done(0);
}
static void words(u32 to, u32 from, u32 n) {
    for (u32 i = 0; i < n; i++) { u16 w = DRV->id[from + i / 2]; buf[to + i] = i & 1 ? (u8)w : w >> 8; }
}

static void disk(void) {
    struct drive *d = DRV;
    u32 op = CDB(0), last = d->sectors - 1, n;
    for (u32 i = 0; i < 64; i++) buf[i] = 0;
    switch (op) {
    case 0x00: case 0x01: case 0x0B: case 0x15: case 0x16: case 0x17: case 0x1B: case 0x1E: case 0x2B: case 0x2F: case 0x35: done(0); return;
    case 0x03: buf[0] = 0x70; buf[2] = d->sense; buf[7] = 10; buf[12] = d->asc; d->sense = d->asc = 0; reply(18); return;
    case 0x12: buf[2] = buf[3] = 2; buf[4] = 31; words(8, 27, 24); words(32, 23, 4); reply(36); return;
    case 0x1A: // the two geometry pages, 64 heads and 32 sectors, as SCSI disks of the time answer
        buf[3] = 8; buf[5] = (u8)(d->sectors >> 16); buf[6] = (u8)(d->sectors >> 8); buf[7] = (u8)d->sectors; buf[10] = 2;
        n = CDB(2) & 0x3F;
        if (n == 3) { buf[12] = 3; buf[13] = 22; buf[12 + 11] = 32; buf[12 + 12] = 2; buf[12 + 15] = 1; n = 24; }
        else if (n == 4) { u32 cyl = d->sectors / 2048; buf[12] = 4; buf[13] = 22; buf[14] = (u8)(cyl >> 16); buf[15] = (u8)(cyl >> 8); buf[16] = (u8)cyl; buf[17] = 64; n = 24; }
        else n = 0;
        buf[0] = (u8)(11 + n); reply(12 + n); return;
    case 0x25: buf[0] = last >> 24; buf[1] = (u8)(last >> 16); buf[2] = (u8)(last >> 8); buf[3] = (u8)last; buf[6] = 2; reply(8); return;
    case 0x08: case 0x0A: c.lba = (CDB(1) & 31u) << 16 | CDB(2) << 8 | CDB(3); c.left = CDB(4) ? CDB(4) : 256; break;
    case 0x28: case 0x2A: case 0x2E: c.lba = (u32)CDB(2) << 24 | CDB(3) << 16 | CDB(4) << 8 | CDB(5); c.left = CDB(7) << 8 | CDB(8); break;
    default: refuse(5, 0x20); return;
    }
    if (c.lba + c.left > d->sectors || c.lba + c.left < c.lba) { refuse(5, 0x21); return; }
    if (!c.left) { done(0); return; }
    c.lba += d->base;
    c.out = op == 0x0A || op == 0x2A || op == 0x2E;
    wait(SELECT, 5);
}

static void go(void) {
    c.mine = 0;
#ifdef DISK_LOG
    klog("cdb ", (u32)c.id << 28 | (u32)(CDB(0) & 0x3F) << 21 | (CDB(1) & 31) << 16 | CDB(2) << 8 | CDB(3));
#endif
    if (c.id > 3 || DRV->type < T_ATA) { c.state = NODEV; return; }
    if (c.lun) {
        for (u32 i = 0; i < 36; i++) buf[i] = 0;
        buf[0] = 0x7F; buf[4] = 31;
        if (CDB(0) == 0x12) reply(36); else refuse(5, 0x25);
        return;
    }
    if (DRV->type == T_ATA) { disk(); return; }
    if (CDB(0) == 0x1A || CDB(0) == 0x15) { refuse(5, 0x20); return; } // no 6-byte mode commands on ATAPI
    if (CDB(0) == 0x03 && DRV->sense) { // the refusal was ours: the drive has no sense data for it
        for (u32 i = 0; i < 18; i++) buf[i] = 0;
        buf[0] = 0x70; buf[2] = DRV->sense; buf[7] = 10; buf[12] = DRV->asc; DRV->sense = DRV->asc = 0;
        reply(18); return;
    }
    DRV->sense = DRV->asc = 0;
    if (CDB(0) == 0x08) { // READ(6) -> READ(10)
        u32 n = CDB(4) ? CDB(4) : 256, b1 = CDB(1) & 31, b2 = CDB(2), b3 = CDB(3);
        CDB(0) = 0x28; CDB(1) = 0; CDB(2) = 0; CDB(3) = (u8)b1; CDB(4) = (u8)b2; CDB(5) = (u8)b3; CDB(6) = 0; CDB(7) = (u8)(n >> 8); CDB(8) = (u8)n; CDB(9) = 0; c.cdblen = 10;
    }
    wait(SELECT, 10);
}

static void issue(void) { // ATA: the next up to 256 sectors
    u32 k = c.left > 256 ? 256 : c.left, l = c.lba;
    struct drive *d = DRV;
    if (d->lba) { wr(R_DEV, 0xE0 | UNIT | (l >> 24 & 15)); wr(R_SEC, l); wr(R_CLO, l >> 8); wr(R_CHI, l >> 16); }
    else { u32 t = l / d->spt; wr(R_DEV, 0xA0 | UNIT | t % d->heads); wr(R_SEC, l % d->spt + 1); wr(R_CLO, t / d->heads); wr(R_CHI, t / d->heads >> 8); }
    wr(R_CNT, k);
    wr(R_ST, c.out ? 0x30 : 0x20);
    c.rlen = k; // sectors of this command still to come
    wait(SECTOR, 20);
}

static u32 state(void) {
    u8 s;
    u32 late = tb() - c.t0 > c.limit;
    switch (c.state) {
    case SELECT:
        // the other drive of the channel may be selected and absent: its status means nothing
        wr(R_DEV, 0xA0 | UNIT);
        wait(ISSUE, 5);
        return DS_BUSY;
    case ISSUE:
        if (rd(R_CTL) & S_BSY) break;
        if (DRV->type == T_ATA) { issue(); return DS_BUSY; }
        wr(R_ERR, 0); wr(R_CLO, 0); wr(R_CHI, 0x80); // 32 KB a burst
        wr(R_ST, 0xA0);
        wait(PACKET, 5);
        return DS_BUSY;
    case SECTOR:
        if (c.avail) return DS_DATA | c.avail;
        s = rd(R_CTL);
        if (s & S_BSY) break;
        if (s & (S_ERR | S_DF)) { (void)rd(R_ST); refuse(4, 0x44); goto end; }
        if (!(s & S_DRQ)) break;
        c.avail = 512;
        return DS_DATA | 512;
    case ENDING:
        s = rd(R_CTL);
        if (s & S_BSY) break;
        (void)rd(R_ST);
        if (s & (S_ERR | S_DF)) { refuse(4, 0x44); goto end; }
        if (c.left) { issue(); return DS_BUSY; }
        done(0);
        goto end;
    case PACKET:
        s = rd(R_CTL);
        if ((s & S_BSY) || !(s & (S_DRQ | S_ERR))) break;
        if (!(s & S_DRQ)) { (void)rd(R_ST); done(2); goto end; }
        for (u32 i = 0; i < 12; i += 2) DATA = (u16)(i < c.cdblen ? CDB(i) << 8 | (i + 1 < c.cdblen ? CDB(i + 1) : 0) : 0);
        eieio();
        c.left = 0;
        wait(PDATA, 60);
        delay_us(1);
        return DS_BUSY;
    case PDATA:
        if (c.left) return DS_DATA | (c.avail = c.left > 2048 ? 2048 : c.left);
        s = rd(R_CTL);
        if (s & S_BSY) break;
        if (s & S_DRQ) {
            c.out = !(rd(R_CNT) & 2);
            c.left = rd(R_CLO) | rd(R_CHI) << 8;
            if (!c.left) goto fail;
            return DS_BUSY;
        }
        if (!(s & S_ERR) && (rd(R_CNT) & 3) != 3) break;
        (void)rd(R_ST);
        done(s & S_ERR ? 2 : 0);
        goto end;
    case REPLY: return DS_DATA | (c.avail = c.rlen - c.rpos);
    default: goto end;
    }
    if (!late) return DS_BUSY;
fail:
    c.state = FAIL;
    klog("ksvc: drive timeout, status ", rd(R_CTL));
    wr(R_CTL, 6); delay_us(20); wr(R_CTL, 2);
end:
#ifdef DISK_LOG
    if (!c.mine) { c.mine = 1; if (c.state != DONE || c.status) klog("  end ", (u32)c.state << 8 | c.status); }
#endif
    return c.state == DONE ? DS_DONE | c.status : c.state == NODEV ? DS_NODEV : DS_FAIL;
}

// n bytes of what DS_DATA offered, to or from pa; pa 0: nowhere (the driver has no room for them)
static void move(u32 pa, u32 n) {
    u32 self = INFO->phys + (u32)buf - KS_VIRT, k;
    if (n > c.avail) n = c.avail;
    if (!n) return;
#ifdef DIAG
    diag_disk++;
#endif
    if (c.state == REPLY) {
        if (pa) { phys_copy(pa, self + c.rpos, n); phys_sync(pa, n); }
        c.rpos += n; c.avail = 0;
        if (c.rpos >= c.rlen) done(0);
        return;
    }
    k = (n + 1) & ~1u;
    volatile u16 *d = &DATA;
    if (c.out) {
        if (pa) phys_copy(self, pa, n); else for (u32 i = 0; i < n; i++) buf[i] = 0;
        for (u32 i = 0; i < k; i += 2) *d = (u16)(buf[i] << 8 | buf[i + 1]);
        eieio();
    } else {
        for (u32 i = 0; i < k; i += 2) { u16 v = *d; buf[i] = v >> 8; buf[i + 1] = (u8)v; }
        if (pa) { phys_copy(pa, self, n); phys_sync(pa, n); }
    }
#ifdef DISK_LOG
    { u32 a = 0; for (u32 i = 0; i < n; i++) a = a * 31 + buf[i]; klog("  pa ", pa); klog("  n  ", n); klog("  sum ", a); }
#endif
    c.avail -= k;
    if (c.state == PDATA) { c.left -= k; c.avail = 0; if (!c.left) wait(PDATA, 60); return; }
    if (c.avail) return;
    c.left--; c.lba++;
    if (--c.rlen) wait(SECTOR, 20); else wait(ENDING, 20);
}

u32 disk_reg(u32 o, int store, u32 v) {
    if (!store) return o == 0x14 ? state() : 0;
    switch (o) {
    case 0x00: c.state = IDLE; c.avail = 0; c.id = (u8)v; c.lun = (u8)(v >> 8); c.cdblen = (u8)(v >> 16); c.cdb[0] = c.cdb[1] = c.cdb[2] = 0; break;
    case 0x04: case 0x08: case 0x0C: c.cdb[o / 4 - 1] = v; break;
    case 0x10: go(); break;
    case 0x18: c.pa = v; break;
    case 0x1C: move(c.pa, v); break;
    }
    return 0;
}
