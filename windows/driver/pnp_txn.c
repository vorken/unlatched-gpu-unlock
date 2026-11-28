/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Cold entry runs synchronously in the owner's first Fill. Production mode
 * 3 checks readiness and brackets temporary MSE only. No entry reset, DMA
 * mapping/publication or firmware is allowed. Historical modes 1/2 and their
 * engine integration are compiled only by explicit non-kernel regressions.
 *
 * Mode 4, the single unlock attempt, exists only in the GU_UNLOCK_BUILD image:
 * the same cold entry, and on a ready entry the unmodified engine runs inside
 * the open span. The owner's reset-before-free/fail-stop contracts are
 * unchanged. */
#include "pnp_txn.h"
#include "pnp_hal.h"
#include "pnp_pci_state.h"
#include "pnp_chip.h"
#include "../../kernel/gpu_unlock/unlock_610.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"

#define GU_SS0_UNLOCK 0x88888888u
#define GU_SS1_UNLOCK 0x8u
#define GU_PCI_VENDOR_ID 0x00u
#define GU_PCI_BAR0 0x10u
#define GU_WPR2_HI 0x001fa828u

typedef struct _GU_TXN {
	WDFDEVICE device;
	struct gu_hal hal;
	struct gu_os_bar0 *bar0;
	ULONG mode;
	BOOLEAN prepared;
	struct gu_cold cold;
	struct gu_txn_status status;
	/* Mode 4: the image across the engine's reset, and the attempt's record. */
	struct gu_pci_state pci;
	struct gu_unlock_status unlock;
	NTSTATUS snapshot_status;
	u64 engine_us;
	BOOLEAN engine_ran;
#ifdef GU_UNLOCK_BUILD
	struct gu_teardown_record teardown;
#endif
} GU_TXN, *PGU_TXN;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_TXN, GuGetTxn);

static NTSTATUS GuPnpTxnRun(WDFDEVICE Device, void *Context);
static void GuPnpTxnEnd(WDFDEVICE Device, void *Context);

#ifdef GU_UNLOCK_BUILD
static NTSTATUS GuTxnEngine(void *Context, struct gu_cold *Cold);
static EVT_WDF_WORKITEM GuTxnRewrite;
#endif

#ifdef GU_RETIRED_TRANSACTION_TESTS
static BOOLEAN GuChipReadable(u32 chip)
{
	return chip && chip != ~0u && (chip & 0xffff0000u) != 0xbadf0000u;
}
#endif
static NTSTATUS GuTxnFail(PGU_TXN t, NTSTATUS status, const char *what)
{
	t->status.Stage = GU_TXN_PREPARE_FAILED;
	t->status.PrepareStatus = (ULONG)status;
	GuHalLog(&t->hal, 1, "%s unavailable: %#x; no transaction will run\n", what,
		 (unsigned)status);
	/* The record is what the operator can read after a reboot. */
	(void)GuOsStatusWrite(t->device, &t->status);
	return status;
}

NTSTATUS GuPnpTxnInitialize(WDFDEVICE Device, ULONG Mode)
{
	WDF_OBJECT_ATTRIBUTES attributes;
	PGU_TXN t;
	NTSTATUS status;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_TXN);
	status = WdfObjectAllocateContext(Device, &attributes, (PVOID *)&t);
	if (Mode == GU_MODE_COLD_ENTRY || Mode == GU_MODE_UNLOCK_ATTEMPT)
		(void)GuStartupEvent(GU_ST_PROVIDER_CONTEXT, status, 0, 0, 0, 0);
	if (status == STATUS_OBJECT_NAME_EXISTS) return STATUS_INVALID_DEVICE_STATE;
	if (!NT_SUCCESS(status)) return status;
	/* One claim per load: a device restarted under the same driver image
	 * gets no provider, so nothing is replayed on a later start. */
	if (Mode == GU_MODE_COLD_ENTRY && !GuOsColdClaim()) return STATUS_INVALID_DEVICE_STATE;
	if (Mode == GU_MODE_UNLOCK_ATTEMPT && !GuOsAttemptClaim()) return STATUS_INVALID_DEVICE_STATE;
	t->device = Device;
	t->hal.device = Device;
	t->mode = Mode;
	GuColdInitialize(&t->cold);
#ifdef GU_UNLOCK_BUILD
	/* No difference was ever seen: every entry of the record starts unused. */
	if (Mode == GU_MODE_UNLOCK_ATTEMPT) {
		ULONG i;
		for (i = 0; i < GU_UNLOCK_DIFFS; i++)
			t->unlock.Diff[i].Offset = ~0u;
	}
#endif
	return STATUS_SUCCESS;
}

NTSTATUS GuPnpTxnPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	static const struct gu_pnp_transaction transaction = { GuPnpTxnRun, GuPnpTxnEnd, NULL, GU_PNP_ENTRY_RESET_LEGACY };
	struct gu_pnp_transaction binding = transaction;
	PGU_TXN t = GuGetTxn(Device);
	NTSTATUS status;
	u32 identity = 0, bar = 0;
	u16 command = 0;
	unsigned int i;
	if (t->prepared || t->bar0 || t->hal.bus || t->hal.assets || t->hal.bar0)
		return STATUS_INVALID_DEVICE_STATE;
	RtlZeroMemory(&t->status, sizeof(t->status));
	t->status.Version = GU_TXN_STATUS_VERSION;
	t->status.Mode = t->mode;
	/* A new prepare must not inherit a previous engine's expired budget or
	 * cancellation while checking the device before GuHalBegin. */
	t->hal.timed = FALSE;
	t->hal.cancelled = FALSE;
	t->hal.aborted = FALSE;
	if (!GuOsModeEnabled(t->mode))
		return STATUS_SUCCESS;
	if (t->mode == GU_MODE_COLD_ENTRY) {
		GuColdBeginPrepare(&t->cold);
		binding.EntryPolicy = GU_PNP_ENTRY_COLD_ONLY;
		t->status.PublicationBlocked = 1;
		t->status.Cold = t->cold.status;
	}
#ifdef GU_UNLOCK_BUILD
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) {
		/* The cold checks gate everything as in mode 3; the owner's mapping,
		 * Arm and reset APIs are open for the engine. */
		GuColdBeginPrepare(&t->cold);
		binding.EntryPolicy = GU_PNP_ENTRY_COLD_UNLOCK;
		t->status.Cold = t->cold.status;
		t->cold.engine = GuTxnEngine;
		t->cold.engine_context = t;
	}
#endif

	status = GuOsBusAcquire(Device, &t->hal.bus);
	if (!NT_SUCCESS(status))
		return GuTxnFail(t, status, "bus interface");
	/* The configuration the OS assigned, kept for the post-reset check. */
	if (GuHalConfig32(&t->hal, GU_PCI_VENDOR_ID, &identity) ||
	    (identity & 0xffffu) != 0x10deu || (identity >> 16) != 0x249cu) {
		status = STATUS_DEVICE_CONFIGURATION_ERROR;
		return GuTxnFail(t, status, "PCI identity");
	}
	t->hal.identity_vendor = (u16)identity;
	t->hal.identity_device = (u16)(identity >> 16);
	for (i = 0; i < 6; i++) {
		if (GuHalConfig32(&t->hal, GU_PCI_BAR0 + i * 4, &bar)) {
			status = STATUS_DEVICE_CONFIGURATION_ERROR;
			return GuTxnFail(t, status, "PCI BARs");
		}
		t->hal.bars[i] = bar;
	}
	status = GuOsBar0Map(Device, Raw, Translated, t->hal.bars[0], &t->bar0,
			     &t->hal.bar0, &t->hal.bar0_len);
	if (!NT_SUCCESS(status))
		return GuTxnFail(t, status, "BAR0 mapping");
	t->hal.bar0_mapped = TRUE;
	/* Best effort: the device need not be decoding yet at PrepareHardware. */
#ifdef GU_RETIRED_TRANSACTION_TESTS
	if (t->mode != GU_MODE_COLD_ENTRY && t->mode != GU_MODE_UNLOCK_ATTEMPT) {
		t->hal.chip_prepare = GuOsRegRead((volatile void *)t->hal.bar0);
		t->hal.chip_valid = GuChipReadable(t->hal.chip_prepare);
	} else
#endif
		GuColdPrepare(&t->cold, t->hal.bus, t->hal.bar0, t->hal.bar0_len, t->hal.bars);
#if defined(GU_RETIRED_TRANSACTION_TESTS) || defined(GU_UNLOCK_BUILD)
	if (t->mode == GU_MODE_UNLOCK || t->mode == GU_MODE_UNLOCK_ATTEMPT) {
		/* Read here, not in the start path. A file that is missing leaves
		 * the device unbound to any transaction: it simply starts. */
		status = GuOsAssetsLoad(Device, &t->hal.assets);
		if (!NT_SUCCESS(status))
			return GuTxnFail(t, status, "firmware files");
	}
#endif
#ifdef GU_UNLOCK_BUILD
	/* Before the first Fill: whether this attempt already ran in an earlier
	 * boot. Read here, with the firmware, not in the start path. */
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) GuOsAttemptMarker();
#endif
	/* Before the owner prepares: that is what the owner requires. */
	binding.Context = Device;
	status = GuPnpDmaSetTransaction(Device, &binding);
	if (!NT_SUCCESS(status))
		return GuTxnFail(t, status, "transaction binding");
	t->prepared = TRUE;
	t->status.Stage = GU_TXN_PREPARED;
	(void)GuHalConfig16(&t->hal, PCI_COMMAND, &command);
	t->status.Command = command;
	GuHalLog(&t->hal, 0, "prepared in mode %lu: command=%#x BAR0=%#x chip=%#x\n",
		 (unsigned long)t->mode, (unsigned)command, (unsigned)t->hal.bars[0],
		 (unsigned)t->hal.chip_prepare);
	/* Recorded now, so a start that never finishes still says how far it got. */
	(void)GuOsStatusWrite(Device, &t->status);
	return STATUS_SUCCESS;
}

void GuPnpTxnFailed(WDFDEVICE Device, NTSTATUS Status, const char *What)
{
	PGU_TXN t = GuGetTxn(Device);
	/* Inert, or never prepared in a selected mode: nothing was going to run. */
	if (!t->status.Mode)
		return;
	(void)GuTxnFail(t, Status, What);
}

/* Read-only check that the reset left the device usable by its real driver.
 * Any difference means no firmware is launched: the engine would then work on
 * registers the OS no longer routes to the device. */
#ifdef GU_RETIRED_TRANSACTION_TESTS
static ULONG GuTxnVerify(PGU_TXN t)
{
	ULONG mask = 0;
	u32 identity = 0, bar = 0, chip = ~0u;
	u16 command = 0;
	u64 deadline;
	unsigned int i;
	BOOLEAN same = TRUE;
	if (!GuHalConfig32(&t->hal, GU_PCI_VENDOR_ID, &identity) &&
	    (u16)identity == t->hal.identity_vendor &&
	    (u16)(identity >> 16) == t->hal.identity_device)
		mask |= GU_TXN_VERIFY_IDENTITY;
	if (!GuHalConfig16(&t->hal, PCI_COMMAND, &command)) {
		t->status.Command = command;
		if (command & PCI_COMMAND_MEMORY)
			mask |= GU_TXN_VERIFY_COMMAND;
	}
	for (i = 0; i < 6; i++) {
		if (GuHalConfig32(&t->hal, GU_PCI_BAR0 + i * 4, &bar) || bar != t->hal.bars[i])
			same = FALSE;
	}
	if (same)
		mask |= GU_TXN_VERIFY_BARS;
	/* Configuration can be ready before BAR0, exactly as after the engine's
	 * own reset; wait the same bounded second for it. */
	deadline = GuOsClockUs() + 1000000ull;
	for (;;) {
		chip = GuHalRead32(&t->hal, 0);
		if (GuChipReadable(chip) ||
		    GuOsClockUs() >= deadline)
			break;
		GuOsDelayUs(2000);
	}
	t->status.ChipId = chip;
	if (GuChipReadable(chip) && GuPmcIsGa104(chip) &&
	    (!t->hal.chip_valid || chip == t->hal.chip_prepare))
		mask |= GU_TXN_VERIFY_BAR0;
	return mask;
}
#endif

static void GuTxnColdStatus(PGU_TXN t, const struct gu_cold_status *Cold)
{
	t->status.Cold = *Cold;
	t->status.Command = Cold->RestoredCommand != ~0u ? Cold->RestoredCommand :
		Cold->EnabledCommand != ~0u ? Cold->EnabledCommand : Cold->OriginalCommand;
	t->status.ChipId = Cold->Chip;
	t->status.ConfigWrites = ((Cold->Flags & GU_COLD_ENABLE_ATTEMPTED) ? 1u : 0u) +
		((Cold->Flags & GU_COLD_RESTORE_ATTEMPTED) ? 1u : 0u);
	if (Cold->Flags & GU_COLD_FINISHED)
		t->status.Stage = Cold->Result == GU_COLD_READY ? GU_TXN_COLD_COMPLETE : GU_TXN_COLD_BLOCKED;
}
static NTSTATUS GuColdCheckpoint(void *Context, const struct gu_cold_status *Cold)
{
	PGU_TXN t = Context;
	NTSTATUS status;
	/* The first pre-mutation checkpoint is reached only from the owner's
	 * Fill, with first-prepare/D0/config admission established. No token
	 * consumption occurs for final-only checkpoints of skipped entries. */
	if ((Cold->Flags & (GU_COLD_ORIGINAL_VALID | GU_COLD_FINISHED)) == GU_COLD_ORIGINAL_VALID) {
#ifdef GU_UNLOCK_BUILD
		status = t->mode == GU_MODE_UNLOCK_ATTEMPT ? GuOsAttemptConsume() : GuOsColdConsume();
#else
		/* The admission-only image has no attempt token: nothing of mode 4 is linked into it. */
		status = GuOsColdConsume();
#endif
		if (status != STATUS_SUCCESS) return status;
	}
	GuTxnColdStatus(t, Cold);
	status = GuOsStatusWrite(t->device, &t->status);
#ifdef GU_UNLOCK_BUILD
	/* From here the attempt is consumed: a trace or record write that fails
	 * is a lost observation, never a reason to touch the device differently. */
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) {
		(void)GuStartupEvent(GU_ST_CHECKPOINT, status, Cold->Flags, Cold->Result, Cold->OriginalCommand, 0);
		return STATUS_SUCCESS;
	}
#endif
	if (GuStartupEvent(GU_ST_CHECKPOINT, status, Cold->Flags, Cold->Result, Cold->OriginalCommand, 0) != STATUS_SUCCESS && status == STATUS_SUCCESS)
		return STATUS_DATA_ERROR;
	return status;
}

#ifdef GU_UNLOCK_BUILD
/* The attempt's record, from what is known now. Rewritten at every step, so
 * a start that never returns still shows the last one. */
static NTSTATUS GuTxnUnlockWrite(PGU_TXN t)
{
	const struct gu_attempt *attempt = GuOsAttempt();
	struct gu_unlock_status *u = &t->unlock;
	ULONG i;
	u->Magic = GU_UNLOCK_MAGIC; u->Version = GU_UNLOCK_VERSION; u->Bytes = sizeof(*u);
	u->AttemptLo = attempt->IdLo; u->AttemptHi = attempt->IdHi;
	u->ArmLo = attempt->ArmLo; u->ArmHi = attempt->ArmHi; u->ArmAgeSeconds = attempt->AgeSeconds;
	u->Policy = attempt->Policy;
	u->ConsumeStatus = (ULONG)attempt->ConsumeStatus;
	u->ReadbackStatus = (ULONG)attempt->ReadbackStatus; u->Readback = attempt->Readback;
	u->FlushStatus = (ULONG)attempt->FlushStatus;
	u->MarkerStatus = (ULONG)attempt->MarkerStatus;
	u->Durable = attempt->Durable; u->UndurableAccepted = attempt->UndurableAccepted;
	u->ReplayRefused = attempt->ReplayRefused;
	if (attempt->ReplayRefused && u->Stage == GU_UNLOCK_NOT_REACHED)
		u->Stage = GU_UNLOCK_REPLAY_REFUSED;
	u->Refusal = attempt->Refusal;
	u->LaterFlushStatus = (ULONG)attempt->LaterFlushStatus;
	u->SnapshotStatus = (ULONG)t->snapshot_status;
	u->EngineLo = (ULONG)t->engine_us; u->EngineHi = (ULONG)(t->engine_us >> 32);
	u->Ss0Before = t->cold.status.Ss0; u->Ss1Before = t->cold.status.Ss1;
	u->Exposed = t->status.Exposed; u->Resets = t->status.Resets; u->ResetFailures = t->status.ResetFailures;
	u->Retained = t->hal.retained; u->Aborted = t->hal.aborted;
	u->Cancelled = t->status.Cancelled || t->cold.cancelled;
	u->CommandOriginal = t->cold.status.OriginalCommand;
	/* From the image while it exists. Once there was none, or it is released,
	 * what the record already holds stays: unused entries, or the last counts. */
	if (t->pci.valid) {
		u->SnapshotBytes = t->pci.bytes;
		RtlCopyMemory(u->Diff, t->pci.diff, sizeof(u->Diff));
		u->Observations = t->pci.observations; u->FailedObservations = t->pci.failed;
		u->FinalDifferences = t->pci.final_differences;
		u->Listed = t->pci.listed;
		u->HeaderDifferences = u->CapabilityDifferences = u->VendorDifferences = 0;
		for (i = 0; i < t->pci.listed; i++)
			switch (t->pci.diff[i].Owner) {
			case GU_UNLOCK_OWNER_HEADER: u->HeaderDifferences++; break;
			case GU_UNLOCK_OWNER_CAPABILITY: u->CapabilityDifferences++; break;
			case GU_UNLOCK_OWNER_VENDOR: u->VendorDifferences++; break;
			default: break;
			}
	}
	RtlCopyMemory(u->Log, t->hal.log, sizeof(u->Log));
	u->Log[sizeof(u->Log) - 1] = 0;
	if (t->pci.handoff) (void)GuPciHandoffWrite(t->device, &t->pci);
	return GuOsUnlockWrite(t->device, u);
}

/* Read-only comparison. End can separately restore the captured MSI; the
 * latest comparison records the differences still present afterwards. */
static void GuTxnObserve(PGU_TXN t)
{
	ULONG differing = GuPciObserve(&t->pci);
	t->unlock.Stage = GU_UNLOCK_OBSERVED;
	(void)GuStartupEvent(GU_ST_UNLOCK_OBSERVE, differing == ~0u ? STATUS_DEVICE_CONFIGURATION_ERROR : STATUS_SUCCESS,
			     t->pci.final_differences, t->pci.listed, t->pci.failed, 0);
}

/* The engine hook of the cold entry: decode on, entry ready, the token spent
 * and made durable. */
static NTSTATUS GuTxnEngine(void *Context, struct gu_cold *Cold)
{
	PGU_TXN t = Context;
	struct gu_unlock_status *u = &t->unlock;
	struct gpu_unlock_610_shared shared;
	u32 ss0 = ~0u, ss1 = ~0u;
	u64 start;
	u16 command = 0xffff;
	int result;
	if (t->cold.cancelled || t->cold.removed) {
		t->unlock.Stage = GU_UNLOCK_SKIPPED;
		(void)GuTxnUnlockWrite(t);
		return STATUS_SUCCESS;
	}
	t->unlock.Stage = GU_UNLOCK_HOOK;
	(void)GuStartupEvent(GU_ST_UNLOCK_HOOK, STATUS_SUCCESS, Cold->status.OriginalCommand, Cold->status.EnabledCommand, 0, 0);
	/* One image of what the OS had programmed, before anything is launched.
	 * Without it the engine does not run: there would be no evidence of what
	 * its reset changed. */
	t->snapshot_status = GuPciSnapshot(&t->pci, t->hal.bus);
	t->unlock.Stage = GU_UNLOCK_SNAPSHOT;
	(void)GuStartupEvent(GU_ST_UNLOCK_SNAPSHOT, t->snapshot_status, t->pci.bytes, 0, 0, 0);
	(void)GuTxnUnlockWrite(t);
	if (!NT_SUCCESS(t->snapshot_status)) {
		GuHalLog(&t->hal, 1, "no configuration image (%#x); the engine will not run\n",
			 (unsigned)t->snapshot_status);
		return t->snapshot_status;
	}

	/* The unmodified engine, on the owner's mappings, inside this span. Its
	 * own pci_restore_state() observes the configuration space right after
	 * its reset, and writes nothing. */
	RtlZeroMemory(&shared, sizeof(shared));
	t->hal.pci = &t->pci;
	GuHalBegin(&t->hal);
	t->unlock.Stage = GU_UNLOCK_ENGINE;
	(void)GuStartupEvent(GU_ST_UNLOCK_ENGINE, STATUS_PENDING, 0, 0, 0, 0);
	(void)GuTxnUnlockWrite(t);
	start = GuOsClockUs();
	result = gpu_unlock_610_load_shared(&t->hal.pdev, &shared);
	if (!result)
		result = gpu_unlock_610_unlock(&t->hal.pdev, &shared, false);
	gpu_unlock_610_release_shared(&shared);
	ss0 = GuHalRead32(&t->hal, GU_FEAT_SS0_OFFSET);
	ss1 = GuHalRead32(&t->hal, GU_FEAT_SS1_OFFSET);
	u->PlmAfter = GuHalRead32(&t->hal, GU_FEAT_PLM_OFFSET);
	u->Wpr2HiAfter = GuHalRead32(&t->hal, GU_WPR2_HI);
	t->engine_us = GuOsClockUs() - start;
	GuHalEnd(&t->hal);
	t->hal.pci = NULL;
	t->engine_ran = TRUE;
	(void)GuHalConfig16(&t->hal, PCI_COMMAND, &command);
	u->EngineResult = (ULONG)(LONG)result;
	u->Ss0After = ss0; u->Ss1After = ss1; u->CommandAfterEngine = command;
	t->status.EngineResult = (ULONG)(LONG)result;
	t->status.Unlocked = !result && ss0 == GU_SS0_UNLOCK && (ss1 & 0xfu) == GU_SS1_UNLOCK;
	t->status.Stage = t->hal.cancelled || t->hal.aborted ? GU_TXN_ENGINE_ABORTED :
		result ? GU_TXN_ENGINE_FAILED : GU_TXN_ENGINE_COMPLETE;
	t->unlock.Stage = GU_UNLOCK_ENGINE_DONE;
	(void)GuStartupEvent(GU_ST_UNLOCK_ENGINE, (NTSTATUS)(ULONG)(LONG)result, ss0, ss1, (ULONG)t->engine_us, 0);
	(void)GuTxnUnlockWrite(t);

	/* The engine's reset is over. What it changed in the configuration space
	 * is recorded here, and again in End after any shutdown reset the owner
	 * still owed. The span's restore returns only its decode bit. End then
	 * handles the separately reviewed MSI-only replay after quiescence. */
	GuTxnObserve(t);
	(void)GuTxnUnlockWrite(t);
	return STATUS_SUCCESS;
}

/* Runs later in a system worker thread, without PnP/power serialization.
 * A token whose flush failed during the start gets one more try here: later
 * in the boot the hive accepts it. The record is then written again as it
 * was last composed; nothing is recomposed from released resources. */
static void GuTxnRewrite(WDFWORKITEM Item)
{
	WDFDEVICE device = WdfWorkItemGetParentObject(Item);
	PGU_TXN t = GuGetTxn(device);
	NTSTATUS status;
	GuOsAttemptFlushLater();
	t->unlock.LaterFlushStatus = (ULONG)GuOsAttempt()->LaterFlushStatus;
	status = GuOsUnlockWrite(device, &t->unlock);
	(void)GuStartupEvent(GU_ST_UNLOCK_REWRITE, status, t->unlock.Stage, t->unlock.LaterFlushStatus, 0, 0);
	WdfObjectDelete(Item);
}

/* End of the attempt: after the owner's shutdown, so a reset it owed is over. */
static void GuTxnUnlockEnd(PGU_TXN t)
{
	NTSTATUS status = STATUS_SUCCESS;
	u16 command = 0xffff;
	const struct gu_attempt *attempt = GuOsAttempt();
	if (t->pci.valid) {
		if (GuColdReachable(&t->cold)) {
			/* All firmware work and any owner shutdown reset are finished.
			 * Restore the captured MSI only after successful reset/quiescence,
			 * while PnP serialization still excludes NVIDIA's next start. */
			if (t->status.Resets && !t->status.ResetFailures &&
			    !t->cold.cancelled && !t->cold.removed && !t->hal.cancelled) {
				status = GuPciMsiRestore(&t->pci);
				if (status != STATUS_SUCCESS) {
					t->status.Unlocked = 0;
					t->status.Stage = GU_TXN_VERIFY_FAILED;
				}
				if (t->pci.handoff) {
					struct gu_handoff_record *r = t->pci.handoff;
					t->status.ConfigWrites += r->Writes;
					GuHalLog(&t->hal, status != STATUS_SUCCESS,
						"MSI handoff: outcome=%lu status=%#x offset=%#x writes=%lu; NVIDIA start unverified\n",
						(unsigned long)r->Outcome, (unsigned)status,
						(unsigned)r->Offset, (unsigned long)r->Writes);
				}
			}
			GuTxnObserve(t);
		}
		else {
			status = STATUS_DEVICE_NOT_READY;
			GuPciObservationUnavailable(&t->pci);
			t->unlock.Stage = GU_UNLOCK_OBSERVED;
			if (t->pci.handoff && t->pci.handoff->Offset) {
				t->pci.handoff->Outcome = GU_MSI_FAILED;
				t->pci.handoff->RestoreStatus = (ULONG)status;
				t->status.Unlocked = 0;
				t->status.Stage = GU_TXN_VERIFY_FAILED;
			}
		}
		/* An unavailable Command read must not leave a stale/default value. */
		t->unlock.CommandFinal = GuHalConfig16(&t->hal, PCI_COMMAND, &command) ? 0xffffu : command;
	} else if (t->unlock.Stage == GU_UNLOCK_NOT_REACHED && attempt->Refusal!=GU_REFUSAL_NONE) {
		/* The hook was never entered because the token was refused: no store
		 * made it durable, or a replay could not be ruled out. */
		t->unlock.Stage = GU_UNLOCK_TOKEN_NOT_DURABLE;
	}
	(void)GuStartupEvent(GU_ST_UNLOCK_OBSERVE, status, t->unlock.Stage, t->pci.final_differences, t->pci.listed, 0);
	(void)GuTxnUnlockWrite(t);
	/* Once more after this start has returned. */
	(void)GuOsQueueWork(t->device, GuTxnRewrite);
}
#endif

static NTSTATUS GuPnpTxnRun(WDFDEVICE Device, void *Context)
{
	PGU_TXN t = GuGetTxn(Device);
#ifdef GU_RETIRED_TRANSACTION_TESTS
	struct gpu_unlock_610_shared shared;
	u32 ss0, ss1;
	int result;
#endif
	UNREFERENCED_PARAMETER(Context);
	/* Cannot happen: the owner only runs a transaction the provider bound. */
	if (!t->prepared)
		return STATUS_INVALID_DEVICE_STATE;
	if (t->mode == GU_MODE_COLD_ENTRY
#ifdef GU_UNLOCK_BUILD
	    || t->mode == GU_MODE_UNLOCK_ATTEMPT
#endif
	    ) {
		(void)GuStartupEvent(GU_ST_FILL, STATUS_SUCCESS, t->cold.prepares, t->cold.powered, t->cold.cancelled, t->cold.attempted);
		GuColdRun(&t->cold, GuColdCheckpoint, t);
		GuTxnColdStatus(t, &t->cold.status);
#ifdef GU_UNLOCK_BUILD
		if (t->engine_ran && t->cold.status.Result == GU_COLD_READY) {
			/* The engine stage says what happened inside the span; a span
			 * that did not close cleanly keeps its own cold result. */
			int result = (int)(LONG)t->status.EngineResult;
			t->status.Stage = t->hal.cancelled || t->hal.aborted ? GU_TXN_ENGINE_ABORTED :
				result ? GU_TXN_ENGINE_FAILED : GU_TXN_ENGINE_COMPLETE;
		}
#endif
		(void)GuStartupEvent(GU_ST_COLD_END, STATUS_SUCCESS, t->cold.status.Result, t->cold.status.Flags, t->cold.status.MmioReads, t->status.ConfigWrites);
		return STATUS_SUCCESS;
	}
#ifdef GU_RETIRED_TRANSACTION_TESTS
	t->status.Verify = GuTxnVerify(t);
	if (t->status.Verify != GU_TXN_VERIFY_ALL) {
		t->status.Stage = GU_TXN_VERIFY_FAILED;
		GuHalLog(&t->hal, 1, "device not intact after the reset: verify=%#lx chip=%#x command=%#x\n",
			 (unsigned long)t->status.Verify, (unsigned)t->status.ChipId,
			 (unsigned)t->status.Command);
		return STATUS_SUCCESS;
	}
	if (t->mode == GU_MODE_PROBE) {
		t->status.Stage = GU_TXN_PROBE_COMPLETE;
		return STATUS_SUCCESS;
	}

	RtlZeroMemory(&shared, sizeof(shared));
	GuHalBegin(&t->hal);
	result = gpu_unlock_610_load_shared(&t->hal.pdev, &shared);
	if (!result)
		result = gpu_unlock_610_unlock(&t->hal.pdev, &shared, false);
	gpu_unlock_610_release_shared(&shared);
	ss0 = GuHalRead32(&t->hal, GU_FEAT_SS0_OFFSET);
	ss1 = GuHalRead32(&t->hal, GU_FEAT_SS1_OFFSET);
	GuHalEnd(&t->hal);

	t->status.EngineResult = (ULONG)(LONG)result;
	t->status.ConfigWrites = t->hal.config_writes;
	t->status.Unlocked = !result && ss0 == GU_SS0_UNLOCK && (ss1 & 0xfu) == GU_SS1_UNLOCK;
	if (t->hal.cancelled || t->hal.aborted)
		t->status.Stage = GU_TXN_ENGINE_ABORTED;
	else
		t->status.Stage = result ? GU_TXN_ENGINE_FAILED : GU_TXN_ENGINE_COMPLETE;
	return STATUS_SUCCESS;
#else
	return STATUS_NOT_SUPPORTED;
#endif
}

static void GuPnpTxnEnd(WDFDEVICE Device, void *Context)
{
	PGU_TXN t = GuGetTxn(Device);
	struct gu_pnp_status owner;
	UNREFERENCED_PARAMETER(Context);
	/* Runs after the owner's shutdown, so its counts are final. */
	GuPnpDmaGetStatus(Device, &owner);
	t->status.EntryReset = (ULONG)owner.entry_reset;
	t->status.Entry = owner.entry;
	t->status.EntryResetAttempted = owner.entry == GU_PNP_ENTRY_OK || owner.entry == GU_PNP_ENTRY_SKIPPED;
	t->status.Resets = owner.resets;
	t->status.ResetFailures = owner.reset_failures;
	t->status.Exposed = owner.exposed;
	t->status.Cancelled = owner.cancelled || t->hal.cancelled ||
		(t->mode == GU_MODE_COLD_ENTRY && t->cold.cancelled);
	t->status.Aborted = t->hal.aborted;
	if (owner.entry == GU_PNP_ENTRY_SKIPPED)
		t->status.Stage = GU_TXN_SKIPPED;
#ifdef GU_UNLOCK_BUILD
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) GuTxnUnlockEnd(t);
#endif
	GuHalLog(&t->hal, 0, "start finished: stage=%lu engine=%ld entry=%#lx verify=%#lx resets=%lu failed=%lu exposed=%lu cancelled=%lu aborted=%lu unlocked=%lu\n",
		 (unsigned long)t->status.Stage, (long)t->status.EngineResult,
		 (unsigned long)t->status.EntryReset, (unsigned long)t->status.Verify,
		 (unsigned long)t->status.Resets, (unsigned long)t->status.ResetFailures,
		 (unsigned long)t->status.Exposed, (unsigned long)t->status.Cancelled,
		 (unsigned long)t->status.Aborted, (unsigned long)t->status.Unlocked);
	RtlCopyMemory(t->status.Log, t->hal.log, sizeof(t->status.Log));
	t->status.Log[sizeof(t->status.Log) - 1] = 0;
	(void)GuOsStatusWrite(Device, &t->status);
#ifdef GU_UNLOCK_BUILD
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) (void)GuTxnUnlockWrite(t);
#endif
}

static void GuTxnDropResources(PGU_TXN t)
{
	GuColdRelease(&t->cold);
	GuPciRelease(&t->pci);
	GuOsAssetsRelease(t->hal.assets);
	t->hal.assets = NULL;
	if (t->hal.bar0_mapped) {
		GuOsBar0Unmap(t->bar0);
		t->bar0 = NULL;
		t->hal.bar0 = NULL;
		t->hal.bar0_mapped = FALSE;
	}
	if (t->hal.bus) {
		GuOsBusRelease(t->hal.bus);
		t->hal.bus = NULL;
	}
	t->prepared = FALSE;
}
void GuPnpTxnRelease(WDFDEVICE Device)
{
	PGU_TXN t = GuGetTxn(Device);
	/* After the owner released, so unbinding is permitted. */
	(void)GuPnpDmaSetTransaction(Device, NULL);
#ifdef GU_UNLOCK_BUILD
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT && t->engine_ran && !t->teardown.Magic) {
		struct gu_pnp_status owner;
		ULONG flags = GU_TD_ENGINE_RAN;
		if (t->cold.prepared) flags |= GU_TD_PREPARED;
		if (InterlockedCompareExchange(&t->cold.powered, 0, 0)) flags |= GU_TD_POWERED;
		if (InterlockedCompareExchange(&t->cold.removed, 0, 0)) flags |= GU_TD_REMOVED;
		if (InterlockedCompareExchange(&t->cold.cancelled, 0, 0)) flags |= GU_TD_CANCELLED;
		if (t->hal.bus) flags |= GU_TD_BUS_HELD;
		GuPciTeardownCapture(&t->teardown, t->hal.bus, t->pci.bytes,
			t->pci.handoff ? t->pci.handoff->Offset : 0, flags);
		GuPnpDmaGetStatus(Device, &owner);
		t->teardown.OwnerResets = owner.resets; t->teardown.OwnerResetFailures = owner.reset_failures;
		/* Diagnostic plain persistence only; never changes the release result,
		 * the GPHF final image, or the original engine/repair outcome. */
		(void)GuPciTeardownWrite(Device, &t->teardown);
	}
	/* The record exactly as it was last composed: the image and the cold state
	 * are about to be released, and must not be re-read for this rewrite. */
	if (t->mode == GU_MODE_UNLOCK_ATTEMPT) (void)GuOsUnlockWrite(Device, &t->unlock);
#endif
	GuTxnDropResources(t);
}
void GuPnpTxnCleanup(WDFDEVICE Device)
{
	PGU_TXN t = GuGetTxn(Device);
	/* WDF children/locks are already gone, and with them any work item. Cold
	 * admission allocated no DMA buffers; only our raw mapping, image and
	 * interface remain. */
	if (t->mode == GU_MODE_COLD_ENTRY
#ifdef GU_UNLOCK_BUILD
	    || t->mode == GU_MODE_UNLOCK_ATTEMPT
#endif
	    ) GuTxnDropResources(t);
}
void GuPnpTxnD0Entry(WDFDEVICE Device)
{
	PGU_TXN t = GuGetTxn(Device);
	if (t->mode == GU_MODE_COLD_ENTRY
#ifdef GU_UNLOCK_BUILD
	    || t->mode == GU_MODE_UNLOCK_ATTEMPT
#endif
	    ) GuColdPowerUp(&t->cold);
}
void GuPnpTxnCancel(WDFDEVICE Device, BOOLEAN Removed, BOOLEAN PowerLost)
{
	PGU_TXN t = GuGetTxn(Device);
	if (t->mode == GU_MODE_COLD_ENTRY
#ifdef GU_UNLOCK_BUILD
	    || t->mode == GU_MODE_UNLOCK_ATTEMPT
#endif
	    ) GuColdCancel(&t->cold, Removed, PowerLost);
}
