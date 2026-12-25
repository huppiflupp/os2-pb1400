// SPDX-License-Identifier: GPL-2.0-only
// ide.c -- polled IDE behind SCSI commands, for the shim and the loader service (#included by both).
//
// The loader thinks in SCSI targets. Target 0 = internal drive (master), 1 = its slave, 3 = expansion bay master
// (the CD drive), 2 = bay slave. Disks get their few SCSI commands translated to ATA, ATAPI drives the packet itself.
// The includer defines SCSI_WORK, a 32-byte aligned area.
#include "pb.h"
#include "drive.h"

#define IDE_BASE(ch) (0x1A000u + (ch) * 0x80u)
enum { R_ERR = 1, R_CNT, R_SEC, R_CLO, R_CHI, R_DEV, R_ST, R_CTL = 14 };
enum { S_ERR = 1, S_DRQ = 8, S_DF = 0x20, S_BSY = 0x80 };
static struct drive ide_drv[4];
static uint8_t ide_bay_ok[2] = {1, 1}; // [1] set by the includer: without a module the bay ends in a machine check

static uint8_t ide_rd(unsigned ch, unsigned r) { return io_rd8(IDE_BASE(ch) + 4 * r); }
static void ide_wr(unsigned ch, unsigned r, uint8_t v) { io_wr8(IDE_BASE(ch) + 4 * r, v); }
static uint16_t ide_din(unsigned ch) { return *(volatile uint16_t *)((PB_IO + IDE_BASE(ch)) ^ 6u); }
static void ide_dout(unsigned ch, uint16_t v) { *(volatile uint16_t *)((PB_IO + IDE_BASE(ch)) ^ 6u) = v; }
static int ide_expired(uint32_t t0, uint32_t ms) { return pb_tb() - t0 > ms * (TB_HZ / 1000); }

static uint8_t ide_idle(unsigned ch, uint32_t ms) {
    uint32_t t0 = pb_tb();
    uint8_t s;
    pb_delay_us(1);
    while ((s = ide_rd(ch, R_CTL)) & S_BSY)
        if (ide_expired(t0, ms)) break;
    return s;
}
// !BSY and DRQ, or an error: DRQ counts only without BSY.
static uint8_t ide_drq(unsigned ch, uint32_t ms) {
    uint32_t t0 = pb_tb();
    pb_delay_us(1);
    for (;;) {
        uint8_t s = ide_rd(ch, R_CTL);
        if (!(s & S_BSY) && (s & (S_DRQ | S_ERR | S_DF))) return s;
        if (ide_expired(t0, ms)) return S_BSY;
    }
}
static void ide_get(unsigned ch, uint8_t *p, uint32_t n) {
    for (; n >= 2; n -= 2, p += 2) { uint16_t v = ide_din(ch); p[0] = v >> 8; p[1] = (uint8_t)v; }
    if (n) *p = ide_din(ch) >> 8;
}
static void ide_put(unsigned ch, const uint8_t *p, uint32_t n) {
    for (; n >= 2; n -= 2, p += 2) ide_dout(ch, (uint16_t)(p[0] << 8 | p[1]));
    if (n) ide_dout(ch, (uint16_t)(*p << 8));
    pb_eieio();
}
static unsigned ide_ch(int id) { return id >= 2; }
static uint8_t ide_unit(int id) { return (id == 1 || id == 2) ? 0x10 : 0; }

static void ide_identify(int id) {
    unsigned ch = ide_ch(id);
    uint8_t s;
    ide_drv[id].type = T_NONE;
    if (!ide_bay_ok[ch]) return;
    ide_wr(ch, R_DEV, 0xA0 | ide_unit(id));
    pb_delay_us(5);
    s = ide_rd(ch, R_CTL);
    if (s == 0xFF || s == 0x7F) return;
    if (ide_idle(ch, 5000) & S_BSY) return;
    int atapi = ide_rd(ch, R_CLO) == 0x14 && ide_rd(ch, R_CHI) == 0xEB;
    if (!atapi && (ide_rd(ch, R_SEC) != 1 || ide_rd(ch, R_CLO) || ide_rd(ch, R_CHI))) return;
    ide_wr(ch, R_ST, atapi ? 0xA1 : 0xEC);
    s = ide_drq(ch, 3000);
    if (!(s & S_DRQ) || (s & S_ERR)) { (void)ide_rd(ch, R_ST); return; }
    for (int i = 0; i < 256; i++) {
        uint16_t v = __builtin_bswap16(ide_din(ch)); // little-endian words
        if (i < 64) ide_drv[id].id[i] = v;
    }
    (void)ide_rd(ch, R_ST);
    if (atapi) { ide_drv[id].type = T_ATAPI; return; }
    uint16_t *w = ide_drv[id].id;
    ide_drv[id].heads = w[3];
    ide_drv[id].spt = w[6];
    ide_drv[id].lba = (w[49] & 0x200) != 0;
    ide_drv[id].sectors = ide_drv[id].lba ? w[60] | (uint32_t)w[61] << 16 : (uint32_t)w[1] * w[3] * w[6];
    if (ide_drv[id].sectors) ide_drv[id].type = T_ATA;
}

// What OS/2 may see of the disks. Built with OS2_BASE and OS2_SECTORS it is that range of the internal disk, as a disk of its
// own, and no other disk. Built without, whole disks, but never one with a Mac's partition map: OS/2's installer would take it.
static int ide_disk_rw(int id, uint32_t lba, uint32_t n, uint8_t *p, int out);
static int ide_hidden;
static void ide_range(void) {
    for (int id = 0; id < 4; id++) {
        struct drive *d = &ide_drv[id];
        if (d->type != T_ATA) continue;
#ifdef OS2_SECTORS
        if (id == 0 && d->sectors > OS2_BASE && d->sectors - OS2_BASE >= OS2_SECTORS) {
            d->base = OS2_BASE;
            d->sectors = OS2_SECTORS;
            continue;
        }
        d->type = T_NONE; // another disk, or one too small for the range
        ide_hidden = 1;
#else
        static uint8_t b[512];
        if (ide_disk_rw(id, 0, 1, b, 0) || (b[0] == 'E' && b[1] == 'R')) {
            d->type = T_NONE;
            ide_hidden = 1;
        }
#endif
    }
}

static void scsi_init(void) {
    for (unsigned ch = 0; ch < 2; ch++) {
        if (ide_bay_ok[ch]) {
            ide_wr(ch, R_DEV, 0xA0);
            pb_delay_us(5);
            ide_wr(ch, R_CTL, 6); // reset, interrupts off
            pb_delay_us(20);
            ide_wr(ch, R_CTL, 2);
            pb_delay_us(3000);
            if (ide_rd(ch, R_CTL) != 0xFF) ide_idle(ch, 5000);
        }
        // both drives right after the reset: any register write destroys the other one's signature
        ide_identify(ch ? 3 : 0);
        ide_identify(ch ? 2 : 1);
        // leave a drive selected that exists: the status of a missing one reads as busy for ever
        if (ide_bay_ok[ch]) ide_wr(ch, R_DEV, ide_drv[ch ? 3 : 0].type >= T_ATA ? 0xA0 : 0xB0);
    }
    ide_range(); // here, so that it holds for the shim and for the loader service
}

static int ide_fail(int id, uint8_t key, uint8_t asc) { ide_drv[id].sense = key; ide_drv[id].asc = asc; return 2; }

static int ide_disk_rw(int id, uint32_t lba, uint32_t n, uint8_t *p, int out) {
    unsigned ch = ide_ch(id);
    uint8_t unit = ide_unit(id);
    if (lba + n > ide_drv[id].sectors || lba + n < lba) return ide_fail(id, 5, 0x21);
    lba += ide_drv[id].base;
    while (n) {
        uint32_t k = n > 128 ? 128 : n;
        if (ide_idle(ch, 2000) & S_BSY) return -2;
        ide_wr(ch, R_DEV, 0xE0 | unit);
        if (ide_idle(ch, 2000) & S_BSY) return -2;
        if (ide_drv[id].lba) {
            ide_wr(ch, R_DEV, 0xE0 | unit | (lba >> 24 & 15));
            ide_wr(ch, R_SEC, (uint8_t)lba); ide_wr(ch, R_CLO, (uint8_t)(lba >> 8)); ide_wr(ch, R_CHI, (uint8_t)(lba >> 16));
        } else {
            uint32_t t = lba / ide_drv[id].spt, c = t / ide_drv[id].heads;
            ide_wr(ch, R_DEV, (uint8_t)(0xA0 | unit | t % ide_drv[id].heads));
            ide_wr(ch, R_SEC, (uint8_t)(lba % ide_drv[id].spt + 1)); ide_wr(ch, R_CLO, (uint8_t)c); ide_wr(ch, R_CHI, (uint8_t)(c >> 8));
        }
        ide_wr(ch, R_CNT, (uint8_t)k);
        ide_wr(ch, R_ST, out ? 0x30 : 0x20);
        for (uint32_t i = 0; i < k; i++, p += 512) {
            uint8_t s = ide_drq(ch, 15000); // a disk at rest spins up first
            if (!(s & S_DRQ) || (s & (S_ERR | S_DF))) { (void)ide_rd(ch, R_ST); return ide_fail(id, 4, 0x44); }
            if (out) ide_put(ch, p, 512); else ide_get(ch, p, 512);
        }
        if (ide_idle(ch, 15000) & (S_BSY | S_ERR | S_DF)) { (void)ide_rd(ch, R_ST); return ide_fail(id, 4, 0x44); }
        (void)ide_rd(ch, R_ST);
        lba += k; n -= k;
    }
    return 0;
}

static int ide_disk(int id, const uint8_t *c, uint32_t buf, uint32_t len, int out) {
    uint8_t b[36];
    uint32_t n = 0, last = ide_drv[id].sectors - 1;
    for (unsigned i = 0; i < sizeof b; i++) b[i] = 0;
    switch (c[0]) {
    case 0x00: case 0x1B: case 0x2F: case 0x35: return 0;
    case 0x03: b[0] = 0x70; b[2] = ide_drv[id].sense; b[7] = 10; b[12] = ide_drv[id].asc; ide_drv[id].sense = ide_drv[id].asc = 0; n = 18; break;
    case 0x12:
        b[2] = b[3] = 2; b[4] = 31;
        for (int i = 0; i < 24; i++) { uint16_t w = ide_drv[id].id[27 + i / 2]; b[8 + i] = i & 1 ? (uint8_t)w : w >> 8; }
        for (int i = 0; i < 4; i++) { uint16_t w = ide_drv[id].id[23 + i / 2]; b[32 + i] = i & 1 ? (uint8_t)w : w >> 8; }
        n = 36; break;
    case 0x25: b[0] = last >> 24; b[1] = (uint8_t)(last >> 16); b[2] = (uint8_t)(last >> 8); b[3] = (uint8_t)last; b[6] = 2; n = 8; break;
    case 0x08: case 0x0A: return ide_disk_rw(id, (c[1] & 31u) << 16 | c[2] << 8 | c[3], c[4] ? c[4] : 256, (uint8_t *)buf, out);
    case 0x28: case 0x2A: return ide_disk_rw(id, (uint32_t)c[2] << 24 | c[3] << 16 | c[4] << 8 | c[5], c[7] << 8 | c[8], (uint8_t *)buf, out);
    default: return ide_fail(id, 5, 0x20);
    }
    for (uint32_t i = 0; i < len; i++) ((volatile uint8_t *)buf)[i] = i < n ? b[i] : 0;
    return 0;
}

static int ide_packet(int id, const uint8_t *cdb, unsigned cdblen, uint32_t buf, uint32_t len, int out) {
    unsigned ch = ide_ch(id);
    uint8_t *p = (uint8_t *)buf, pk[12], s;
    if (ide_idle(ch, 5000) & S_BSY) return -2;
    ide_wr(ch, R_DEV, 0xA0 | ide_unit(id));
    if (ide_idle(ch, 5000) & S_BSY) return -2;
    uint32_t lim = len > 0xF800 ? 0xF800 : len;
    ide_wr(ch, R_ERR, 0); ide_wr(ch, R_CLO, (uint8_t)lim); ide_wr(ch, R_CHI, (uint8_t)(lim >> 8));
    ide_wr(ch, R_ST, 0xA0);
    s = ide_drq(ch, 3000);
    if (!(s & S_DRQ)) { (void)ide_rd(ch, R_ST); return -2; }
    for (unsigned i = 0; i < 12; i++) pk[i] = i < cdblen ? cdb[i] : 0;
    ide_put(ch, pk, 12);
    for (;;) {
        uint32_t t0 = pb_tb();
        pb_delay_us(2);
        // done only when the drive says so (interrupt reason: status phase); right after the packet it may show neither
        // BSY nor DRQ yet
        while (((s = ide_rd(ch, R_CTL)) & S_BSY) || (!(s & (S_DRQ | S_ERR)) && (ide_rd(ch, R_CNT) & 3) != 3))
            if (ide_expired(t0, 20000)) return -2;
        if (!(s & S_DRQ)) break;
        uint32_t n = ide_rd(ch, R_CLO) | ide_rd(ch, R_CHI) << 8, k = n < len ? n : len;
        if (!n) return -2;
        if (out) ide_put(ch, p, k); else ide_get(ch, p, k);
        p += k; len -= k; n -= k;
        for (; n > 1; n -= 2) { if (out) ide_dout(ch, 0); else (void)ide_din(ch); }
    }
    (void)ide_rd(ch, R_ST);
    return s & S_ERR ? 2 : 0;
}

// One command: the SCSI status byte (0 good, 2 check condition), -1 no such drive, -2 any other failure.
static int scsi_cmd(int id, const uint8_t *cdb, unsigned cdblen, uint32_t buf, uint32_t len, int out) {
    if (id < 0 || id > 3 || ide_drv[id].type < T_ATA) return -1;
    return ide_drv[id].type == T_ATA ? ide_disk(id, cdb, buf, len, out) : ide_packet(id, cdb, cdblen, buf, len, out);
}
#define SCSI_SENSE (SCSI_WORK + 0x200) // 32 bytes: sense data, capacity, inquiry

// A command with the retries a fresh target needs (unit attention after
// reset, a CD spinning up): the status, or a negative error.
static int scsi_do(int id, const uint8_t *cdb, unsigned cdblen, uint32_t buf, uint32_t len, int out) {
    int st = -2;
    for (int tries = 0; tries < 8; tries++) {
        st = scsi_cmd(id, cdb, cdblen, buf, len, out);
        if (st == 0 || st == -1)
            return st;
        if (st == 2) {
            static const uint8_t sense[6] = {0x03, 0, 0, 0, 18, 0};
            scsi_cmd(id, sense, 6, SCSI_SENSE, 18, 0);
            // Not ready, becoming ready (a CD spinning up): give it time.
            const volatile uint8_t *s = (const volatile uint8_t *)SCSI_SENSE;
            if ((s[2] & 0x0F) == 2)
                pb_delay_us(500000);
        }
    }
    return st;
}

static uint32_t scsi_be32(const volatile uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// READ CAPACITY: the last block and the block size.  0 on success.
static int scsi_capacity(int id, uint32_t *last, uint32_t *bs) {
    static const uint8_t cap[10] = {0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    if (scsi_do(id, cap, 10, SCSI_SENSE, 8, 0) != 0)
        return -1;
    const volatile uint8_t *c = (const volatile uint8_t *)SCSI_SENSE;
    *last = scsi_be32(c);
    *bs = scsi_be32(c + 4);
    return 0;
}

// READ(10) / WRITE(10) of whole blocks, straight to or from `buf`.  0 on success.
static int scsi_rw10(int id, uint32_t lba, uint32_t nblk, uint32_t bs, uint32_t buf, int out) {
    while (nblk) {
        uint32_t n = nblk;
        if (n * bs > 0x10000u)
            n = 0x10000u / bs;
        uint8_t c[10] = {out ? 0x2A : 0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8),
                         (uint8_t)lba, 0, (uint8_t)(n >> 8), (uint8_t)n, 0};
        if (scsi_do(id, c, 10, buf, n * bs, out) != 0)
            return -1;
        lba += n;
        nblk -= n;
        buf += n * bs;
    }
    return 0;
}
