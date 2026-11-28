/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_MSE_H
#define GU_PNP_MSE_H
#include "pnp_os.h"
#define GU_RESET_PROBE_MAGIC 0x53525547u /* GURS, little endian */
#define GU_RESET_PROBE_VERSION 1u
#define GU_RESET_PROBE_CAPACITY 32u
enum gu_reset_probe_event { GU_RP_PRE_ADAPTER=1, GU_RP_POST_ADAPTER, GU_RP_D0_ENTRY,
    GU_RP_FILL_BEFORE, GU_RP_AFTER_ENABLE, GU_RP_ENTRY, GU_RP_AFTER_RESTORE,
    GU_RP_FINISH, GU_RP_FILL_LATER, GU_RP_FLUSH, GU_RP_D0_EXIT, GU_RP_SURPRISE,
    GU_RP_RELEASE, GU_RP_QUERY_STOP, GU_RP_QUERY_REMOVE,
    GU_RP_BEFORE_RESET, GU_RP_AFTER_RESET, GU_RP_RESET_ENTRY };
enum gu_reset_probe_skip { GU_RP_READ=0, GU_RP_NOT_REQUESTED, GU_RP_REMOVED,
    GU_RP_NOT_D0, GU_RP_CONFIG_INVALID, GU_RP_DECODE_OFF, GU_RP_PM_UNKNOWN,
    GU_RP_PM_NOT_D0, GU_RP_NO_MAPPING, GU_RP_BAR_CHANGED, GU_RP_REPEAT_FILL,
    GU_RP_NO_ADAPTER, GU_RP_CANCELLED, GU_RP_NOT_FIRST_PREPARE, GU_RP_JOURNAL_FAILED,
    GU_RP_NOT_ARMED };
enum gu_reset_probe_assessment { GU_RP_UNASSESSED=0, GU_RP_INACCESSIBLE,
    GU_RP_WRONG_CHIP, GU_RP_GFW_TIMEOUT, GU_RP_WPR2_UP,
    GU_RP_ALREADY_UNLOCKED, GU_RP_CANDIDATE, GU_RP_FLR_UNCONFIRMED,
    GU_RP_ENTRY_CANCELLED, GU_RP_CONFIG_CHANGED };
enum gu_reset_probe_outcome { GU_RP_PENDING=0, GU_RP_SKIPPED, GU_RP_ENABLE_FAILED,
    GU_RP_ENTRY_BLOCKED, GU_RP_ENTRY_CANDIDATE, GU_RP_RESTORE_UNVERIFIED,
    GU_RP_RUN_CANCELLED, GU_RP_STATE_CHANGED,
    GU_RP_RESET_UNAVAILABLE, GU_RP_RESET_FAILED, GU_RP_RESET_STATE_FAILED,
    GU_RP_RESET_COMPLETE, GU_RP_RESET_DISARMED };
#define GU_RP_RESET_CONSUMED 8192u
#define GU_RP_RESET_INTENT 512u
#define GU_RP_RESET_ISSUED 1024u
#define GU_RP_RESET_COMPLETED 2048u
#define GU_RP_STATE_VERIFIED 4096u
#define GU_RP_VERIFY_ID 1u
#define GU_RP_VERIFY_BARS 2u
#define GU_RP_VERIFY_COMMAND 4u
#define GU_RP_VERIFY_PM 8u
#define GU_RP_VERIFY_CHIP 16u
#define GU_RP_VERIFY_SELECTORS 32u
#define GU_RP_VERIFY_ENTRY 64u
#define GU_RP_VERIFY_ALL 127u
#define GU_RP_ORIGINAL_VALID 1u
#define GU_RP_ENABLE_ATTEMPTED 2u
#define GU_RP_ENABLE_EXACT 4u
#define GU_RP_ENABLE_VERIFIED 8u
#define GU_RP_RESTORE_ATTEMPTED 16u
#define GU_RP_RESTORE_VERIFIED 32u
#define GU_RP_COMMAND_CHANGED 64u
#define GU_RP_RUN_STARTED 128u
#define GU_RP_RUN_FINISHED 256u
/* Sticky transaction summary. Status fields are NTSTATUS bit patterns;
 * bytes fields are the exact SetBusData result, never a Boolean. */
struct gu_reset_probe_trace {
    ULONG Flags, Gate, Outcome, OriginalCommand, RequestedCommand, EnabledCommand;
    ULONG EnableBytes, EnableStatus, RestoreBeforeCommand, RestoreRequestedCommand;
    ULONG RestoreCommand, RestoreBytes, RestoreStatus, PollCount, MmioReads;
    ULONG FirstGfwPlm, FirstGfwBoot, FirstGfwCpuctl, FirstGfwResult;
    ULONG WaitStartLo, WaitStartHi, WaitElapsedLo, WaitElapsedHi, LastPollLo, LastPollHi;
    ULONG ResetQueryStatus, ResetInterfaceSize, ResetInterfaceVersion, SupportedResetTypes;
    ULONG RequestStatus, CompletionStatus, CompletionCount, WaitStatus;
    ULONG RequestLo, RequestHi, CompletionLo, CompletionHi, ReturnLo, ReturnHi;
    ULONG ReenableBytes, ReenableStatus, ReenableCommand, StateVerify;
};
#define GU_RP_VALID_ID 1u
#define GU_RP_VALID_COMMAND 2u
#define GU_RP_VALID_STATUS 4u
#define GU_RP_VALID_BARS 8u
#define GU_RP_VALID_PMCSR 16u
#define GU_RP_VALID_PCIE 32u
#define GU_RP_CHIP_SAMPLED 64u
#define GU_RP_CHIP_READABLE 128u
#define GU_RP_GFW_SAMPLED 256u
#define GU_RP_GFW_READABLE 512u
#define GU_RP_GFW_READY 1024u
#define GU_RP_FEATURE_SAMPLED 2048u
#define GU_RP_FEATURE_READABLE 4096u
#define GU_RP_WPR2_DOWN 8192u
#define GU_RP_SELECTORS_UNLOCKED 16384u
#define GU_RP_PLM_OPEN 32768u
#define GU_RP_PREPARED 1u
#define GU_RP_POWERED 2u
#define GU_RP_IS_REMOVED 4u
#define GU_RP_BAD_CAP_LIST 8u
#define GU_RP_ADAPTER_PRESENT 16u
/* Pointer-free, fixed-width record; no native enum/size_t/BOOLEAN in the ABI. */
struct gu_reset_probe_sample {
	ULONG Sequence, Cycle, Event, PowerState, TimeLo, TimeHi, EndLo, EndHi;
	ULONG Valid, Flags, BusStatus, MapStatus, Identity, Command, PciStatus;
	ULONG Bars[6], PmOffset, PmCsr, PcieOffset, PcieDeviceCaps;
	ULONG Chip, BarSkip, ReadFailureOffset, PreviousWriteStatus;
	ULONG D0Epoch, AdapterStatus, DmaProfile, AddressWidth, DmaVersion, MaxLength;
	ULONG GfwPlm, GfwBoot, GfwCpuctl, FeaturePlm, Ss0, Ss1, Wpr2Hi;
	ULONG GfwResult, EntryAssessment;
	struct gu_reset_probe_trace Trace;
};
struct gu_reset_probe_record {
	ULONG Magic, Version, SampleBytes, Capacity, Count, Dropped, Sequence, LoadTimeLo, LoadTimeHi;
	struct gu_reset_probe_sample Latest, Samples[GU_RESET_PROBE_CAPACITY];
};
NTSTATUS GuResetProbeInitialize(WDFDEVICE Device);
void GuResetProbeCleanup(WDFDEVICE Device);
void GuResetProbeCancel(WDFDEVICE Device, BOOLEAN Removed);
NTSTATUS GuResetProbePrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated);
NTSTATUS GuResetProbeD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuResetProbeD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuResetProbeRelease(WDFDEVICE Device, WDFCMRESLIST Translated);
void GuResetProbeSurprise(WDFDEVICE Device);
NTSTATUS GuResetProbeQueryStop(WDFDEVICE Device);
NTSTATUS GuResetProbeQueryRemove(WDFDEVICE Device);
#endif
