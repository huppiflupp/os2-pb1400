// SPDX-License-Identifier: GPL-2.0-only
// main.c -- the kernel service: PC ports, PCI configuration, the trap that emulates them for tasks, the screen.
// The trap's decoder, the clock and the stand-in devices are powermac-os2's (kernel-trap.c, kernel-legacy.c), made to run
// in one piece here instead of in the kernel's gaps.
#include "dev.h"

#ifndef SCC_WAIT // 1, a test: wait for every character, as before
#define SCC_WAIT 0
#endif
#ifdef SCC_DEAD // a test: the transmitter never gets empty
#define TX_EMPTY 0
#else
#define TX_EMPTY 4
#endif
u8 scc_dead;
static void scc_put(u8 c) {
#ifdef DIAG
    diag_putc(c);
#endif
    if (scc_dead) return;
    u32 t0 = tb();
    while (!(io_rd8(0x4002) & TX_EMPTY)) if (tb() - t0 > TB_HZ / 100) { scc_dead = !SCC_WAIT; return; } // it stays silent: 10 ms a character add up to minutes
    io_wr8(0x4006, c);
}
void kputs(const char *s) { while (*s) scc_put((u8)*s++); }
void klog(const char *s, u32 v) {
    kputs(s);
    for (int i = 28; i >= 0; i -= 4) scc_put((u8)"0123456789abcdef"[v >> i & 15]);
    kputs("\r\n");
}
static u32 ones(u32 size) { return size == 1 ? 0xFF : size == 2 ? 0xFFFF : 0xFFFFFFFF; }

// --- the clock -------------------------------------------------------------------------
static u8 rtc_index, cmos[64];
static u32 rtc_base;
static u32 bcd(u32 v)
{
    return (v / 10) << 4 | (v % 10);
}

/* Seconds since boot, and the time base's position within the second. */
static u32 tb_seconds(u32 *frac)
{
    u32 hi, lo, hi2;
    do {
        __asm__ volatile("mftbu %0" : "=r"(hi));
        __asm__ volatile("mftb %0" : "=r"(lo));
        __asm__ volatile("mftbu %0" : "=r"(hi2));
    } while (hi != hi2);
    /* (hi:lo) / TB_HZ by long division, without a 64-bit divide routine. */
    u32 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        u32 bit = i >= 32 ? (hi >> (i - 32)) & 1 : (lo >> i) & 1;
        r = r << 1 | bit;
        q <<= 1;
        if (r >= TB_HZ) {
            r -= TB_HZ;
            q |= 1;
        }
    }
    *frac = r;
    return q;
}

static u32 rtc_read_reg(u32 reg)
{
    static const u8 len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    u32 frac, s = tb_seconds(&frac) + rtc_base; // since 1 January 1904, a Friday
    u32 sec = s % 60, min = s / 60 % 60, hour = s / 3600 % 24, days = s / 86400, day = days, year = 1904, mon = 0, n;
    while (day >= (n = year % 4 ? 365 : 366)) { day -= n; year++; } // 1904 to 2040: no century exception
    while (day >= (n = len[mon] + (mon == 1 && !(year % 4)))) { day -= n; mon++; }
    switch (reg) {
    case 0x00: return bcd(sec);
    case 0x02: return bcd(min);
    case 0x04: return bcd(hour);
    case 0x06: return 1 + (5 + days) % 7;
    case 0x07: return bcd(day + 1);
    case 0x08: return bcd(mon + 1);
    // IBM's bbc_gettime takes years below 70 for 20xx, but adds 160 instead of 100: 26 becomes 2086. With the tens counted on
    // from 1900 ($C6 for 2026) it adds nothing and 1900 + 126 is right, up to 2059.
    case 0x09: return (year - 1900) / 10 << 4 | (year - 1900) % 10;
    case 0x32: case 0x37: return bcd(year / 100);
    case 0x0A: return 0x26 | (frac >= TB_HZ - 2700 ? 0x80 : 0);
    case 0x0B: return 0x02;   /* 24-hour, BCD, no interrupts */
    case 0x0C: return 0x00;
    case 0x0D: return 0x80;   /* the battery is good */
    default:
        return reg < 64 ? cmos[reg] : 0xFF;
    }
}


// --- PCI configuration: a 53C810 in slot 12 (disk.c), a display adapter in slot 13 --------------
static u32 fake_810[16] = {0x00011000u, 0x02000007u, 0x01000002u, 0, 0x00FFF001u, [15] = 0x0000010Du};
static u32 fake_video[16] = {0x0003106Bu, 0x02000002u, 0x03000000u, 0, 0x0E000000u};
static u32 slot_cfg(u32 slot, u32 reg, u32 size, int store, u32 v) {
    u32 *img = slot == 12 ? fake_810 : slot == 13 ? fake_video : 0;
    if (!img) return store ? 0 : ones(size);
    if (store) {
        // a BAR keeps its address bits only, so that a size probe reads the size back; a part of one likewise
        if (reg >= 0x10 && reg < 0x14) {
            u32 sh = 8 * (reg & 3), m = ones(size) << sh, n = (img[4] & ~m) | ((v << sh) & m);
            img[4] = slot == 12 ? (n & ~0xFFu) | 1 : n & ~0xFFFFFu;
        }
        return 0;
    }
    return reg < 0x40 ? img[reg >> 2] >> 8 * (reg & 3) & ones(size) : 0;
}
// mechanism #1 addresses, from the kernel's own accessors
u32 ks_cfg_rd(u32 a, u32 size) { return (a >> 16 & 0xFF) || (a >> 8 & 7) ? ones(size) : slot_cfg(a >> 11 & 31, a & 0xFF, size, 0, 0); }
u32 ks_cfg_wr(u32 a, u32 size, u32 v) { if (!(a >> 16 & 0xFF) && !(a >> 8 & 7)) slot_cfg(a >> 11 & 31, a & 0xFF, size, 1, v); return v; }
u32 ks_find(u32 vendor, u32 device) {
    u32 id = vendor | device << 16;
    return id == fake_810[0] ? 0x80006000u : id == fake_video[0] ? 0x80006800u : 0;
}

// --- PC ports ----------------------------------------------------------------------------
static u8 lcr = 3, dll = 12, dlm, ier, mcr, scr;
static u32 com1(u32 r, int store, u32 v) { // a 16550 on the SCC's channel A
    if (store) {
        if (r == 0) { if (lcr & 0x80) dll = (u8)v; else scc_put((u8)v); }
        else if (r == 1) { if (lcr & 0x80) dlm = (u8)v; else ier = (u8)v; }
        else if (r == 3) lcr = (u8)v; else if (r == 4) mcr = (u8)v; else if (r == 7) scr = (u8)v;
        return 0;
    }
    switch (r) {
    case 0: return lcr & 0x80 ? dll : io_rd8(0x4002) & 1 ? io_rd8(0x4006) : 0;
    case 1: return lcr & 0x80 ? dlm : ier;
    case 2: return 1;
    case 3: return lcr;
    case 4: return mcr;
    case 5: return 0x60 | (io_rd8(0x4002) & 1);
    case 6: return 0xB0;
    default: return scr;
    }
}
static u8 dac[4], pal[768];
static u32 vga(u32 port, int store, u32 v) { // only the palette means anything here
    if (port == 0x3DA && !store) return dac[2] ^= 9;
    if (port == 0x3C7 && store) { dac[3] = (u8)v; dac[1] = 0; return 0; }
    if (port == 0x3C9 && !store) { v = pal[(dac[3] * 3 + dac[1]) % 768]; if (++dac[1] == 3) { dac[1] = 0; dac[3]++; } return v; }
    if (!store) return 0xFFFFFFFF;
    if (port == 0x3C8) { dac[0] = (u8)v; dac[1] = 0; }
    else if (port == 0x3C9) {
        pal[dac[0] * 3 + dac[1]] = v & 63;
        if (++dac[1] == 3) {
            u8 *p = pal + dac[0] * 3;
            io_wr8(0x20040, dac[0]);
            for (int i = 0; i < 3; i++) io_wr8(0x20042, (u8)(p[i] << 2 | p[i] >> 4));
            dac[1] = 0; dac[0]++;
        }
    }
    return 0;
}
static u32 pic_mask = 0xFFFF, icw[2], cf8;
#ifdef PORT_LOG
static u32 port_io2(u32 port, u32 size, int store, u32 v);
static u32 port_io(u32 port, u32 size, int store, u32 v) {
    static u32 l[8], lp;
    u32 r = port_io2(port, size, store, v), k = (port & 0xFFFF) << 16 | (u32)store << 15 | size << 12 | ((store ? v : r) & 0xFFF);
    if ((port & 0xFFF8) == 0x3F8) return r;
    for (u32 i = 0; i < 8; i++) if (l[i] == k) return r;
    l[lp++ & 7] = k;
    klog("port ", k);
    return r;
}
#define port_io port_io2
#endif
static u32 port_io(u32 port, u32 size, int store, u32 v) {
    port &= 0xFFFF;
    if (port - 0x3F8 < 8) return com1(port - 0x3F8, store, v);
    if ((port & ~4u) == 0x60) return kbd_port(port, store, v);
    if (port - 0x3B0 < 0x30 && port - 0x3BC > 3) return vga(port, store, v) & ones(size);
    if ((port & ~0x81u) == 0x20 && size == 1) { // the 8259s: their mask is the kernel's interrupt mask
        u32 s = port >> 7;
        if (!store) return port & 1 ? pic_mask >> 8 * s & 0xFF : 0;
        if (!(port & 1)) { if (v & 0x10) icw[s] = 3; }
        else if (icw[s]) icw[s]--;
        else { pic_mask = (pic_mask & ~(0xFFu << 8 * s)) | (v & 0xFF) << 8 * s; kbd_mask(pic_mask); }
        return 0;
    }
    if (port == 0x70) { if (store) rtc_index = v & 0x7F; return rtc_index; }
    if (port == 0x71) { if (!store) return rtc_read_reg(rtc_index); if (rtc_index >= 14 && rtc_index < 64) cmos[rtc_index] = (u8)v; return 0; }
    if ((port & ~3u) == 0x74) return 0; // PReP NVRAM: blank
    if (port == 0xCF8 && size == 4) { if (store) cf8 = v; return cf8; }
    if ((port & ~3u) == 0xCFC) {
        if (!(cf8 & 0x80000000u) || (cf8 >> 16 & 0xFF) || (cf8 >> 8 & 7)) return ones(size);
        return slot_cfg(cf8 >> 11 & 31, (cf8 & 0xFC) | (port & 3), size, store, v);
    }
    return store ? 0 : ones(size);
}
#undef port_io
u32 ks_in(u32 port, u32 size) { return port_io(port, size, 0, 0); }
void ks_out(u32 port, u32 size, u32 v) { port_io(port, size, 1, v); }

// --- the trap ---------------------------------------------------------------------------------
static u32 prep_io(u32 off, u32 size, int store, u32 v) { // off: PReP physical address - $80000000
    if (off >= 0x01000000u) return ones(size);
    if (off >= 0x00FFF000u) return disk_reg(off & 0xFFF, store, v) & ones(size);
    if (off >= 0x00800000u) {
        for (u32 b = 11; b <= 18; b++)
            if (off & 1u << b) return off >> 8 & 7 ? ones(size) : slot_cfg(b, off & 0xFF, size, store, v);
        return ones(size);
    }
    return port_io((off >> 7 & 0xFFE0) | (off & 0x1F), size, store, v) & ones(size);
}
static u32 swap(u32 v, u32 size)
{
    return size == 2 ? (v & 0xFF) << 8 | (v >> 8 & 0xFF)
                     : (v & 0xFF) << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24;
}


// Every window's pages are mapped without access, so a task's load or store faults precisely; it is decoded and done here.
// k: the D-form opcode - 32. The state: GPR n at [n], SRR0 at [32].
static int trap_do(u32 *st, u32 k, u32 rev, u32 ea, u32 rd, u32 ra) {
    u32 size = k >= 8 ? 2 : k >> 1 & 1 ? 1 : 4, off;
    if (ea - 0xF0800000u < 0x00800000u) off = ea - 0xF0800000u; // the kernel's fixed ISA window
    else {
        u32 sr, *pte;
        __asm__("mfsrin %0, %1" : "=r"(sr) : "r"(ea));
        pte = pte_lookup(sr & 0x00FFFFFF, ea >> 12 & 0xFFFF);
        if (!pte) return 0;
        off = (pte[0] & ~0xFFFu) - TRAP_BASE + (ea & 0xFFF);
        if (off >= 0x04000000u) return 0;
    }
    if (k >> 2 & 1) {
        u32 v = st[rd] & ones(size);
        prep_io(off, size, 1, rev ? swap(v, size) : v);
    } else {
        u32 v = prep_io(off, size, 0, 0);
        if (rev) v = swap(v, size);
        if (k >> 1 == 5) v = (u32)(int)(short)v;
        st[rd] = v;
    }
    if (k & 1) st[ra] = ea;
    st[32] += 4;
    return 1;
}
static int trap_insn(u32 *st) {
    u32 insn = *(volatile u32 *)st[32], op = insn >> 26, ra = insn >> 16 & 31, k, rev = 0, e = ra ? st[ra] : 0;
    if (op >= 32 && op <= 45) { k = op - 32; e += (u32)(int)(short)insn; }
    else if (op == 31) {
        u32 xo = insn >> 1 & 0x3FF;
        k = xo >> 5;
        if ((xo & 0x1F) == 22 && k >= 16 && !(k & 3)) { k -= 16; rev = 1; }
        else if ((xo & 0x1F) != 23 || k > 13) return 0;
        e += st[insn >> 11 & 31];
    } else return 0;
    return trap_do(st, k, rev, e, insn >> 21 & 31, ra);
}
// ds_slih: only protection faults, and anything in the kernel's ISA window (no BAT maps it any more)
int ks_trap(u32 *st, u32 dsisr, u32 dar) {
#ifdef DIAG
    if (!(dsisr & 0x08000000u)) diag_fault(st, dsisr, dar);
#endif
    if (!(dsisr & 0x08000000u) && dar - 0xF0800000u >= 0x00800000u) return 0;
    static u32 last;
#ifdef DIAG
    diag_traps++;
#endif
    if (trap_insn(st)) return 1;
    u32 sr, *pte;
    __asm__("mfsrin %0, %1" : "=r"(sr) : "r"(dar));
    pte = pte_lookup(sr & 0x00FFFFFF, dar >> 12 & 0xFFFF);
    if (pte && pte[0] >> 26 == TRAP_BASE >> 26 && last != st[32]) { // this one would fault for ever: say so
        last = st[32];
        klog("ksvc: no emulation at ", last);
        klog("  instruction ", *(volatile u32 *)last);
        klog("  address ", dar);
        klog("  physical ", pte[0]);
#ifdef PORT_LOG
        for (u32 i = 0; i < 40; i++) klog("  st ", st[i]);
        for (u32 i = 0; i < 24; i++) klog("  stack ", ((volatile u32 *)st[1])[i]);
#endif
    }
    return 0;
}
int ks_mcheck(u32 *st) {
#ifdef DIAG
    static u32 n;
    if (n++ < 4) diag_state("MACHINE CHECK", st);
#endif
    int r = trap_insn(st);
    if (!r) klog("ksvc: machine check at ", st[32]);
    return r;
}

// The I/O pager's PReP physical addresses.
u32 ks_iophys(u32 unused, u32 a) {
    (void)unused;
    if (a - 0xCE000000u < 0x00100000u) return INFO->phys + (a - 0xCE000000u); // the display adapter: the shadow frame buffer
    if (a >> 24 == 0x80) return TRAP_BASE + (a & 0xFFFFFF);
    if (a >> 28 == 0xA || a >> 28 == 0xC) return TRAP_BASE + 0x01000000u + (a & 0xFFFFFF); // nothing there
    return a;
}

// --- the screen --------------------------------------------------------------------------------
// OS/2 draws into the shadow; each tick compares a band of it with what was last sent and copies the difference, eight
// bytes at a time, reversed: the VRAM shows bytes in the big-endian order.
#define W 800
#define H 600
#define BAND 30
static u32 line;
static void screen(void) {
#ifdef DIAG
    int drawn = 0;
#endif
    for (u32 n = 0; n < BAND; n++) {
        u32 o = line * W;
        const volatile u32 *a = (const volatile u32 *)(KS_VIRT + o);
        volatile u32 *b = (volatile u32 *)(KS_VIRT + KS_SENT + o), *v = (volatile u32 *)(KS_VRAM + o);
        for (u32 i = 0; i < W / 4; i += 2) {
            u32 x = a[i], y = a[i + 1];
            if (x == b[i] && y == b[i + 1]) continue;
#ifdef DIAG
            drawn = 1;
#endif
            b[i] = x; b[i + 1] = y;
            __asm__ volatile("stwbrx %0,0,%2; stwbrx %1,0,%3" :: "r"(y), "r"(x), "r"(v + i), "r"(v + i + 1) : "memory");
        }
        if (++line == H) line = 0;
    }
#ifdef DIAG
    if (drawn && diag_drawn(*(volatile u32 *)KS_VIRT && *(volatile u32 *)(KS_VIRT + W * H - 4)))
        for (u32 i = 0; i < W * H; i += 4) *(volatile u32 *)(KS_VIRT + KS_SENT + i) = ~*(volatile u32 *)(KS_VIRT + i); // all again
#endif
}

// --- the kernel's calls --------------------------------------------------------------------------
void ks_init(void) { // picinit
    phys_sync(0, 0x3000); // _start copies the exception vectors there and leaves them in the data cache
    __asm__ volatile("isync; mtspr 542,%0; mtspr 543,%1; mtspr 542,%2; isync"
                     :: "r"(0), "r"(0x6000002A), "r"(KS_VRAM | 0x1E));
    // the boot menu's picture goes: colour 0 black, then the frame buffer and the record of what was sent, then 8 bits a pixel
    io_wr8(0x20040, 0);
    for (int i = 0; i < 3; i++) io_wr8(0x20042, 0);
    for (u32 i = 0; i < W * H * 2; i += 4) *(volatile u32 *)(KS_VRAM + i) = 0;
    for (u32 i = 0; i < W * H; i += 4) *(volatile u32 *)(KS_VIRT + KS_SENT + i) = 0;
    line = 0;
    io_wr8(0x20012, 3);
#ifdef DIAG
    u32 pvr, hid0, msr;
    __asm__("mfpvr %0; mfspr %1,1008; mfmsr %2" : "=r"(pvr), "=r"(hid0), "=r"(msr));
    diag_init();
    diag_hooks();
    klog("ks_init: PVR ", pvr); klog(" HID0 ", hid0); klog(" MSR ", msr);
    kputs("PMU\r\n");
#endif
    kbd_init();
#ifdef DIAG
    kputs("PMU done, clock\r\n");
#endif
    u32 t = pmu_clock();
    u32 f, up = tb_seconds(&f);
    if (t < 0xAB2BA100u) t = 0xACE3F600u; // no clock, or one that lost its time: 1 December 1995
    rtc_base = t - up;
    klog("ksvc: clock ", t);
    klog("ksvc: ready, RAM ends at ", INFO->phys);
}
int ks_vector(void) { return kbd_vector(); }
void ks_tick(u32 *st) { // hardclock's saved state: tick_hook leaves r3 alone
    kbd_tick();
    screen();
#ifdef DIAG
    diag_tick(st);
#ifdef FAULT_TEST
    static u32 n;
    if (++n == FAULT_TEST) { if (FAULT_KIND) __asm__ volatile(".long 0"); else *(volatile u32 *)0xD0000000u = 1; }
#endif
#else
    (void)st;
#endif
}
void ks_reset(void) { pmu_reset(); }
