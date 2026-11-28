/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_MSE_H
#define GU_PNP_MSE_H
#include "pnp_os.h"
#define GU_MSE_MAGIC 0x534d5547u /* GUMS, little endian */
#define GU_MSE_VERSION 2u /* corrected chipset guard; same fixed-width layout */
#define GU_MSE_CAPACITY 32u
enum gu_mse_event { GU_MS_PRE_ADAPTER=1, GU_MS_POST_ADAPTER, GU_MS_D0_ENTRY,
    GU_MS_FILL_BEFORE, GU_MS_AFTER_ENABLE, GU_MS_ENTRY, GU_MS_AFTER_RESTORE,
    GU_MS_FINISH, GU_MS_FILL_LATER, GU_MS_FLUSH, GU_MS_D0_EXIT, GU_MS_SURPRISE,
    GU_MS_RELEASE, GU_MS_QUERY_STOP, GU_MS_QUERY_REMOVE };
enum gu_mse_skip { GU_MS_READ=0, GU_MS_NOT_REQUESTED, GU_MS_REMOVED,
    GU_MS_NOT_D0, GU_MS_CONFIG_INVALID, GU_MS_DECODE_OFF, GU_MS_PM_UNKNOWN,
    GU_MS_PM_NOT_D0, GU_MS_NO_MAPPING, GU_MS_BAR_CHANGED, GU_MS_REPEAT_FILL,
    GU_MS_NO_ADAPTER, GU_MS_CANCELLED, GU_MS_NOT_FIRST_PREPARE, GU_MS_JOURNAL_FAILED };
enum gu_mse_assessment { GU_MS_UNASSESSED=0, GU_MS_INACCESSIBLE,
    GU_MS_WRONG_CHIP, GU_MS_GFW_TIMEOUT, GU_MS_WPR2_UP,
    GU_MS_ALREADY_UNLOCKED, GU_MS_CANDIDATE, GU_MS_FLR_UNCONFIRMED,
    GU_MS_ENTRY_CANCELLED, GU_MS_CONFIG_CHANGED };
enum gu_mse_outcome { GU_MS_PENDING=0, GU_MS_SKIPPED, GU_MS_ENABLE_FAILED,
    GU_MS_ENTRY_BLOCKED, GU_MS_ENTRY_CANDIDATE, GU_MS_RESTORE_UNVERIFIED,
    GU_MS_RUN_CANCELLED, GU_MS_STATE_CHANGED };
#define GU_MS_ORIGINAL_VALID 1u
#define GU_MS_ENABLE_ATTEMPTED 2u
#define GU_MS_ENABLE_EXACT 4u
#define GU_MS_ENABLE_VERIFIED 8u
#define GU_MS_RESTORE_ATTEMPTED 16u
#define GU_MS_RESTORE_VERIFIED 32u
#define GU_MS_COMMAND_CHANGED 64u
#define GU_MS_RUN_STARTED 128u
#define GU_MS_RUN_FINISHED 256u
/* Sticky transaction summary. Status fields are NTSTATUS bit patterns;
 * bytes fields are the exact SetBusData result, never a Boolean. */
struct gu_mse_trace {
    ULONG Flags, Gate, Outcome, OriginalCommand, RequestedCommand, EnabledCommand;
    ULONG EnableBytes, EnableStatus, RestoreBeforeCommand, RestoreRequestedCommand;
    ULONG RestoreCommand, RestoreBytes, RestoreStatus, PollCount, MmioReads;
    ULONG FirstGfwPlm, FirstGfwBoot, FirstGfwCpuctl, FirstGfwResult;
    ULONG WaitStartLo, WaitStartHi, WaitElapsedLo, WaitElapsedHi, LastPollLo, LastPollHi;
};
#define GU_MS_VALID_ID 1u
#define GU_MS_VALID_COMMAND 2u
#define GU_MS_VALID_STATUS 4u
#define GU_MS_VALID_BARS 8u
#define GU_MS_VALID_PMCSR 16u
#define GU_MS_VALID_PCIE 32u
#define GU_MS_CHIP_SAMPLED 64u
#define GU_MS_CHIP_READABLE 128u
#define GU_MS_GFW_SAMPLED 256u
#define GU_MS_GFW_READABLE 512u
#define GU_MS_GFW_READY 1024u
#define GU_MS_FEATURE_SAMPLED 2048u
#define GU_MS_FEATURE_READABLE 4096u
#define GU_MS_WPR2_DOWN 8192u
#define GU_MS_SELECTORS_UNLOCKED 16384u
#define GU_MS_PLM_OPEN 32768u
#define GU_MS_PREPARED 1u
#define GU_MS_POWERED 2u
#define GU_MS_IS_REMOVED 4u
#define GU_MS_BAD_CAP_LIST 8u
#define GU_MS_ADAPTER_PRESENT 16u
/* Pointer-free, fixed-width record; no native enum/size_t/BOOLEAN in the ABI. */
struct gu_mse_sample {
	ULONG Sequence, Cycle, Event, PowerState, TimeLo, TimeHi, EndLo, EndHi;
	ULONG Valid, Flags, BusStatus, MapStatus, Identity, Command, PciStatus;
	ULONG Bars[6], PmOffset, PmCsr, PcieOffset, PcieDeviceCaps;
	ULONG Chip, BarSkip, ReadFailureOffset, PreviousWriteStatus;
	ULONG D0Epoch, AdapterStatus, DmaProfile, AddressWidth, DmaVersion, MaxLength;
	ULONG GfwPlm, GfwBoot, GfwCpuctl, FeaturePlm, Ss0, Ss1, Wpr2Hi;
	ULONG GfwResult, EntryAssessment;
	struct gu_mse_trace Trace;
};
struct gu_mse_record {
	ULONG Magic, Version, SampleBytes, Capacity, Count, Dropped, Sequence, LoadTimeLo, LoadTimeHi;
	struct gu_mse_sample Latest, Samples[GU_MSE_CAPACITY];
};
NTSTATUS GuMseInitialize(WDFDEVICE Device);
void GuMseCleanup(WDFDEVICE Device);
void GuMseCancel(WDFDEVICE Device, BOOLEAN Removed);
NTSTATUS GuMsePrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated);
NTSTATUS GuMseD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuMseD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuMseRelease(WDFDEVICE Device, WDFCMRESLIST Translated);
void GuMseSurprise(WDFDEVICE Device);
NTSTATUS GuMseQueryStop(WDFDEVICE Device);
NTSTATUS GuMseQueryRemove(WDFDEVICE Device);
#endif
