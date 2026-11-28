/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_observer.h"
#include <stdio.h>

NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
static const WCHAR target[] = L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static const WCHAR path[] = L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\GpuUnlockObserver";
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *callbacks;
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory;
static u32 chip = 0xb74000a1u;
static unsigned mmio_reads;

static void put16(unsigned offset, u16 value) { memcpy(fake_config + offset, &value, 2); }
static void put32(unsigned offset, u32 value) { memcpy(fake_config + offset, &value, 4); }
static u32 read_bar(const volatile void *address)
{
	u16 command, pmcsr;
	memcpy(&command, fake_config + 4, 2);
	memcpy(&pmcsr, fake_config + 0x44, 2);
	assert(address == &chip && (command & 2) && !(pmcsr & 3));
	++mmio_reads;
	return chip;
}
static struct gu_observer_record record(void)
{
	struct gu_observer_record r;
	ULONG bytes = sizeof(r);
	assert(FakeRegistryValue(path, L"Record", NULL, (char *)&r, &bytes) == 0);
	assert(bytes == sizeof(r) && r.Version == 2 && r.SampleBytes == 136 && r.Capacity == 32);
	assert(r.Count <= r.Capacity && r.Latest.Sequence == r.Sequence);
	return r;
}
static struct gu_observer_sample latest(void) { return record().Latest; }
static void start(const WCHAR *ids, unsigned bus)
{
	memset(fake_config, 0, sizeof(fake_config));
	put32(0, 0x249c10deu); put16(4, 0x404); put16(6, 0x10);
	put32(0x10, 0xfb000000u);
	fake_config[0x34] = 0x40;
	fake_config[0x40] = 1; fake_config[0x41] = 0x50;
	put16(0x44, 0);
	fake_config[0x50] = 0x10; put32(0x54, 1u << 28);
	memset(&memory, 0, sizeof(memory));
	memory.Type = CmResourceTypeMemory;
	memory.u.Memory.Start.QuadPart = 0xfb000000;
	memory.u.Memory.Length = 0x900000;
	resources.items = &memory; resources.count = 1;
	fake_bar0_physical = memory.u.Memory.Start;
	fake_bar0_virtual = &chip;
	fake_reg_read = read_bar;
	fake_reset_mode = 1;
	fake_clock_us = 1000;
	fake_config_reads = fake_bar0_maps = fake_bar0_unmaps = 0;
	fake_asset_loads = fake_delay_calls = 0;
	fake_reset_calls = fake_config_writes = fake_mode_reads = 0;
	fake_config_short_at = -1;
	fake_timer_starts = fake_timer_callbacks = 0;
	mmio_reads = 0;
	assert(DriverEntry(NULL, NULL) == 0);
	device = FakeDevice(bus, 0, ids);
	assert(FakeAddDevice(device) == 0);
	callbacks = FakePnpCallbacks(device);
}
static void prepare(void)
{
	fake_clock_us += 100;
	assert(callbacks->EvtDevicePrepareHardware(device, (WDFCMRESLIST)&resources,
		(WDFCMRESLIST)&resources) == STATUS_SUCCESS);
}
static void stop(void)
{
	assert(callbacks->EvtDeviceD0Exit(device, 3) == 0);
	assert(callbacks->EvtDeviceReleaseHardware(device, NULL) == 0);
	WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_live_buffers && !fake_reset_calls);
	assert(!fake_interface_refs && !fake_os_allocs && !fake_pool_live);
	assert(!fake_live_timers);
	assert(fake_bar0_maps == fake_bar0_unmaps);
	assert(!fake_asset_loads && !fake_config_writes && !fake_delay_calls && !fake_mode_reads);
}
int main(void)
{
	struct gu_observer_record r;
	struct gu_observer_sample s;
	FILE *file;
	unsigned i, reads;
	unsigned long config_reads;
	start(target, 1); prepare();
	s = latest();
	assert(s.Event == GU_OBS_PREPARE && s.Sequence == 1 && s.Cycle == 1);
	assert(s.Command == 0x404 && s.PmCsr == 0 && s.PmOffset == 0x40);
	assert(s.PcieOffset == 0x50 && s.PcieDeviceCaps == (1u << 28));
	assert(s.Valid == 0x3f && s.BarSkip == GU_OBS_NOT_REQUESTED && !mmio_reads);
	assert(s.TimeLo == 1100 && s.EndLo == 1100);
	fake_clock_us += 100;
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	s = latest();
	assert(s.Event == GU_OBS_D0_ENTRY && s.PowerState == 4 && s.BarSkip == GU_OBS_DECODE_OFF);
	assert(!mmio_reads && s.PreviousWriteStatus == 0);
	put16(4, 0x406); fake_clock_us += 100;
	assert(callbacks->EvtDeviceD0EntryPostInterruptsEnabled(device, 4) == 0);
	assert(latest().Event == GU_OBS_D0_POST_INTERRUPTS && mmio_reads == 1);
	fake_clock_us += 100;
	assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
	s = latest();
	assert(s.Event == GU_OBS_SELF_MANAGED_INIT && s.BarSkip == GU_OBS_READ);
	assert(s.Valid == 0xff && s.Chip == chip && mmio_reads == 2);
	r = record();
	assert(r.Count == 4 && r.LoadTimeLo == 1000 && r.Samples[0].Command == 0x404);
	assert(r.Samples[1].Command == 0x404 && r.Samples[2].Command == 0x406);
	file = fopen("observer-record.bin", "wb"); assert(file);
	assert(fwrite(&r, sizeof(r), 1, file) == 1 && fclose(file) == 0);
	assert(FakeRegistryValue(L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\Device Parameters\\GpuUnlockObserver", L"Record", NULL, NULL, NULL) != 0);
	/* A completed read returning all ones is distinct from a skipped read. */
	chip = ~0u;
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert((latest().Valid & GU_OBS_CHIP_SAMPLED) && !(latest().Valid & GU_OBS_CHIP_READABLE));
	assert(latest().Chip == ~0u && latest().BarSkip == GU_OBS_READ);
	chip = 0xb74000a1u;
	mmio_reads = 2;
	/* No PM capability means unknown readiness rather than assumed D0. */
	put16(6, 0);
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().BarSkip == GU_OBS_PM_UNKNOWN && mmio_reads == 2);
	put16(6, 0x10);
	/* Power-state, mapping, decode and capability failures never cause MMIO. */
	put16(0x44, 3);
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().BarSkip == GU_OBS_PM_NOT_D0 && mmio_reads == 2);
	put16(0x44, 0);
	fake_config[0x41] = 0x40;
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert((latest().Flags & GU_OBS_BAD_CAP_LIST) && mmio_reads == 2);
	fake_config[0x41] = 0x43;
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert((latest().Flags & GU_OBS_BAD_CAP_LIST) && mmio_reads == 2);
	fake_config[0x41] = 0x50;
	fake_config_short_at = 0x44;
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().ReadFailureOffset == 0x44 && latest().BarSkip == GU_OBS_PM_UNKNOWN && mmio_reads == 2);
	fake_config_short_at = 4;
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(!(latest().Valid & GU_OBS_VALID_COMMAND) && latest().BarSkip == GU_OBS_CONFIG_INVALID);
	fake_config_short_at = -1;
	put32(0x10, 0xfc000000u);
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().BarSkip == GU_OBS_BAR_CHANGED && mmio_reads == 2);
	put32(0x10, 0xfb000000u);
	assert(callbacks->EvtDeviceD0Exit(device, 3) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().BarSkip == GU_OBS_NOT_D0 && mmio_reads == 2);
	assert(callbacks->EvtDeviceD0Entry(device, 3) == 0);
	/* Bounded history preserves startup; Latest continues updating. */
	for (i = 0; i < 40; i++) assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	r = record();
	assert(r.Count == 32 && r.Dropped == r.Sequence - 32 && r.Samples[0].Event == GU_OBS_PREPARE);
	assert(r.Latest.Event == GU_OBS_SELF_MANAGED_RESTART && r.Latest.Sequence > 32);
	/* Registry failure is reported on the next successful snapshot, fail-open. */
	fake_registry_fail = 1;
	assert(callbacks->EvtDeviceQueryStop(device) == 0);
	fake_registry_fail = 0;
	assert(callbacks->EvtDeviceQueryRemove(device) == 0);
	assert(latest().PreviousWriteStatus == (ULONG)STATUS_ACCESS_DENIED);
	/* Removal is permanent for this object: no config or MMIO afterwards. */
	config_reads = fake_config_reads; reads = mmio_reads;
	callbacks->EvtDeviceSurpriseRemoval(device);
	assert(latest().BarSkip == GU_OBS_REMOVED);
	assert(callbacks->EvtDeviceD0Entry(device, 3) == 0);
	prepare();
	assert(fake_config_reads == config_reads && mmio_reads == reads);
	stop();
	/* A fresh PnP prepare/rebalance releases resources and increments Cycle. */
	start(target, 1); prepare();
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(callbacks->EvtDeviceD0Exit(device, 3) == 0);
	assert(callbacks->EvtDeviceReleaseHardware(device, NULL) == 0);
	prepare(); assert(latest().Cycle == 2 && latest().Event == GU_OBS_PREPARE);
	stop();
	/* Unavailable interfaces/mappings never fail device start. */
	fake_bus_available = 0;
	start(target, 1); prepare();
	assert(latest().BusStatus == (ULONG)STATUS_NOT_SUPPORTED);
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(latest().Valid == 0 && !mmio_reads); stop(); fake_bus_available = 1;
	fake_bar0_available = 0;
	start(target, 1); prepare(); put16(4, 0x406);
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(latest().BarSkip == GU_OBS_NO_MAPPING && !mmio_reads); stop(); fake_bar0_available = 1;
	/* Object cleanup also releases resources if ReleaseHardware was skipped. */
	start(target, 1); prepare(); WdfObjectDelete(device);
	assert(!fake_interface_refs && !fake_os_allocs && fake_bar0_maps == fake_bar0_unmaps);
	/* Mis-scoped hardware ID or bus stays passive. No mode read can promote it. */
	start(L"PCI\\VEN_1002&DEV_1638", 1); prepare();
	assert(!fake_config_reads && !fake_bar0_maps); stop();
	start(target, 2); prepare(); assert(!fake_config_reads && !fake_bar0_maps); stop();
	/* Later config snapshots: startup can be decode-off, then healthy later.
	 * Async code must never read BAR0 even when decode/D0 look ready. */
	start(target, 1); prepare();
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
	assert(FakeArmedTimers(device) == 3 && fake_timer_starts == 3);
	assert(!FakeFireTimers(device));
	put16(4, 0x406);
	fake_clock_us += 100000;
	assert(FakeFireTimers(device) == 1);
	s = latest();
	assert(s.Event == GU_OBS_DELAY_100MS && s.AsyncDueMs == 100 && s.AsyncElapsedLo == 100000);
	assert(s.D0Epoch == 1 && s.AsyncStatus == 0 && s.BarSkip == GU_OBS_ASYNC_CONFIG_ONLY);
	assert(s.Command == 0x406 && !(s.Valid & GU_OBS_CHIP_SAMPLED) && !mmio_reads);
	fake_clock_us += 900000;
	assert(FakeFireTimers(device) == 1 && latest().Event == GU_OBS_DELAY_1S);
	fake_clock_us += 4000000;
	assert(FakeFireTimers(device) == 1 && latest().Event == GU_OBS_DELAY_5S);
	assert(!FakeArmedTimers(device) && fake_timer_starts == 3 && fake_timer_callbacks == 3);
	assert(!FakeFireTimers(device) && !mmio_reads);
	r = record();
	file = fopen("observer-delayed-record.bin", "wb"); assert(file);
	assert(fwrite(&r, sizeof(r), 1, file) == 1 && fclose(file) == 0);
	stop();
	/* Pending callbacks are allowed to execute DURING Stop(TRUE). They see
	 * closed admission and must not touch config, MMIO or rearm themselves. */
	for (i = 0; i < 6; i++) {
		start(target, 1); prepare();
		assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
		assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
		FakeQueueTimers(device);
		config_reads = fake_config_reads;
		if (i == 0) assert(callbacks->EvtDeviceSelfManagedIoSuspend(device) == 0);
		if (i == 1) assert(callbacks->EvtDeviceD0Exit(device, 3) == 0);
		if (i == 2) callbacks->EvtDeviceSurpriseRemoval(device);
		if (i == 3) assert(callbacks->EvtDeviceReleaseHardware(device, NULL) == 0);
		if (i == 4) callbacks->EvtDeviceSelfManagedIoFlush(device);
		if (i == 5) callbacks->EvtDeviceSelfManagedIoCleanup(device);
		assert(fake_config_reads == config_reads && !mmio_reads);
		assert(fake_timer_callbacks == 3 && fake_timer_starts == 3 && !FakeArmedTimers(device));
		fake_clock_us += 10000000;
		assert(!FakeFireTimers(device) && fake_config_reads == config_reads);
		stop();
	}
	/* A suspended epoch cannot deliver into the next D0 cycle. */
	start(target, 1); prepare();
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
	FakeQueueTimers(device);
	assert(callbacks->EvtDeviceSelfManagedIoSuspend(device) == 0);
	assert(callbacks->EvtDeviceD0Exit(device, 3) == 0);
	assert(callbacks->EvtDeviceD0Entry(device, 3) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoRestart(device) == 0);
	assert(latest().D0Epoch == 2 && FakeArmedTimers(device) == 3);
	fake_clock_us += 100000;
	assert(FakeFireTimers(device) == 1 && latest().D0Epoch == 2);
	assert(fake_timer_callbacks == 4 && fake_timer_starts == 6); stop();
	/* All partial timer-create failures stay fail-open, with no partial batch. */
	for (i = 0; i < 3; i++) {
		fake_fail_timer_after = (int)i;
		start(target, 1); prepare();
		assert(latest().AsyncStatus == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
		assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
		assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
		assert(!FakeArmedTimers(device) && !fake_timer_starts); stop();
	}
	fake_fail_timer_after = -1;
	/* Delay overshoot/out-of-order delivery is honest elapsed telemetry;
	 * power/short-read changes are data, never a reason to touch MMIO. */
	start(target, 1); prepare();
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
	put16(0x44, 3); fake_config_short_at = 4;
	fake_clock_us += 7000000;
	assert(FakeFireTimers(device) == 3);
	s = latest();
	assert(s.AsyncElapsedLo == 7000000 && s.PmCsr == 3 && s.ReadFailureOffset == 4);
	assert(!(s.Valid & GU_OBS_VALID_COMMAND) && !mmio_reads && fake_timer_starts == 3);
	fake_config_short_at = -1; stop();
	/* Automatic child-first timer cleanup drains callbacks while both state
	 * lock and resources are still alive; callbacks never rearm on rundown. */
	start(target, 1); prepare();
	assert(callbacks->EvtDeviceD0Entry(device, 4) == 0);
	assert(callbacks->EvtDeviceSelfManagedIoInit(device) == 0);
	FakeQueueTimers(device); WdfObjectDelete(device);
	assert(!fake_live_timers && !fake_os_allocs && !fake_interface_refs && !mmio_reads);
	assert(fake_timer_callbacks == 3 && fake_timer_starts == 3);
	puts("PASS: observer v2 startup and delayed config-only telemetry, exact registry scope, readiness guards, queued-callback drain at suspend/power/removal/flush/cleanup, resume epochs, partial timer-create failures, overshoot and child-first rundown; no reset, DMA adapter, firmware, writes or GPU polling");
	return 0;
}
