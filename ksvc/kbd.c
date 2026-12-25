// SPDX-License-Identifier: GPL-2.0-only
// kbd.c -- the 8042 OS/2 drives, on the PowerBook's keyboard and trackpad behind the PMU.
// The 8042's side is powermac-os2's kernel-adb.c (there on Cuda): scan codes, answers, one IRQ line for keyboard (1) and
// mouse (12) with VIA timer 2 raising it while a byte waits. The PMU's side follows winnt-pb1400 and beos-pb1400.
#include "dev.h"

#define V1(r) ((r) * 0x200u)
#define PB 0x2000u
#define DDR 0x2400u
#define ICR 0x2A003u
enum { T2CL = 8, T2CH, SR, ACR, IFR = 13, IER };
#define CB1 0x10
#define IF_T2 0x20
#define IN_INTR (*(volatile u32 *)0xF0173DE8u) /* the kernel's in-interrupt flag */

static struct { u16 q[32]; u8 head, tail, cmd, next, aux, irqs; u32 last, idle; } k;
static const u8 adb_set1[128] = {
    0x1E, 0x1F, 0x20, 0x21, 0x23, 0x22, 0x2C, 0x2D, 0x2E, 0x2F, 0x56, 0x30, 0x10, 0x11, 0x12, 0x13,
    0x15, 0x14, 0x02, 0x03, 0x04, 0x05, 0x07, 0x06, 0x0D, 0x0A, 0x08, 0x0C, 0x09, 0x0B, 0x1B, 0x18,
    0x16, 0x1A, 0x17, 0x19, 0x1C, 0x26, 0x24, 0x28, 0x25, 0x27, 0x2B, 0x33, 0x35, 0x31, 0x32, 0x34,
    0x0F, 0x39, 0x29, 0x0E, 0x9C, 0x01, 0x1D, 0x38, 0x2A, 0x3A, 0x38, 0xCB, 0xCD, 0xD0, 0xC8, 0x00,
    0x00, 0x53, 0x00, 0x37, 0x00, 0x4E, 0x00, 0x45, 0x00, 0x00, 0x00, 0xB5, 0x9C, 0x00, 0x4A, 0x00,
    0x00, 0x0D, 0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x00, 0x48, 0x49, 0x00, 0x00, 0x00,
    0x3F, 0x40, 0x41, 0x3D, 0x42, 0x43, 0x00, 0x57, 0x00, 0xB7, 0x00, 0x46, 0x00, 0x44, 0x00, 0x58,
    0x00, 0x00, 0xD2, 0xC7, 0xC9, 0xD3, 0x3E, 0xCF, 0x3C, 0xD1, 0x3B, 0x36, 0xB8, 0x9D, 0x00, 0x00,
};

static void put(u32 v)
{
    u8 t = (k.tail + 1) & 31;
    if (t != k.head) {
        k.q[k.tail] = (u16)v;
        k.tail = t;
    }
}

/* Free places in the queue: a mouse packet goes in whole or not at all. */
static inline u32 room(void)
{
    return (u32)(k.head - k.tail - 1) & 31;
}

/* The next byte would interrupt: there is one, and the command byte has its
 * interrupt on (bit 0 the keyboard's, bit 1 the mouse's). */
static inline int raised(void)
{
    return k.head != k.tail && (k.cmd & (k.q[k.head] & 0x100 ? 2 : 1));
}

/* Whether the reader at hand may have the next byte (see the top). */
static inline int visible(void)
{
    if (k.head == k.tail)
        return 0;
    if (!IN_INTR)
        return 1;
    return raised() && !(k.q[k.head] & 0x100) == !k.aux;
}


// --- the PMU ---------------------------------------------------------------------
static int wait_ack(int active) { // at most 50 ms
    u32 t0 = tb();
    while (((io_rd8(PB) & 2) == 0) != active)
        if (tb() - t0 > TB_HZ / 20) return -1;
    return 0;
}
static int strobe(void) {
    int e;
    io_wr8(PB, io_rd8(PB) & ~4);
    e = wait_ack(1);
    io_wr8(PB, io_rd8(PB) | 4);
    return e ? e : wait_ack(0);
}
static int out(u32 b) { io_wr8(V1(ACR), io_rd8(V1(ACR)) | 0x1C); io_wr8(V1(SR), (u8)b); return strobe(); }
static int in(u8 *b) {
    int e;
    io_wr8(V1(ACR), (io_rd8(V1(ACR)) & ~0x10) | 0x0C);
    (void)io_rd8(V1(SR));
    e = strobe();
    *b = io_rd8(V1(SR));
    return e;
}
// a command: n bytes d (sendlen: their count first); rn bytes back, or -1: the PMU says how many. Their number, or -1.
static int pmu(u32 cmd, int sendlen, int n, const u8 *d, int rn, u8 *r) {
    u8 l;
    if (wait_ack(0) || out(cmd) || (sendlen && out((u32)n))) return -1;
    for (int i = 0; i < n; i++) if (out(d[i])) return -1;
    if (rn < 0) { if (in(&l)) return -1; rn = l; }
    for (int i = 0; i < rn; i++) { if (in(&l)) return -1; if (i < 16) r[i] = l; }
    return rn > 16 ? 16 : rn;
}
static void key(u8 c) {
    u8 s = c == 0xFF ? 0 : adb_set1[c & 0x7F];
    if (!s) return;
    if (s & 0x80) put(0xE0);
    put((s & 0x7F) | (c & 0x80));
}
static void collect(void) {
    u8 r[16];
    for (int i = 0; i < 8; i++) {
        io_wr8(V1(IFR), CB1);
        int n = pmu(0x78, 0, 0, 0, -1, r);
        if (n < 1 || !r[0]) return;
        if (!(r[0] & 0x10) || n < 4) continue; // {cause, ADB command, data...}
        if (r[1] >> 4 == 2) { key(r[2]); key(r[3]); }
        else if (r[1] >> 4 == 3 && (k.cmd & 2) && room() >= 3) { // only while its interrupt is on: it would hold up the keys
            int dy = (int)(signed char)(r[2] << 1) >> 1, dx = (int)(signed char)(r[3] << 1) >> 1;
            put(0x108 | !(r[2] & 0x80) | (dx < 0) << 4 | (-dy < 0) << 5);
            put(0x100 | (dx & 0xFF));
            put(0x100 | (-dy & 0xFF));
        }
    }
}
u32 pmu_clock(void) { u8 r[16]; return pmu(0x38, 0, 0, 0, 4, r) == 4 ? (u32)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3] : 0; }
void pmu_reset(void) { pmu(0xD0, 0, 0, 0, 0, 0); for (;;) ; }

void kbd_init(void) {
    static const u8 mask[1] = {0x50}, poll[4] = {0, 0x86, 0, 0x0C}; // ADB and environment; keyboard and trackpad
    io_wr8(PB, io_rd8(PB) | 4);
    io_wr8(DDR, io_rd8(DDR) | 4);
    io_wr8(V1(IER), 0x7F);
    io_wr8(V1(ACR), io_rd8(V1(ACR)) & ~0x20); // timer 2: one shot
    io_wr8(0x3C00, 0x7F);                     // nothing from the pseudo-VIA2: the disks are polled
    io_wr8(ICR, 0x80);
    if (pmu(0x70, 0, 1, mask, 0, 0) < 0 || pmu(0x20, 1, 4, poll, 0, 0) < 0) kputs("ksvc: no answer from the PMU\r\n");
    collect();
    k.last = tb();
}

static void collect_flagged(void) { if (io_rd8(V1(IFR)) & CB1) collect(); }

// --- the interrupt line ----------------------------------------------------------------
// VIA1 is the only enabled source. Whitney latches edges: sources off, acknowledge, on again, so that anything still
// pending makes a new one.
static void sources(int on) {
    if (on && k.irqs) io_wr8(V1(IER), 0x80 | CB1 | (raised() ? IF_T2 : 0));
    else io_wr8(V1(IER), 0x7F);
}
static void kbd_line(void) {
    if (raised()) {
        io_wr8(V1(T2CL), 0x20);
        io_wr8(V1(T2CH), 0);
        if (k.irqs) io_wr8(V1(IER), 0x80 | IF_T2);
    } else {
        io_wr8(V1(IER), IF_T2);
        (void)io_rd8(V1(T2CL));
    }
}
void kbd_mask(u32 pic) { k.irqs = (u8)(!(pic & 2) | !(pic & 0x1000) << 1); sources(1); }

// The kernel's 8259-style interrupt number for the interrupt just taken: 1, 12, or -1 for none.
int kbd_vector(void) {
    u8 f = io_rd8(V1(IFR)) & (CB1 | IF_T2);
    sources(0);
    io_wr8(ICR, 0x80);
    (void)io_rd8(ICR);
    if (f & CB1) collect();
    if (f & IF_T2) (void)io_rd8(V1(T2CL));
    sources(1);
    if (!raised()) return -1;
    k.aux = (k.q[k.head] & 0x100) != 0;
    if (!(k.irqs & (k.aux ? 2 : 1))) return -1;
    return k.aux ? 12 : 1;
}
// From the clock. A lost edge would silence the PMU for good: look at its flag every tick, and ask twice a second.
void kbd_tick(void) {
    u32 t = tb();
    if ((io_rd8(V1(IFR)) & CB1) || t - k.last > TB_HZ / 2) { k.last = t; collect(); }
    if (k.head != k.tail) kbd_line();
}

/* An access to port $60 or $64. */
static u32 port_access(u32 port, int store, u32 v)
{
    if (!store) {
        if (port == 0x64) {
            if (k.head == k.tail)
                collect_flagged();
            if (!visible())
                return 0x14;
            return 0x15 | (k.q[k.head] & 0x100) >> 3;
        }
        if (!visible())
            return 0;
        v = k.q[k.head] & 0xFF;
        k.head = (k.head + 1) & 31;
        return v;
    }
    v &= 0xFF;
    if (port == 0x64) {                                 /* a controller command */
        k.next = 0;
        if (v == 0x20)
            put(k.cmd);
        else if (v == 0x60 || v == 0xD4)
            k.next = (u8)v;
        else if (v == 0xAA)
            put(0x55);
        else if (v == 0xAB || v == 0xA9)
            put(0x00);
        return 0;
    }
    if (k.next == 0x60) {                               /* the command byte */
        k.cmd = (u8)v;
        k.next = 0;
        return 0;
    }
    u32 aux = k.next == 0xD4 ? 0x100 : 0;
    k.next = 0;
    put(aux | 0xFA);                                    /* the device acknowledges */
    if (v == 0xFF) {                                    /* reset: passed */
        put(aux | 0xAA);
        if (aux)
            put(0x100);
    } else if (v == 0xF2) {                             /* identify */
        put(aux);
        if (!aux) {
            put(0xAB);
            put(0x41);
        }
    } else if (v == 0xE9 && aux) {                      /* the mouse's status: */
        put(0x120);                                     /* stream mode, reporting, no button */
        put(0x102);                                     /* 4 counts/mm */
        put(0x164);                                     /* 100 reports/s */
    }
    return 0;
}

u32 kbd_port(u32 port, int store, u32 v) {
    v = port_access(port, store, v);
    kbd_line();
    return v;
}
