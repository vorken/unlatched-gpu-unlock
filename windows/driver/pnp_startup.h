/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Modified 2026-11-28: bounded five-boot persistent arming journal. */
#ifndef GU_PNP_STARTUP_H
#define GU_PNP_STARTUP_H
#include "pnp_dma.h"
#define GU_STARTUP_MAGIC 0x50545347u /* GSTP */
#define GU_STARTUP_CAPACITY 64u
#define GU_STARTUP_SLOTS 8u
enum gu_startup_code {
    GU_ST_LOAD=1, GU_ST_MODE_QUERY, GU_ST_SEQUENCE_QUERY, GU_ST_SEQUENCE_WRITE,
    GU_ST_BUDGET_READ, GU_ST_TRIAL_LO_READ, GU_ST_TRIAL_HI_READ, GU_ST_MODE_SELECTED,
    GU_ST_DEVICE_ADD, GU_ST_DEVICE_CREATE, GU_ST_TARGET_IDS, GU_ST_TARGET_BUS,
    GU_ST_TARGET_ADDRESS, GU_ST_TARGET_RESULT, GU_ST_OWNER_CONTEXT, GU_ST_OWNER_LOCK,
    GU_ST_OWNER_MEMORY, GU_ST_OWNER_INIT, GU_ST_PROVIDER_CONTEXT, GU_ST_PROVIDER_INIT,
    GU_ST_PREPARE, GU_ST_PROVIDER_PREPARE, GU_ST_OWNER_PREPARE, GU_ST_D0_ENTRY,
    GU_ST_D0_EXIT, GU_ST_CANCEL, GU_ST_RELEASE, GU_ST_FILL, GU_ST_ELIGIBLE,
    GU_ST_TOKEN_OPEN, GU_ST_TOKEN_MODE, GU_ST_TOKEN_BUDGET, GU_ST_TOKEN_LO,
    GU_ST_TOKEN_HI, GU_ST_BUDGET_WRITE, GU_ST_MODE_WRITE, GU_ST_TOKEN_FLUSH,
    GU_ST_BUDGET_VERIFY, GU_ST_MODE_VERIFY, GU_ST_TOKEN_END, GU_ST_CHECKPOINT,
    GU_ST_COLD_END, GU_ST_SKIP, GU_ST_TRACE_FLUSH,
    /* Appended for the single unlock attempt (mode 4); GSTP layout unchanged. */
    GU_ST_ATTEMPT_ID=45, GU_ST_ATTEMPT_ARM, GU_ST_ATTEMPT_CONSUME,
    GU_ST_UNLOCK_HOOK, GU_ST_UNLOCK_SNAPSHOT, GU_ST_UNLOCK_ENGINE,
    GU_ST_UNLOCK_RESTORE, GU_ST_UNLOCK_REWRITE,
    /* Appended in 0.10.2 for the token's durability. unlock_restore is no
     * longer emitted: the configuration space is observed, never written. */
    GU_ST_ATTEMPT_POLICY=53, GU_ST_ATTEMPT_MARKER, GU_ST_ATTEMPT_REPLAY,
    GU_ST_ATTEMPT_LATER_FLUSH, GU_ST_UNLOCK_OBSERVE,
    GU_ST_AUTO_SHUTDOWN, /* r3: read-only previous-shutdown admission */
    GU_ST_RETRY_ADMIT, GU_ST_RETRY_SPEND, GU_ST_CONSUME_STEP
};
struct gu_startup_event {
    ULONG Code, Status, A, B, C, D, TimeLo, TimeHi;
};
struct gu_startup_record {
    ULONG Magic, Version, Bytes, Sequence, Total, Count, Dropped;
    ULONG TrialLo, TrialHi, BudgetBefore, Index, Remaining, Consumed;
    ULONG LoadTimeLo, LoadTimeHi, BootTimeLo, BootTimeHi;
    ULONG PersistStatus, FlushStatus, SequenceStatus, ModeInitial, ModeSelected, Reserved0, Reserved1;
    struct gu_startup_event Events[GU_STARTUP_CAPACITY], Latest;
};
_Static_assert(sizeof(struct gu_startup_record)==2176, "GSTP v1 ABI changed");
NTSTATUS GuStartupEvent(ULONG, NTSTATUS, ULONG, ULONG, ULONG, ULONG);
NTSTATUS GuStartupCommit(void);
const struct gu_startup_record *GuStartupGet(void);
#endif
