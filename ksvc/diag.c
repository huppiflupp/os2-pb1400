// SPDX-License-Identifier: GPL-2.0-only
// diag.c -- DIAG builds: everything the serial console would show, on the screen (50 x 16, characters of 16 x 32), and a
// status line from the clock: is it alive, and where was it interrupted. The PowerBook's serial port is silent.
#include "dev.h"
#ifdef DIAG
#include "font.h"
#define COLS 50
#define ROWS 16
static u32 cx, cy, top, off, ticks;
u32 diag_traps, diag_disk;
static void cell(u32 x, u32 y, u32 ch) {
    const u8 *g = font8x16[ch - 32 < 95 ? ch - 32 : 0];
    for (u32 r = 0; r < 32; r++) {
        u32 a = KS_VRAM + (y * 32 + r) * 800 + x * 16, b = g[r >> 1];
        for (u32 i = 0; i < 4; i++, b <<= 2)
            *(volatile u32 *)((a + 4 * i) ^ 4) = (b & 0x80 ? 0xFFFF0000u : 0) | (b & 0x40 ? 0xFFFFu : 0);
    }
}
static void newline(void) {
    if (++cy >= ROWS) cy = top;
    cx = 0;
    for (u32 n = 0, y = cy; n < 2; n++) {
        for (u32 x = 0; x < COLS; x++) cell(x, y, ' ');
        if (++y >= ROWS) y = top;
    }
}
void diag_putc(u32 c) {
    if (off) return;
    if (c == '\n') { if (cx) newline(); return; }
    if (c == '\t') c = ' ';
    if (c < 32 || c > 126) return;
    if (cx >= COLS) newline();
    cell(cx++, cy, c);
}
void diag_init(void) {
    io_wr8(0x20040, 1);
    for (u32 i = 0; i < 255 * 3; i++) io_wr8(0x20042, 0xFF);
    cx = cy = 0;
}
// OS/2 draws: leave it the upper part (its logo), and all of it once the desktop fills the corners
int diag_drawn(u32 corner) {
    if (!top) { top = 12; if (cy < top) { cy = top - 1; newline(); } }
    if (!corner || off) return 0;
    return off = 1;
}
static u32 row;
static u32 num(u32 x, char name, u32 v, int digits) {
    cell(x++, row, (u8)name);
    while (digits--) cell(x++, row, (u8)"0123456789ABCDEF"[v >> 4 * digits & 15]);
    return x + 1;
}
void diag_tick(u32 *st) {
    if (off || (++ticks & 15)) return;
    row = 17;
    u32 x = num(0, 'T', ticks, 5);
    x = num(x, 'P', st[32], 8);
    x = num(x, 'M', st[33], 4);
    x = num(x, 'E', diag_traps, 6);
    x = num(x, 'D', diag_disk, 5);
    cell(x, row, scc_dead ? 'S' : 's');
}
// the last data fault in kernel mode, on a line of its own: most are resolved, one that is not is the end
void diag_fault(u32 *st, u32 dsisr, u32 dar) {
    if (off || (st[33] & 0x4000)) return;
    row = 16;
    num(num(num(0, 'K', st[32], 8), 'A', dar, 8), 'I', dsisr, 8);
}
static void state(const char *s, u32 *st) {
    u32 dar, dsisr;
    __asm__("mfspr %0,19; mfspr %1,18" : "=r"(dar), "=r"(dsisr));
    off = 0; top = 0;
    kputs(s); klog(" SRR0 ", st[32]);
    klog(" SRR1 ", st[33]); klog(" LR ", st[35]); klog(" R1 ", st[1]); klog(" DAR ", dar); klog(" DSISR ", dsisr);
}
void diag_state(const char *s, u32 *st) { state(s, st); }
// The kernel's own reports do not come out: its dumpstate and its two panic routines lead here, and a panic stops.
static void dump(u32 *st) { state("DUMPSTATE", st); }
static void panic(u32 a, u32 b, u32 c, const char *s, u32 e) {
    off = 0;
    klog("KERNEL PANIC from ", (u32)__builtin_return_address(0));
    klog(" ", a << 16 | (b & 0xFFFF)); klog(" ", c); klog(" ", e);
    if ((u32)s >> 24 == 0xF0) { for (u32 i = 0; i < 100 && s[i]; i++) diag_putc((u8)s[i]); kputs("\r\n"); }
    __asm__ volatile("mtmsr %0; isync" :: "r"((u32)0x1031));
    for (;;) ;
}
// A task's exception: the first of them stay on the screen from the top, over the logo, two lines each. The state is the one the
// kernel's user_page_fault_continue uses: the current thread's, at +32.
static u32 nexc;
static u32 str(u32 x, const char *s) { while (*s) cell(x++, row, (u8)*s++); return x; }
static u32 hex(u32 x, u32 v) { for (int d = 28; d >= 0; d -= 4) cell(x++, row, (u8)"0123456789ABCDEF"[v >> d & 15]); return x + 1; }
void diag_exception(u32 type, u32 *code, u32 n) {
    u32 *st = (u32 *)((u32 *)**(u32 **)0xF01700C8u)[8], pc = st[32], ins = 0, c1 = n > 1 ? code[1] : 0, pte = 0, sr, *p;
    __asm__("mfsrin %0, %1" : "=r"(sr) : "r"(pc));
    p = pte_lookup(sr & 0x00FFFFFF, pc >> 12 & 0xFFFF);
    if (p) { pte = p[0]; ins = *(volatile u32 *)pc; }
    klog("EXCEPTION ", type); klog(" code ", code[0]); klog(" ", c1); klog(" PC ", pc); klog(" instruction ", ins); klog(" pte ", pte);
    klog(" LR ", st[35]); klog(" MSR ", st[33]); klog(" DAR ", st[40]);
    for (u32 i = 0; i < 32; i++) klog(" r ", st[i]);
    if (nexc >= 5) { nexc++; return; }
    row = 2 * nexc++;
    for (u32 i = 0; i < 2 * COLS; i++) cell(i % COLS, row + i / COLS, ' ');
    u32 x = num(0, 'X', type, 1); x = hex(x, code[0]); x = hex(x, c1); str(x, "P"); x = hex(x + 1, pc); str(x, "="); hex(x + 1, ins);
    row++;
    str(0, "L"); x = hex(1, st[35]); str(x, "T"); x = hex(x + 1, pte); x = hex(x, st[3]); x = hex(x, st[4]); hex(x, st[12]);
}
void exc_entry(void);
static void lead(u32 at, void *to) { // kernel text is at physical address - $F0000000, mapped writable
    volatile u32 *p = (volatile u32 *)at;
    u32 t = (u32)to;
    if (p[0] != 0x7C0802A6u) { klog("diag: not hooked ", at); return; } // mflr r0
    p[0] = 0x3D800000u | t >> 16; p[1] = 0x618C0000u | (t & 0xFFFF); p[2] = 0x7D8903A6u; p[3] = 0x4E800420u;
    phys_sync(at - 0xF0000000u, 16);
}
void diag_hooks(void) {
    static u32 done;
    if (done++) return;
    lead(0xF01069BCu, (void *)dump); lead(0xF0116634u, (void *)panic); lead(0xF0115700u, (void *)panic); lead(0xF0113850u, (void *)exc_entry);
}
#endif
