// SPDX-License-Identifier: GPL-2.0-only
//
// os2shim for the PowerBook 1400: starts OS/2 Warp (PowerPC Edition) from a BootX hand-off instead of PReP firmware.
// Derived from pappadf/powermac-os2's shim.c (Apple Network Server); residual data, the stub's memory effects and the
// hand-off are unchanged in substance. Different here: stage0.S comes from Mac OS or a boot menu, disks are IDE (ide.c),
// the console is the PowerBook's SCC, the screen is copied from a shadow frame buffer at the end of RAM.
#include <stddef.h>
#include <stdint.h>
#include "pb.h"
#include "prep-residual.h"
#include "loader-svc.h"
#include "../ksvc/ksvc.h"

#define LOAD_ADDR    0x00800000u
#define LOAD_MAX     0x000C0000u
#define BODY_REL     0x6A8u
#define RESIDUAL_ADDR 0x00700000u
#define SHADOW_SIZE  0x00100000u

void shim_handoff(uint32_t entry, uint32_t swapped, uint32_t residual, uint32_t residual_len) __attribute__((noreturn));
int ide_probe(uint32_t va);
uint8_t shim_stack[16384] __attribute__((aligned(16)));
extern const uint8_t ldrsvc_blob[], ldrsvc_blob_end[], ksvc_blob[], ksvc_blob_end[];

static void scc_wr(uint8_t r, uint8_t v) { io_wr8(SCC_CTL, r); pb_delay_us(2); io_wr8(SCC_CTL, v); pb_delay_us(2); }
static void scc_init(void) { // channel A, 9600 8N1, BRG from the 3.6864 MHz RTxC
    static const uint8_t t[][2] = {{4, 0x44}, {3, 0xC0}, {5, 0x60}, {11, 0x50}, {12, 10}, {13, 0}, {14, 0}, {14, 1},
                                   {3, 0xC1}, {5, 0xEA}, {1, 0}, {9, 0}};
    (void)io_rd8(SCC_CTL);
    scc_wr(9, 0x80);
    pb_delay_us(100);
    for (unsigned i = 0; i < sizeof t / 2; i++) scc_wr(t[i][0], t[i][1]);
}
static void puts_(const char *s) { while (*s) scc_put((uint8_t)*s++); }
static void hex(uint32_t v) { for (int i = 28; i >= 0; i -= 4) scc_put("0123456789abcdef"[v >> i & 15]); }
static void say(const char *s) { puts_("os2shim: "); puts_(s); puts_("\r\n"); }
static void sayx(const char *s, uint32_t v) { puts_("os2shim: "); puts_(s); hex(v); puts_("\r\n"); }
static void shim_fail(const char *why) __attribute__((noreturn));
static void shim_fail(const char *why) { say(why); for (;;) ; }

static void zero(void *p, size_t n) {
    uint8_t *b = p;
    while (n--)
        *b++ = 0;
}
static void copy(void *d, const void *s, size_t n) {
    uint8_t *db = d;
    const uint8_t *sb = s;
    while (n--)
        *db++ = *sb++;
}

#define SCSI_WORK 0x00780000u
#define SCSI_BOUNCE 0x00900000u
#define SCSI_CHUNK 0x8000u
#include "ide.c"

static uint32_t scsi_block[8]; // the block size at each ID, once read

// Bytes [off, off + len) of the device at `id` into dst: whole blocks through
// the bounce buffer.  0 on success.
static int scsi_read(int id, uint32_t off, uint32_t len, void *dst) {
    uint32_t bs = scsi_block[id];
    if (!bs) {
        uint32_t last;
        if (scsi_capacity(id, &last, &bs) || (bs != 512 && bs != 2048))
            return -1;
        scsi_block[id] = bs;
    }
    uint8_t *d = dst;
    while (len) {
        uint32_t lba = off / bs, skip = off % bs;
        uint32_t want = skip + len;
        if (want > SCSI_CHUNK)
            want = SCSI_CHUNK;
        uint32_t nblk = (want + bs - 1) / bs;
        if (scsi_rw10(id, lba, nblk, bs, SCSI_BOUNCE, 0))
            return -1;
        uint32_t n = nblk * bs - skip;
        if (n > len)
            n = len;
        copy(d, (const void *)(SCSI_BOUNCE + skip), n);
        d += n;
        off += n;
        len -= n;
    }
    return 0;
}

#define S32(x) (x) = __builtin_bswap32(x)
#define S16(x) (x) = __builtin_bswap16(x)

// An IBM Power Series 440 ("Sandalfoot", 6015): the loader's SCSI path, the
// model whose NCR 53C810 the Network Server's 53C825A stands in for.  Numbers
// big-endian, as IBM's big-endian firmware writes them.
static uint32_t build_residual(RESIDUAL *r, uint32_t ram, uint32_t pvr, uint32_t shadow) {
    zero(r, sizeof *r);
    r->ResidualLength = sizeof *r;
    VPD *v = &r->VitalProductData;
    copy(v->PrintableModel, "IBM PPS Model 6015", 19);
    copy(v->Serial, "IBM60150000001  ", 16);
    v->NvramSize = 8192;
    v->NumSIMMSlots = 8;
    v->EndianSwitchMethod = 2; // UsePort92
    v->SpreadIOMethod = 1;     // UsePort850
    v->ProcessorHz = 133333333u;
    v->ProcessorBusHz = 33333333u;
    v->TimeBaseDivisor = 4000; // a 604 counts the bus clock / 4
    v->WordWidth = 32;
    v->PageSize = 4096;
    v->CoherenceBlockSize = 32;
    v->GranuleSize = 32;
    v->CacheSize = 32;
    v->CacheAttrib = 2;
    v->I_CacheSize = 16;
    v->I_CacheAssoc = 4;
    v->I_CacheLineSize = 32;
    v->D_CacheSize = 16;
    v->D_CacheAssoc = 4;
    v->D_CacheLineSize = 32;
    v->TLBSize = 128;
    v->TLBAttrib = 2;
    v->I_TLBSize = 64;
    v->I_TLBAssoc = 2;
    v->D_TLBSize = 64;
    v->D_TLBAssoc = 2;
    r->MaxNumCpus = 1;
    r->ActualNumCpus = 1;
    r->Cpus[0].CpuType = pvr;
    // OS/2 is told that its RAM ends where the shadow frame buffer begins: the kernel sizes memory from
    // TotalMemory and ignores holes in the segment list.
    if (shadow)
        ram = shadow;
    r->TotalMemory = ram;
    r->GoodMemory = ram;
    uint32_t n = 0;
    r->Segs[n++] = (MEM_MAP){Free, 0, 0x800};
    r->Segs[n++] = (MEM_MAP){BootImage, 0x800, 0x100};
    r->Segs[n++] = (MEM_MAP){Free, 0x900, (ram >> 12) - 0x900};
    r->Segs[n++] = (MEM_MAP){SystemIO, 0x80000, 0x800};
    r->Segs[n++] = (MEM_MAP){PCIConfig, 0x80800, 0x800};
    r->Segs[n++] = (MEM_MAP){PCIAddr, 0xC0000, 0x3F000};
    r->Segs[n++] = (MEM_MAP){SystemROM, 0xFFF00, 0x100};
    r->ActualNumMemSegs = n;
    r->ActualNumMemories = 8;
    r->Memories[0].SIMMSize = ram >> 20;

    S32(r->ResidualLength);
    S16(r->EC);
    for (uint32_t *q = &v->FirmwareSupplier; q < (uint32_t *)&v->EndianSwitchMethod; q++)
        S32(*q);
    S16(v->EndianSwitchMethod);
    S16(v->SpreadIOMethod);
    for (uint32_t *q = &v->SmpIar; q <= &v->ExtendedVPD; q++)
        S32(*q);
    for (int i = 0; i < MAX_CPUS; i++) {
        S32(r->Cpus[i].CpuType);
        S16(r->Cpus[i].Reserved);
    }
    S16(r->MaxNumCpus);
    S16(r->ActualNumCpus);
    S32(r->TotalMemory);
    S32(r->GoodMemory);
    S32(r->ActualNumMemSegs);
    for (int i = 0; i < MAX_MEM_SEGS; i++) {
        S32(r->Segs[i].Usage);
        S32(r->Segs[i].BasePage);
        S32(r->Segs[i].PageCount);
    }
    S32(r->ActualNumMemories);
    for (int i = 0; i < MAX_MEMS; i++)
        S32(r->Memories[i].SIMMSize);
    S32(r->ActualNumDevices);
    return sizeof *r;
}

// --- the stub's memory effects -------------------------------------------------

// The stub's stack, $FFFC0-$FFFFF, as it is when the stub rfi's into the body
// (big-endian stores, read back little-endian by nobody but the body's frame
// walk; reproduced byte for byte).  As captured from the CD's stub; the words
// that depend on the image (its addresses, the byte-reversal length) are
// recomputed for the image actually loaded.
static const uint8_t stub_stack[64] = {
    0x00, 0xfc, 0x00, 0x10, 0x00, 0xfc, 0x00, 0x0f, 0x00, 0x0f, 0xff, 0xd8, 0x00, 0xfc, 0x00, 0x0d,
    0x00, 0x86, 0x01, 0x4c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0xff, 0xf8, 0x00, 0x85, 0xed, 0x7c,
    0x00, 0x85, 0xf2, 0xa8, 0x00, 0x0f, 0xff, 0xf8, 0x00, 0x0f, 0xff, 0xf8, 0x00, 0x85, 0xf2, 0xa8,
    0x00, 0x00, 0x0e, 0xa4, 0x00, 0x00, 0x46, 0xa8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x85, 0xf2, 0x20,
};

// A little-endian word at any address, one byte at a time: the partition
// table's fields are not word-aligned, and the compiler merges plain byte
// loads into one lwz, which faults in little-endian mode.
static uint32_t le32_bytes(const volatile uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void flush_range(uint32_t a, uint32_t n) {
    for (uint32_t p = a & ~31u; p < a + n; p += 32)
        __asm__ volatile("dcbst 0,%0" ::"r"(p) : "memory");
    __asm__ volatile("sync" ::: "memory");
    for (uint32_t p = a & ~31u; p < a + n; p += 32)
        __asm__ volatile("icbi 0,%0" ::"r"(p) : "memory");
    __asm__ volatile("sync; isync" ::: "memory");
}

void shim_main(uint32_t ram, uint32_t magic) __attribute__((noreturn));
void shim_main(uint32_t ram, uint32_t magic) {
    scc_init();
    if (magic != 0x4C453031u)
        shim_fail("not entered by stage0");
    say("little-endian");
    sayx("boot_infos RAM ", ram);
    if (ram < (16u << 20) || ram > (64u << 20))
        ram = 32u << 20;
#ifdef RAM_LIMIT
    if (ram > RAM_LIMIT) ram = RAM_LIMIT; // for tests
#endif
    ram &= ~0xFFFFFu;
    sayx("RAM ", ram);
    ide_bay_ok[1] = ide_probe((PB_IO + IDE_BASE(1) + 4 * R_DEV) ^ 7u) >= 0;
    scsi_init();
    if (ide_hidden) say("a disk is left alone: a Mac's, or not the one with OS/2's range");
    for (int i = 0; i < 4; i++)
        sayx(ide_drv[i].type == T_ATA ? "disk, sectors " : ide_drv[i].type == T_ATAPI ? "ATAPI drive at ID " : "nothing at ID ",
             ide_drv[i].type == T_ATA ? ide_drv[i].sectors : (uint32_t)i);

    static uint8_t mbr[512];
    uint32_t part_lba = 0, part_len = 0;
    int boot_id = -1;
    for (int pass = 0; pass < 2 && !part_len; pass++) // disks first, then CDs: as the original shim
    for (int id = 0; id <= 3 && !part_len; id++) {
        if (ide_drv[id].type != (pass ? T_ATAPI : T_ATA))
            continue;
        if (scsi_read(id, 0, 512, mbr)) {
            sayx("cannot read sector 0 of ID ", (uint32_t)id);
            sayx("  sense ", (uint32_t)((volatile uint8_t *)SCSI_SENSE)[2] << 16 | ((volatile uint8_t *)SCSI_SENSE)[12]);
            continue;
        }
        // no check for 55 AA: a disk shared with Mac OS must not carry it (the 1400's ROM crashes on it)
        for (int e = 0; e < 4; e++) {
            const uint8_t *pe = mbr + 446 + 16 * e;
            if (pe[4] == 0x41 && (pass || (mbr[510] == 0x55 && mbr[511] == 0xAA))) {
                part_lba = le32_bytes(pe + 8);
                part_len = le32_bytes(pe + 12);
                boot_id = id;
                break;
            }
        }
    }
    if (!part_len)
        shim_fail("no PReP boot partition (type $41)");
    sayx("booting ID ", (uint32_t)boot_id);
    if (scsi_read(boot_id, part_lba * 512u, 1024, (void *)LOAD_ADDR))
        shim_fail("cannot read the boot partition");
    const uint8_t *img = (const uint8_t *)LOAD_ADDR;
    uint32_t entry_off = le32_bytes(img + 0x200);
    uint32_t img_len = le32_bytes(img + 0x204);
    uint32_t want = ((entry_off + img_len + 511u) & ~511u);
    if (want > part_len * 512u)
        want = part_len * 512u;
    if (entry_off < 0x400u || want > LOAD_MAX || entry_off + 0x1000u > want)
        shim_fail("not an OS/2 PowerPC boot partition");
    if (scsi_read(boot_id, part_lba * 512u, want, (void *)LOAD_ADDR))
        shim_fail("short read of the boot partition");
    // The stub's one store into its own image (at entry+$4D4): the word at
    // entry+$C20 becomes the sum of those at +$C14 and +$C1C, big-endian.
    // Then the length it byte-reverses is that word less +$C14's and the
    // body's offset ($46A8 on both media).
    uint8_t *im = (uint8_t *)LOAD_ADDR;
    uint32_t c14 = be32(im + entry_off + 0xC14), c1c = be32(im + entry_off + 0xC1C);
    uint32_t sum = c14 + c1c;
    im[entry_off + 0xC20] = (uint8_t)(sum >> 24);
    im[entry_off + 0xC21] = (uint8_t)(sum >> 16);
    im[entry_off + 0xC22] = (uint8_t)(sum >> 8);
    im[entry_off + 0xC23] = (uint8_t)sum;
    uint32_t swapped = sum - (c14 + BODY_REL);
    if (swapped == 0 || swapped > 0x10000u || (swapped & 3))
        shim_fail("unexpected byte-reversal length");
    uint32_t body = LOAD_ADDR + entry_off + BODY_REL;
    say("boot image read");

    uint32_t pvr;
    __asm__ volatile("mfpvr %0" : "=r"(pvr));
    uint32_t shadow = ram - SHADOW_SIZE;
    zero((void *)shadow, SHADOW_SIZE);
    copy((void *)(shadow + KS_CODE), ksvc_blob, (size_t)(ksvc_blob_end - ksvc_blob));
    struct ksinfo *ki = (struct ksinfo *)(shadow + KS_INFO);
    ki->magic = KS_MAGIC;
    ki->phys = shadow;
    ki->ram = ram;
    ki->bay = ide_bay_ok[1];
    copy(ki->drv, ide_drv, sizeof ide_drv);
    flush_range(shadow, SHADOW_SIZE);
    uint32_t rlen = build_residual((RESIDUAL *)RESIDUAL_ADDR, ram, pvr, shadow);

    uint32_t *w = (uint32_t *)body;
    for (uint32_t i = 0; i < swapped / 4; i++)
        w[i] = __builtin_bswap32(w[i]);
    // The stub's frames, with the words that depend on the image recomputed
    // (big-endian, as the stub stores them).
    static uint8_t stack[sizeof stub_stack];
    copy(stack, stub_stack, sizeof stub_stack);
    const uint32_t entry = LOAD_ADDR + entry_off;
    const struct {
        unsigned word;
        uint32_t value;
    } fix[] = {{4, entry + c1c}, {7, entry + 0x17Cu}, {8, body}, {11, body}, {12, swapped}, {13, c14 + BODY_REL},
               {15, entry + 0x620u}};
    for (unsigned i = 0; i < sizeof fix / sizeof fix[0]; i++) {
        uint8_t *q = stack + 4 * fix[i].word;
        q[0] = (uint8_t)(fix[i].value >> 24);
        q[1] = (uint8_t)(fix[i].value >> 16);
        q[2] = (uint8_t)(fix[i].value >> 8);
        q[3] = (uint8_t)fix[i].value;
    }
    copy((void *)0x000FFFC0u, stack, sizeof stack);
    flush_range(LOAD_ADDR, want);
    flush_range(RESIDUAL_ADDR, rlen);

    copy((void *)LDRSVC, ldrsvc_blob, (size_t)(ldrsvc_blob_end - ldrsvc_blob));
    *(volatile uint32_t *)LDRSVC_BAY = ide_bay_ok[1];
    *(volatile uint32_t *)(LDRSVC + 0x4C) = shadow; // the kernel service: read by the kernel's _start (kernel-pb.S)
    *(volatile uint32_t *)LDRSVC_BOOT_DISK = scsi_block[boot_id] == 512 ? (uint32_t)boot_id : 255u;
    flush_range(LDRSVC, (uint32_t)(ldrsvc_blob_end - ldrsvc_blob));
    say("entering the IBM Microkernel Bootloader");
    shim_handoff(body, swapped, RESIDUAL_ADDR, rlen);
}
