/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_HANDOFF_H
#define GU_PNP_HANDOFF_H
#include "pnp_os.h"

#define GU_HANDOFF_MAGIC 0x46485047u /* GPHF */
#define GU_HANDOFF_VERSION 1u
#define GU_HANDOFF_DWORDS 1024u
#define GU_HANDOFF_BEFORE 1u
#define GU_HANDOFF_RESET 2u
#define GU_HANDOFF_FINAL 4u
enum gu_msi_outcome {
	GU_MSI_NOT_APPLICABLE = 0, GU_MSI_PENDING, GU_MSI_UNCHANGED,
	GU_MSI_RESTORED, GU_MSI_FAILED
};
/* Separate from GULK v2: all images have this same attempt identity. Missing
 * image bits mean the corresponding array is unavailable, not a zero image.
 * Reset is the first successful post-reset observation, before any replay.
 * Final is the latest successful comparison, not a post-NVIDIA sample. */
struct gu_handoff_record {
	ULONG Magic, Version, Bytes, AttemptLo, AttemptHi, SnapshotBytes, ImageValid;
	ULONG AdmissionStatus, RestoreStatus, Outcome, Calls, Writes;
	ULONG Offset, Length, LastWriteOffset, LastWriteLength, LastWriteExpected;
	ULONG LastWriteActual, LastWriteStatus, ResetReadStatus, FinalReadStatus;
	ULONG BeforeRestoreDifferences, FinalDifferences;
	ULONG ControlBefore, ControlReset, ControlFinal, TimeLo, TimeHi, Reserved[4];
	u32 Before[GU_HANDOFF_DWORDS], Reset[GU_HANDOFF_DWORDS], Final[GU_HANDOFF_DWORDS];
};
_Static_assert(sizeof(struct gu_handoff_record) == 12416, "GPHF v1 ABI");
/* Independent release-time diagnostic. GPHF/GULK's pre-handoff images and
 * pairing fields are never replaced by this later observation. */
#define GU_TEARDOWN_MAGIC 0x44545047u /* GPTD */
#define GU_TEARDOWN_VERSION 1u
#define GU_TD_ENGINE_RAN 1u
#define GU_TD_PREPARED 2u
#define GU_TD_POWERED 4u
#define GU_TD_REMOVED 8u
#define GU_TD_BUS_HELD 16u
#define GU_TD_CANCELLED 32u
#define GU_TD_MSI_HEADER 64u
enum gu_teardown_unavailable {
	GU_TD_AVAILABLE = 0, GU_TD_NO_BUS, GU_TD_BAD_SIZE,
	GU_TD_SHORT_READ, GU_TD_WRONG_IDENTITY, GU_TD_WRONG_HEADER
};
struct gu_teardown_record {
	ULONG Magic, Version, Bytes, AttemptLo, AttemptHi, Reason;
	ULONG ReadStatus, ReadBytes, ImageValid, ExpectedIdentity, ObservedIdentity;
	ULONG Command, MsiOffset, MsiControl, Flags;
	ULONG TimeLo, TimeHi, BootLo, BootHi, ClockLo, ClockHi;
	ULONG Unavailable, RequestedBytes, OwnerResets, OwnerResetFailures, Reserved[7];
	u32 Image[GU_HANDOFF_DWORDS];
};
_Static_assert(sizeof(struct gu_teardown_record) == 4224, "GPTD v1 ABI");
struct gu_pci_state;
#ifdef GU_UNLOCK_BUILD
NTSTATUS GuPciHandoffPrepare(struct gu_pci_state *State);
void GuPciHandoffResetImage(struct gu_pci_state *State);
NTSTATUS GuPciMsiRestore(struct gu_pci_state *State);
NTSTATUS GuPciHandoffWrite(WDFDEVICE Device, const struct gu_pci_state *State);
void GuPciTeardownCapture(struct gu_teardown_record *Record, struct gu_os_bus *Bus,
	ULONG Bytes, ULONG MsiOffset, ULONG Flags);
NTSTATUS GuPciTeardownWrite(WDFDEVICE Device, const struct gu_teardown_record *Record);
#endif
#endif
