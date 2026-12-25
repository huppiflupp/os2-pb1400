/* SPDX-License-Identifier: GPL-2.0-only */
/* drive.h -- what the shim found on the IDE channels; the kernel service takes it over. */
#ifndef DRIVE_H
#define DRIVE_H
#include <stdint.h>
enum { T_UNKNOWN, T_NONE, T_ATA, T_ATAPI };
struct drive {
    uint8_t type, sense, asc, lba;
    uint32_t sectors, heads, spt;
    uint32_t base;          /* OS/2's disk starts at this sector: added to every block number */
    uint16_t id[64];        /* the first words of IDENTIFY: serial number, firmware, model */
};
struct ksinfo {
    uint32_t magic, phys, ram, bay;
    struct drive drv[4];
};
#endif
