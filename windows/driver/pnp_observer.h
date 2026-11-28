/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_OBSERVER_H
#define GU_PNP_OBSERVER_H
#include "pnp_os.h"

/* Fixed-width, pointer-free, little-endian registry format. Append events;
 * changing the layout requires a new version. Record is one REG_BINARY value. */
#define GU_OBSERVER_VERSION 2u
#define GU_OBSERVER_CAPACITY 32u
enum gu_observer_event {
	GU_OBS_PREPARE = 1, GU_OBS_D0_ENTRY, GU_OBS_D0_POST_INTERRUPTS,
	GU_OBS_SELF_MANAGED_INIT, GU_OBS_SELF_MANAGED_RESTART, GU_OBS_D0_EXIT,
	GU_OBS_SURPRISE, GU_OBS_RELEASE, GU_OBS_QUERY_STOP, GU_OBS_QUERY_REMOVE,
	GU_OBS_DELAY_100MS, GU_OBS_DELAY_1S, GU_OBS_DELAY_5S,
	GU_OBS_SELF_MANAGED_SUSPEND, GU_OBS_SELF_MANAGED_FLUSH, GU_OBS_SELF_MANAGED_CLEANUP
};
enum gu_observer_skip {
	GU_OBS_READ = 0, GU_OBS_NOT_REQUESTED, GU_OBS_REMOVED, GU_OBS_NOT_D0,
	GU_OBS_CONFIG_INVALID, GU_OBS_DECODE_OFF, GU_OBS_PM_UNKNOWN,
	GU_OBS_PM_NOT_D0, GU_OBS_NO_MAPPING, GU_OBS_BAR_CHANGED, GU_OBS_ASYNC_CONFIG_ONLY
};
#define GU_OBS_VALID_ID 0x01u
#define GU_OBS_VALID_COMMAND 0x02u
#define GU_OBS_VALID_STATUS 0x04u
#define GU_OBS_VALID_BARS 0x08u
#define GU_OBS_VALID_PMCSR 0x10u
#define GU_OBS_VALID_PCIE_CAPS 0x20u
#define GU_OBS_CHIP_SAMPLED 0x40u
#define GU_OBS_CHIP_READABLE 0x80u
#define GU_OBS_PREPARED 0x01u
#define GU_OBS_POWERED 0x02u
#define GU_OBS_IS_REMOVED 0x04u
#define GU_OBS_BAD_CAP_LIST 0x08u

struct gu_observer_sample {
	ULONG Sequence, Cycle, Event, PowerState;
	ULONG TimeLo, TimeHi, EndLo, EndHi;
	ULONG Valid, Flags, BusStatus, MapStatus;
	ULONG Identity, Command, PciStatus, Bars[6];
	ULONG PmOffset, PmCsr, PcieOffset, PcieDeviceCaps;
	ULONG Chip, BarSkip, ReadFailureOffset, PreviousWriteStatus;
	ULONG D0Epoch, AsyncDueMs, AsyncElapsedLo, AsyncElapsedHi, AsyncStatus;
};
struct gu_observer_record {
	ULONG Version, SampleBytes, Capacity, Count, Dropped, Sequence;
	ULONG LoadTimeLo, LoadTimeHi;
	struct gu_observer_sample Latest, Samples[GU_OBSERVER_CAPACITY];
};
_Static_assert(sizeof(struct gu_observer_sample) == 136, "observer sample ABI v2");
_Static_assert(sizeof(struct gu_observer_record) == 4520, "observer record ABI v2");

NTSTATUS GuObserverInitialize(WDFDEVICE Device);
void GuObserverCleanup(WDFDEVICE Device);
EVT_WDF_DEVICE_PREPARE_HARDWARE GuObserverPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE GuObserverRelease;
EVT_WDF_DEVICE_D0_ENTRY GuObserverD0Entry;
EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED GuObserverPostInterrupts;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT GuObserverSelfManagedInit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART GuObserverSelfManagedRestart;
EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND GuObserverSelfManagedSuspend;
EVT_WDF_DEVICE_SELF_MANAGED_IO_FLUSH GuObserverSelfManagedFlush;
EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP GuObserverSelfManagedCleanup;
EVT_WDF_DEVICE_D0_EXIT GuObserverD0Exit;
EVT_WDF_DEVICE_SURPRISE_REMOVAL GuObserverSurprise;
EVT_WDF_DEVICE_QUERY_STOP GuObserverQueryStop;
EVT_WDF_DEVICE_QUERY_REMOVE GuObserverQueryRemove;
#endif
