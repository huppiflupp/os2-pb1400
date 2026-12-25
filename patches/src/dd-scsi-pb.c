/* SPDX-License-Identifier: GPL-2.0-only */
/* dd-scsi-pb.c -- OS/2's NCR driver on the PowerBook 1400's IDE drives.
 *
 * The trap presents a stand-in 53C810 whose registers are the kernel service's disk engine (ksvc/disk.c: a CDB in, data
 * moved to physical addresses piece by piece, a status out). As in powermac-os2's dd-scsi-mesh.c, from which the hooks,
 * the worker thread and the way a command is finished come, only the routines that touch the chip change.
 */
/* cflags: -Os */
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

/* Everything in the one place (static helpers the compiler keeps out of line too). */
#pragma clang section text = ".patch.0x2016B48"
#define CODE __attribute__((noinline, used))

/* The driver's own routines and its imports (objpatch: symbols, PLT_ slots). */
extern u32 PLT_foo_vmRegRead8(u32 h, u32 off);
extern void PLT_foo_vmRegWrite8(u32 h, u32 off, u32 v);
extern u32 PLT_foo_vmRegRead32(u32 h, u32 off);
extern void PLT_foo_vmRegWrite32(u32 h, u32 off, u32 v);
extern void PLT_mutex_lock_solid(void *m);
extern void PLT_mutex_unlock_solid(void *m);
extern void PLT_condition_wait(void *c, void *m);
extern void PLT_condition_signal(void *c);
extern void *PLT_calloc(u32 n, u32 size);
extern u32 PLT_thread_self(void);
extern void PLT_cthread_wire(void);
extern void PLT_dd_set_thread_scheduling(u32 task, u32 thread, u32 pri);
extern void PLT_cthread_yield(void);
extern int PLT_Printf(const char *fmt, ...);
extern u32 wiring_alloc(u32 size);
extern u32 wiring_v2p(u32 va, u32 vmspace);
extern int ncr_queue_remove(void *q, void **out);
extern void ncr_set_dev_state(u32 ctlr, u32 t, u32 state);
extern void ncr_start_io(u32 ctlr, u32 t);
extern void ncr_fail_queued_io(u32 ctlr, u32 t, u32 event);
extern void scsi_statem(u32 ctlr, u32 t, u32 lun, u32 event);

/* The driver's data. */
#define CSTATE(c)     (0x02039568u + 280u * (c))  /* the generic per-controller state */
#define NCR_GLOBALS   (*(u8 **)0x020359C0u)        /* the NCR layer's: +0 mutex, +4 state, 32 per target */
#define TGT(t)        (NCR_GLOBALS + 32u * (t))    /* +28 mutex, +32 state, +40 queue, +52 status block */
#define INTR_START    ((u32 *)0x02039538u)         /* the interrupt thread's start: mutex, condition, thread */
#define GOT(off)      (*(u32 *)(0x0202392Cu + (off)))
#define TASK_SELF     (*(u32 *)GOT(0x34))          /* _mk_task_self_ */
#define VMSPACE_SELF  (*(u32 *)GOT(0x100))         /* _mk_vmspace_self_ */

/* A command block (ncr_scb_init, ncr_build_*, ncr_execute_scb). */
struct scb {
    u32 link[2];
    u32 flags;           /* bit 0: a scatter list */
    u32 target, lun;
    u8 msg[8];
    u32 msg_pa, msg_len;
    u8 cdb[12];
    u32 cdb_pa, cdb_len;
    u32 *sg;             /* {physical address, byte count} pairs */
    u32 sg_n;
    u32 len, pa;         /* the transfer without a scatter list */
    u32 resid;
};

/* This layer's state, in the AHA-1542 layer's controller block (.bss). */
struct pb {
    u32 mode;            /* 0 not yet known, 1 the PowerBook, 2 something else */
    u32 ctlr, regs;
    void *mtx, *cond;
    u32 pending;         /* targets with a command block waiting */
    struct scb *scb[8];
    u32 seen;
};
#define M ((struct pb *)0x02038000u)

/* ksvc/disk.c's registers */
#define DS_BUSY 0x10000u
#define DS_DATA 0x20000u
#define DS_DONE 0x40000u
#define DS_NODEV 0x80000u
__attribute__((section(".patch.0x2018600"), used))
static const char found_msg[] = "dd_scsi: PowerBook 1400 IDE\n";
static inline u32 rd(u32 r) { return PLT_foo_vmRegRead32(M->regs, r); }
static inline void wr(u32 r, u32 v) { PLT_foo_vmRegWrite32(M->regs, r, v); }

CODE static void announce(void) { if (!M->seen) { M->seen = 1; PLT_Printf(found_msg); } }

/* The stand-in's I/O range is at PReP $80FFF000. The interrupt thread, the first to ask, starts before the registers are mapped. */
CODE static int is_pb(u32 ctlr)
{
    if (!M->mode) {
        u32 r = *(u32 *)(CSTATE(ctlr) + 4);
        if (!r)
            return 0;
        u32 h = *(u32 *)(r + 4);
        M->regs = h;
        M->ctlr = ctlr;
        M->mode = *(u32 *)(h + 0x14) == 0x80FFF000u ? 1 : 2;
        if (M->mode == 1) {
            M->mtx = PLT_calloc(1, 16);
            M->cond = PLT_calloc(1, 12);
        }
    }
    return M->mode == 1;
}

/* One command block, start to finish: the SCSI status byte, -1 for no device, -2 for any other failure. */
CODE static int run(struct scb *s)
{
    u32 cdb[3] = {0, 0, 0};
    for (u32 i = 0; i < s->cdb_len && i < 12; i++)
        cdb[i >> 2] |= (u32)s->cdb[i] << 8 * (i & 3);
    wr(0x00, s->target | (s->lun & 7) << 8 | s->cdb_len << 16);
    wr(0x04, cdb[0]);
    wr(0x08, cdb[1]);
    wr(0x0C, cdb[2]);
    wr(0x10, 1);
    u32 sg = s->flags & 1, n = sg ? s->sg_n : 1, i = 0, off = 0;
    for (u32 spins = 0;;) {
        u32 st = rd(0x14);
        if (st & DS_DATA) {
            u32 have = st & 0xFFFF, len = 0, pa = 0;
            while (i < n) {                /* the next piece of the caller's buffers with room */
                pa = sg ? s->sg[2 * i] : s->pa;
                len = (sg ? s->sg[2 * i + 1] : s->len) & 0xFFFFFF;
                if (off < len)
                    break;
                i++;
                off = 0;
            }
            if (i == n)
                pa = 0;                    /* more than was asked for: dropped */
            else {
                pa += off;
                if (have > len - off)
                    have = len - off;
                off += have;
            }
            wr(0x18, pa);
            wr(0x1C, have);
            spins = 0;
        } else if (st & DS_BUSY) {
            if (++spins > 20)
                PLT_cthread_yield();       /* a drive at work: let others run */
        } else
            return st & DS_DONE ? (int)(st & 0xFF) : st & DS_NODEV ? -1 : -2;
    }
}

/* The command block of target t is done: as ncr_intr_thread finishes a
 * SCRIPTS completion (or, for no device, a selection time-out).  A command
 * that failed on the way (the bus was reset) is reported busy, for the
 * generic layer to try again. */
CODE static void finish(u32 t, int st)
{
    if (st == -2)
        st = 0x08;                     /* BUSY */
    u32 ctlr = M->ctlr;
    u8 *g = NCR_GLOBALS, *tg = TGT(t);
    struct scb *s;
    PLT_mutex_lock_solid(*(void **)g);
    PLT_mutex_lock_solid(*(void **)(tg + 28));
    if (*(u32 *)(g + 4) != 2 || *(u32 *)(tg + 32) != 4) {
        ncr_set_dev_state(ctlr, t, 1);
        PLT_mutex_unlock_solid(*(void **)(tg + 28));
        PLT_mutex_unlock_solid(*(void **)g);
        ncr_fail_queued_io(ctlr, t, 224);
        return;
    }
    ncr_queue_remove(tg + 40, (void **)&s);
    if (st < 0) {                      /* nothing at this ID */
        ncr_set_dev_state(ctlr, t, 2);
        PLT_mutex_unlock_solid(*(void **)(tg + 28));
        PLT_mutex_unlock_solid(*(void **)g);
        ncr_fail_queued_io(ctlr, t, 224);
        scsi_statem(ctlr, t, s->lun, 224);
        return;
    }
    **(u8 **)(tg + 52) = (u8)st;       /* the status byte ncr_get_tsb_info reads */
    ncr_set_dev_state(ctlr, t, 3);
    PLT_mutex_unlock_solid(*(void **)(tg + 28));
    PLT_mutex_unlock_solid(*(void **)g);
    ncr_start_io(ctlr, t);
    scsi_statem(ctlr, t, s->lun, st ? 192 : 16);
}

/* The worker, in place of the interrupt thread: started the same way. */
CODE static void worker(u32 ctlr)
{
    PLT_dd_set_thread_scheduling(TASK_SELF, PLT_thread_self(), 400);
    PLT_cthread_wire();
    u32 *st = INTR_START;
    PLT_mutex_lock_solid((void *)st[0]);
    st[2] = PLT_thread_self();
    PLT_condition_signal((void *)st[1]);
    PLT_mutex_unlock_solid((void *)st[0]);
    (void)ctlr;
    for (;;) {
        PLT_mutex_lock_solid(M->mtx);
        while (!M->pending)
            PLT_condition_wait(M->cond, M->mtx);
        u32 t = 0;
        while (!(M->pending & (1u << t)))
            t++;
        struct scb *s = M->scb[t];
        M->pending &= ~(1u << t);
        PLT_mutex_unlock_solid(M->mtx);
        finish(t, run(s));
    }
}

/* --- the hooks: each original's first instruction is `mflr 0` ------------ */

CODE void pb_execute_scb(u32 ctlr, struct scb *s)
{
    PLT_mutex_lock_solid(M->mtx);
    M->scb[s->target & 7] = s;
    M->pending |= 1u << (s->target & 7);
    PLT_condition_signal(M->cond);
    PLT_mutex_unlock_solid(M->mtx);
    (void)ctlr;
}

#define HOOK(name, args, call, pb_body)                                                  \
    extern u32 orig_##name args;                                                           \
    CODE u32 hook_##name args                                                              \
    {                                                                                      \
        if (!is_pb(a))                                                                   \
            return orig_##name call;                                                       \
        pb_body;                                                                         \
        return 0;                                                                          \
    }

HOOK(ncr_chip_reset_chip, (u32 a), (a), announce())
HOOK(ncr_chip_reset_bus, (u32 a), (a), announce())
HOOK(ncr_chip_start_810, (u32 a), (a), (void)0)
HOOK(ncr_chip_initiate_io, (u32 a, u32 b), (a, b), (void)0)
HOOK(ncr_execute_scb, (u32 a, u32 b), (a, b), pb_execute_scb(a, (struct scb *)b))
HOOK(ncr_intr_thread, (u32 a), (a), worker(a))

/* Each original, entered past its first instruction (`mflr 0`), and the
 * branch at its entry to the hook. */
#define ORIG(name)                                                                         \
    "  .section .patch.0x2016B48, \"ax\"\n"                                            \
    "  .globl orig_" #name "\n"                                                            \
    "orig_" #name ":\n  mflr 0\n  b " #name "+4\n"                                         \
    "  .section .patch." #name ", \"ax\"\n  b hook_" #name "\n"
__asm__(ORIG(ncr_chip_reset_chip) ORIG(ncr_chip_reset_bus) ORIG(ncr_chip_start_810)
        ORIG(ncr_chip_initiate_io) ORIG(ncr_execute_scb) ORIG(ncr_intr_thread));
