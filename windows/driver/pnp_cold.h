/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_COLD_H
#define GU_PNP_COLD_H
#include "pnp_os.h"

/* Admission only. No reset, allocation, firmware, MMIO write or publication.
 * Status has no native pointers, enums or Booleans in its persisted ABI.
 *
 * The unlock-attempt build binds one engine hook. It runs only after a ready
 * entry, with the temporary decode still on, before the same restore that
 * closes every admission span; see GU_COLD_ENGINE. */
#define GU_COLD_MAGIC 0x444c4347u /* GCLD */
#define GU_COLD_VERSION 1u
enum gu_cold_result {
    GU_COLD_PENDING, GU_COLD_READY, GU_COLD_SKIPPED, GU_COLD_CONFIG_FAILED,
    GU_COLD_ENABLE_FAILED, GU_COLD_WRONG_CHIP, GU_COLD_INACCESSIBLE,
    GU_COLD_GFW_TIMEOUT, GU_COLD_WPR2_UP, GU_COLD_ALREADY_OPEN,
    GU_COLD_CANCELLED, GU_COLD_RESTORE_FAILED, GU_COLD_COMMAND_CHANGED,
    GU_COLD_JOURNAL_FAILED
};
#define GU_COLD_STARTED 1u
#define GU_COLD_FINISHED 2u
#define GU_COLD_ORIGINAL_VALID 4u
#define GU_COLD_ENABLE_ATTEMPTED 8u
#define GU_COLD_ENABLE_VERIFIED 16u
#define GU_COLD_RESTORE_ATTEMPTED 32u
#define GU_COLD_RESTORE_VERIFIED 64u
#define GU_COLD_OTHER_BITS_CHANGED 128u
#define GU_COLD_ENTRY_READY 256u
#define GU_COLD_ENGINE_RAN 512u
struct gu_cold_status {
    ULONG Magic, Version, Bytes, Flags, Result;
    ULONG OriginalCommand, EnabledCommand, RestoredCommand;
    ULONG EnableBytes, EnableStatus, RestoreBytes, RestoreStatus, JournalStatus;
    ULONG Chip, GfwPlm, GfwBoot, GfwCpuctl, GfwResult, FeaturePlm, Ss0, Ss1, Wpr2Hi;
    ULONG Polls, MmioReads, ElapsedLo, ElapsedHi;
};
_Static_assert(sizeof(struct gu_cold_status) == 104, "GCLD v1 ABI changed");
typedef NTSTATUS (*GU_COLD_CHECKPOINT)(void *, const struct gu_cold_status *);
/* The bound engine, called once per entry that is ready. It finds the Command
 * register at c->status.EnabledCommand and must leave it so: the span's own
 * restore follows and returns the OS its original word. Its result is kept by
 * its owner, not in this record. */
struct gu_cold;
typedef NTSTATUS (*GU_COLD_ENGINE)(void *, struct gu_cold *);
struct gu_cold {
    struct gu_os_bus *bus;
    void *bar0;
    size_t bar0_bytes;
    u32 bars[6];
    BOOLEAN prepared, attempted;
    ULONG prepares;
    volatile LONG powered, cancelled, removed;
    struct gu_cold_status status;
    GU_COLD_ENGINE engine;
    void *engine_context;
};
void GuColdInitialize(struct gu_cold *);
void GuColdBeginPrepare(struct gu_cold *);
void GuColdPrepare(struct gu_cold *, struct gu_os_bus *, void *, size_t, const u32 *);
void GuColdPowerUp(struct gu_cold *);
void GuColdCancel(struct gu_cold *, BOOLEAN Removed, BOOLEAN PowerLost);
void GuColdRelease(struct gu_cold *);
/* Prepared, powered, not removed: configuration access is meaningful. */
BOOLEAN GuColdReachable(struct gu_cold *);
void GuColdRun(struct gu_cold *, GU_COLD_CHECKPOINT, void *);
#endif
