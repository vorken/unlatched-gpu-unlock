/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_TXN_H
#define GU_PNP_TXN_H
/* Cold-start transaction provider: binds the unmodified unlock engine to the
 * PnP DMA owner. No user-mode interface, no IOCTL, no automatic mode. */
#include "pnp_os.h"
#include "pnp_cold.h"

/* How far the last start got. Recorded verbatim, so append only. */
enum gu_txn_stage {
	GU_TXN_PREPARED = 0,	/* provider ready; waiting for the first Fill */
	GU_TXN_PREPARE_FAILED,
	GU_TXN_SKIPPED,		/* entry reset refused/completed failure; no launch */
	GU_TXN_VERIFY_FAILED,	/* after the reset the device is not intact:
				 * no firmware was loaded or started */
	GU_TXN_PROBE_COMPLETE,	/* mode 1 finished */
	GU_TXN_ENGINE_COMPLETE,	/* mode 2: engine returned success */
	GU_TXN_ENGINE_FAILED,	/* mode 2: engine returned an error */
	GU_TXN_ENGINE_ABORTED,	/* historical mode 2 */
	GU_TXN_COLD_COMPLETE,
	GU_TXN_COLD_BLOCKED
};
#define GU_TXN_VERIFY_IDENTITY 0x01u
#define GU_TXN_VERIFY_COMMAND 0x02u
#define GU_TXN_VERIFY_BARS 0x04u
#define GU_TXN_VERIFY_BAR0 0x08u
#define GU_TXN_VERIFY_ALL 0x0fu
/* Newest engine messages. Large enough for a whole transaction. */
#define GU_TXN_LOG_BYTES 4096
struct gu_txn_status {
	ULONG Version, Mode, Stage;
	ULONG Verify;		/* GU_TXN_VERIFY_* after the entry reset */
	ULONG EngineResult;	/* errno of gpu_unlock_610_unlock, negative */
	ULONG EntryReset;	/* NTSTATUS of the entry reset */
	ULONG PrepareStatus;	/* why the provider could not prepare, else 0 */
	ULONG Resets, ResetFailures;
	ULONG Entry;		/* enum gu_pnp_entry */
	ULONG Exposed, Cancelled, Aborted, Unlocked;
	ULONG ConfigWrites;	/* mode 3: actual MSE write attempts; legacy: requests */
	ULONG ChipId, Command;
	CHAR Log[GU_TXN_LOG_BYTES];	/* last engine messages, newest at the end */
	ULONG EntryResetAttempted, PublicationBlocked;
	struct gu_cold_status Cold;
};
#define GU_TXN_STATUS_VERSION 2

/* Atomic per-load envelope. Trial1 and Trial2 are independent values;
 * the original GCLD ABI remains unchanged inside this pointer-free ABI. */
#define GU_COLD_TRIAL_MAGIC 0x4c544347u /* GCTL */
struct gu_cold_trial {
	ULONG Magic, Version, Bytes, TrialLo, TrialHi, Index, Remaining;
	ULONG LoadTimeLo, LoadTimeHi, BootTimeLo, BootTimeHi;
	ULONG Stage, EntryResetAttempted, Resets, Exposed, PublicationBlocked;
	struct gu_cold_status Cold;
};
_Static_assert(sizeof(struct gu_cold_trial) == 168, "GCTL v1 ABI changed");

NTSTATUS GuPnpTxnInitialize(WDFDEVICE Device, ULONG Mode);
NTSTATUS GuPnpTxnPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated);
/* Record why another component of this driver could not prepare, in the same
 * record as the provider's own results. No effect when no mode was selected. */
void GuPnpTxnFailed(WDFDEVICE Device, NTSTATUS Status, const char *What);
void GuPnpTxnRelease(WDFDEVICE Device);
void GuPnpTxnCleanup(WDFDEVICE Device);
void GuPnpTxnD0Entry(WDFDEVICE Device);
void GuPnpTxnCancel(WDFDEVICE Device, BOOLEAN Removed, BOOLEAN PowerLost);
#endif
