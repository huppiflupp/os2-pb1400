/* SPDX-License-Identifier: GPL-2.0-only */
/* loader-svc.h -- where IBM's boot loader finds its hardware: a table of branches at $40000, installed by the shim. The
 * loader patches (powermac-os2, patch 90) turn its port, configuration, NVRAM and disk routines into branches here. */
#define LDRSVC            0x40000
#define LDRSVC_OUT8       (LDRSVC + 0x00)   /* (addr, v) */
#define LDRSVC_OUT16      (LDRSVC + 0x04)
#define LDRSVC_OUT32      (LDRSVC + 0x08)
#define LDRSVC_IN8        (LDRSVC + 0x0C)   /* (addr) -> v */
#define LDRSVC_IN16       (LDRSVC + 0x10)
#define LDRSVC_IN32       (LDRSVC + 0x14)
#define LDRSVC_CFG_RD32   (LDRSVC + 0x18)   /* (PReP direct-config address) -> v */
#define LDRSVC_CFG_WR16   (LDRSVC + 0x1C)   /* (address, v) */
#define LDRSVC_CFG_WR32   (LDRSVC + 0x20)   /* (address, v) */
#define LDRSVC_NVRAM_RD   (LDRSVC + 0x24)   /* (index) -> v */
/* The loader's SCSI module's three disk routines (loader-scsi.S), on the
 * shim's own polled driver (shim/scsi.c): */
#define LDRSVC_SCSI_INIT  (LDRSVC + 0x28)   /* () -> 1, or 0 without a chip */
#define LDRSVC_SCSI_PROBE (LDRSVC + 0x2C)   /* (unit, id, type, units) -> 1 found */
#define LDRSVC_SCSI_RW    (LDRSVC + 0x30)   /* (request, units) -> 1 done */
#define LDRSVC_BAY        (LDRSVC + 0x44)   /* 1: the expansion bay's IDE channel answers */
#define LDRSVC_BOOT_DISK  (LDRSVC + 0x48)   /* target the shim booted from, 255: a CD */

/* only named by loader code that no longer runs */
#define SCSI_MEM_BAR 0x8F000000
