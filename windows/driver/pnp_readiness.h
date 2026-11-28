/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_READINESS_H
#define GU_PNP_READINESS_H
#include "pnp_os.h"
#define GU_READY_MAGIC 0x44525547u /* GURD, little endian */
#define GU_READY_VERSION 1u
#define GU_READY_CAPACITY 32u
enum gu_ready_event { GU_RD_PRE_ADAPTER=1, GU_RD_POST_ADAPTER, GU_RD_D0_ENTRY,
	GU_RD_FILL, GU_RD_FLUSH, GU_RD_D0_EXIT, GU_RD_SURPRISE, GU_RD_RELEASE,
	GU_RD_QUERY_STOP, GU_RD_QUERY_REMOVE };
enum gu_ready_skip { GU_RD_READ=0, GU_RD_NOT_REQUESTED, GU_RD_REMOVED,
	GU_RD_NOT_D0, GU_RD_CONFIG_INVALID, GU_RD_DECODE_OFF, GU_RD_PM_UNKNOWN,
	GU_RD_PM_NOT_D0, GU_RD_NO_MAPPING, GU_RD_BAR_CHANGED, GU_RD_REPEAT_FILL,
	GU_RD_NO_ADAPTER };
enum gu_ready_assessment { GU_RD_UNASSESSED=0, GU_RD_INACCESSIBLE,
	GU_RD_WRONG_CHIP, GU_RD_GFW_RUNNING, GU_RD_WPR2_UP,
	GU_RD_ALREADY_UNLOCKED, GU_RD_CANDIDATE, GU_RD_FLR_UNCONFIRMED };
#define GU_RD_VALID_ID 1u
#define GU_RD_VALID_COMMAND 2u
#define GU_RD_VALID_STATUS 4u
#define GU_RD_VALID_BARS 8u
#define GU_RD_VALID_PMCSR 16u
#define GU_RD_VALID_PCIE 32u
#define GU_RD_CHIP_SAMPLED 64u
#define GU_RD_CHIP_READABLE 128u
#define GU_RD_ENTRY_SAMPLED 256u
#define GU_RD_ENTRY_READABLE 512u
#define GU_RD_GFW_READY 1024u
#define GU_RD_WPR2_DOWN 2048u
#define GU_RD_SELECTORS_UNLOCKED 4096u
#define GU_RD_PREPARED 1u
#define GU_RD_POWERED 2u
#define GU_RD_IS_REMOVED 4u
#define GU_RD_BAD_CAP_LIST 8u
#define GU_RD_ADAPTER_PRESENT 16u
/* Pointer-free, fixed-width record; no native enum/size_t/BOOLEAN in the ABI. */
struct gu_readiness_sample {
	ULONG Sequence, Cycle, Event, PowerState, TimeLo, TimeHi, EndLo, EndHi;
	ULONG Valid, Flags, BusStatus, MapStatus, Identity, Command, PciStatus;
	ULONG Bars[6], PmOffset, PmCsr, PcieOffset, PcieDeviceCaps;
	ULONG Chip, BarSkip, ReadFailureOffset, PreviousWriteStatus;
	ULONG D0Epoch, AdapterStatus, DmaProfile, AddressWidth, DmaVersion, MaxLength;
	ULONG GfwPlm, GfwBoot, GfwCpuctl, FeaturePlm, Ss0, Ss1, Wpr2Hi;
	ULONG GfwResult, EntryAssessment;
};
struct gu_readiness_record {
	ULONG Magic, Version, SampleBytes, Capacity, Count, Dropped, Sequence, LoadTimeLo, LoadTimeHi;
	struct gu_readiness_sample Latest, Samples[GU_READY_CAPACITY];
};
NTSTATUS GuReadinessInitialize(WDFDEVICE Device);
void GuReadinessCleanup(WDFDEVICE Device);
NTSTATUS GuReadinessPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated);
NTSTATUS GuReadinessD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuReadinessD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE State);
NTSTATUS GuReadinessRelease(WDFDEVICE Device, WDFCMRESLIST Translated);
void GuReadinessSurprise(WDFDEVICE Device);
NTSTATUS GuReadinessQueryStop(WDFDEVICE Device);
NTSTATUS GuReadinessQueryRemove(WDFDEVICE Device);
#endif
