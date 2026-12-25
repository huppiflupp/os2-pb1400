// SPDX-License-Identifier: GPL-2.0-only
// ldrsvc.c -- the loader service for the PowerBook 1400 (from powermac-os2's ldrsvc.c): COM1 on the SCC, disks on IDE.
// PCI configuration space holds one stand-in 53C810 in slot 12, so that the loader and OS/2 find "their" adapter.
#include <stdint.h>
#include "pb.h"
#include "loader-svc.h"

__asm__(".section .text.entry, \"ax\"\n"
        "  b svc_out8\n"
        "  b svc_out16\n"
        "  b svc_out32\n"
        "  b svc_in8\n"
        "  b svc_in16\n"
        "  b svc_in32\n"
        "  b svc_cfg_rd32\n"
        "  b svc_cfg_wr16\n"
        "  b svc_cfg_wr32\n"
        "  b svc_nvram_rd\n"
        "  b svc_scsi_init\n"
        "  b svc_scsi_probe\n"
        "  b svc_scsi_rw\n"
        "  .org 0x40\n"
        "  .long 0\n"   // unused
        "  .long 0\n"   // LDRSVC_BAY
        "  .long 255\n"    // LDRSVC_BOOT_DISK
        "  .long 0\n");   // the kernel service's address

static uint32_t ones(unsigned size) {
    return size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFFFu;
}

static uint32_t cfg_bar = 0x20000001u, cfg_cmd = 0x02000007u, cfg_line;
static uint32_t cfg_read(uint32_t off, unsigned size) {
    uint32_t v = 0, reg = off & 0xFF;
    if (!(off & 0x1000) || (off & 0x7E800) || (off & 0x700))
        return ones(size);
    switch (reg & 0xFC) {
    case 0x00: v = 0x00011000u; break; // NCR 53C810
    case 0x04: v = cfg_cmd; break;
    case 0x08: v = 0x01000002u; break;
    case 0x10: v = cfg_bar; break;
    case 0x3C: v = 0x0100u | cfg_line; break;
    }
    v >>= 8 * (reg & 3);
    return size == 4 ? v : v & ones(size);
}
static void cfg_write(uint32_t off, unsigned size, uint32_t v) {
    uint32_t reg = off & 0xFF;
    if (!(off & 0x1000) || (off & 0x7E800))
        return;
    if (reg == 0x10 && size == 4) cfg_bar = (v & 0xFFFFFF00u) | 1;
    if (reg == 0x04) cfg_cmd = 0x02000000u | (v & 0x147);
    if (reg == 0x3C) cfg_line = v & 0xFF;
}

static uint32_t io_in(uint32_t addr, unsigned size);
static void io_out(uint32_t addr, unsigned size, uint32_t v);

// The SCSI module's configuration routines, with the full PReP address.
uint32_t svc_cfg_rd32(uint32_t addr) {
    return io_in(addr, 4);
}
void svc_cfg_wr16(uint32_t addr, uint32_t v) {
    io_out(addr, 2, v & 0xFFFF);
}
void svc_cfg_wr32(uint32_t addr, uint32_t v) {
    io_out(addr, 4, v);
}
uint32_t svc_nvram_rd(uint32_t index) {
    (void)index;
    return 0;
}

static uint8_t lcr = 0x03, dll = 0x0C, dlm, ier, mcr, scr;

static uint32_t com1_in(unsigned reg) {
    switch (reg) {
    case 0:
        if (lcr & 0x80)
            return dll;
        return (io_rd8(SCC_CTL) & 0x01) ? io_rd8(SCC_DAT) : 0;
    case 1:
        return (lcr & 0x80) ? dlm : ier;
    case 2:
        return 0x01; // IIR: nothing pending
    case 3:
        return lcr;
    case 4:
        return mcr;
    case 5: // LSR: the transmitter is always ready (com1_out waits), data when the ESCC has some
        return 0x60 | (io_rd8(SCC_CTL) & 0x01);
    case 6:
        return 0xB0; // MSR: CTS, DSR, DCD
    default:
        return scr;
    }
}

static void com1_out(unsigned reg, uint8_t v) {
    switch (reg) {
    case 0:
        if (lcr & 0x80)
            dll = v;
        else
            scc_put(v);
        break;
    case 1:
        if (lcr & 0x80)
            dlm = v;
        else
            ier = v;
        break;
    case 3:
        lcr = v;
        break;
    case 4:
        mcr = v;
        break;
    case 7:
        scr = v;
        break;
    default:
        break;
    }
}

enum { NONE, PORT, CONFIG };

// What a PReP I/O address is: a PC port (in the spread map, port $850 bit 0,
// or not) or a direct-config offset.
static int classify(uint32_t addr, uint32_t *x) {
    if (addr < 0x80000000u || addr >= 0x81000000u)
        return NONE;
    uint32_t off = addr - 0x80000000u;
    if (off >= 0x00800000u) {
        *x = off - 0x00800000u;
        return CONFIG;
    }
    // Spread: ((port & $FFE0) << 7) | (port & $1F), so bits 5-11 are clear.
    if (off >= 0x1000 && !(off & 0xFE0))
        *x = ((off >> 7) & 0xFFE0) | (off & 0x1F);
    else
        *x = off;
    return PORT;
}

static uint32_t port_in(uint32_t port, unsigned size) {
    if (port >= 0x3F8 && port <= 0x3FF)
        return com1_in(port - 0x3F8);
    if (port == 0x60 || port == 0x64)
        return 0;
    return ones(size);
}

static void port_out(uint32_t port, unsigned size, uint32_t v) {
    if (port >= 0x3F8 && port <= 0x3FF)
        com1_out(port - 0x3F8, (uint8_t)v);
    (void)size;
}

static uint32_t io_in(uint32_t addr, unsigned size) {
    uint32_t x;
    switch (classify(addr, &x)) {
    case PORT:
        return port_in(x, size);
    case CONFIG:
        return cfg_read(x, size);
    default:
        return ones(size);
    }
}

static void io_out(uint32_t addr, unsigned size, uint32_t v) {
    uint32_t x;
    switch (classify(addr, &x)) {
    case PORT:
        port_out(x, size, v);
        break;
    case CONFIG:
        cfg_write(x, size, v);
        break;
    default:
        break;
    }
}

void svc_out8(uint32_t a, uint32_t v) {
    io_out(a, 1, v & 0xFF);
}
void svc_out16(uint32_t a, uint32_t v) {
    io_out(a, 2, v & 0xFFFF);
}
void svc_out32(uint32_t a, uint32_t v) {
    io_out(a, 4, v);
}
uint32_t svc_in8(uint32_t a) {
    return io_in(a, 1);
}
uint32_t svc_in16(uint32_t a) {
    return io_in(a, 2);
}
uint32_t svc_in32(uint32_t a) {
    return io_in(a, 4);
}

static uint8_t scsi_area[1024] __attribute__((aligned(32)));
#define SCSI_WORK ((uint32_t)scsi_area)
#include "ide.c"

struct unit {
    uint8_t type, id, pad[2];
    uint32_t one, last, bs;
};

uint32_t svc_scsi_init(void) {
    ide_bay_ok[1] = *(volatile uint32_t *)LDRSVC_BAY != 0;
    scsi_init();
    return 1;
}

// One target: ready (a CD may still be spinning up), the device type the unit
// wants (0 disk, 5 CD-ROM), and its capacity.
static int probe_id(struct unit *u, int id, unsigned type) {
    static const uint8_t tur[6] = {0x00, 0, 0, 0, 0, 0};
    static const uint8_t inq[6] = {0x12, 0, 0, 0, 36, 0};
    int st = -2;
    for (int tries = 0; tries < 20 && st != 0; tries++) {
        st = scsi_do(id, tur, 6, 0, 0, 0);
        if (st == -1)
            return 0;
    }
    if (st != 0)
        return 0;
    if (scsi_do(id, inq, 6, SCSI_SENSE, 36, 0) != 0)
        return 0;
    if ((*(volatile uint8_t *)SCSI_SENSE & 0x1F) != type)
        return 0;
    uint32_t last, bs;
    if (scsi_capacity(id, &last, &bs) || !bs)
        return 0;
    u->type = (uint8_t)type;
    u->id = (uint8_t)id;
    u->pad[0] = 0;
    u->last = last;
    u->bs = bs;
    return 1;
}

// The unit's device: at `id`, or (id 255) the highest ID that has one.  The
// disk's loader (FAT_BL.HD) asks for the hard disk at ID 6, a Sandalfoot's;
// it is the disk the shim booted from, wherever that is (a Power
// Macintosh's internal bay is ID 0).
uint32_t svc_scsi_probe(uint32_t unit, uint32_t id, uint32_t type, struct unit *units) {
    struct unit *u = &units[unit];
    uint32_t boot = *(volatile uint32_t *)LDRSVC_BOOT_DISK;
    if (type == 0 && boot < 7)
        id = boot;
    u->id = (uint8_t)id;
    if (id != 255)
        return (uint32_t)probe_id(u, (int)id, type);
    for (int i = 6; i >= 0; i--)
        if (probe_id(u, i, type))
            return 1;
    return 0;
}

// BOOT.CFG names the boot disk "devices/scsi0?" (remaster patch 50): the "?"
// becomes the ID of the disk the shim booted from, as the disk's loader reads
// the file in.
static void name_boot_disk(uint8_t *p, uint32_t n) {
    static const char key[] = "devices/scsi0?";
    uint32_t boot = *(volatile uint32_t *)LDRSVC_BOOT_DISK;
    if (boot > 6)
        return;
    for (uint32_t i = 0; i + sizeof key - 1 <= n; i++) {
        uint32_t k = 0;
        while (k < sizeof key - 1 && p[i + k] == (uint8_t)key[k])
            k++;
        if (k == sizeof key - 1)
            p[i + k - 1] = (uint8_t)('0' + boot);
    }
}

uint32_t svc_scsi_rw(const uint32_t *req, struct unit *units) {
    const struct unit *u = &units[req[0]];
    uint32_t lba = req[2], buf = req[3], n = req[4];
    if (lba > u->last || !u->bs)
        return 0; // nothing past its last block
    if (scsi_rw10(u->id, lba, n, u->bs, buf, req[1] == 9))
        return 0;
    if (req[1] == 8 && u->type == 0)
        name_boot_disk((uint8_t *)buf, n * u->bs);
    return 1;
}
