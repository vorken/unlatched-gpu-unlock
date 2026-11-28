/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_readiness.h"
#include "../../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>
NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
extern void (*fake_after_adapter_create)(void);
static const WCHAR target[] = L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static const WCHAR path[] = L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\GpuUnlockReadiness";
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *cb;
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory;
static u32 bar[0x900000 / 4];
static unsigned reads;
static void put16(unsigned offset, u16 value) { memcpy(fake_config + offset, &value, 2); }
static void put32(unsigned offset, u32 value) { memcpy(fake_config + offset, &value, 4); }
static u32 read_bar(const volatile void *address)
{
	size_t offset = (size_t)((const volatile u8 *)address - (const volatile u8 *)bar);
	u16 command, pm;
	memcpy(&command, fake_config + 4, 2); memcpy(&pm, fake_config + 0x44, 2);
	assert((command & 2) && !(pm & 3) && !(offset & 3) && offset < sizeof(bar));
	assert(fake_live_adapters == 1 && !fake_live_buffers && !fake_reset_calls);
	assert(offset == 0 || offset == GU_GFW_PLM_OFFSET || offset == GU_GFW_BOOT_OFFSET ||
		offset == GU_GFW_CPUCTL_OFFSET || offset == GU_FEAT_PLM_OFFSET ||
		offset == GU_FEAT_SS0_OFFSET || offset == GU_FEAT_SS1_OFFSET || offset == 0x1fa828);
	++reads; ++fake_clock_us; return bar[offset / 4];
}
static struct gu_readiness_record record(void)
{
	struct gu_readiness_record r;
	ULONG bytes = sizeof(r);
	assert(FakeRegistryValue(path, L"Record", NULL, (char *)&r, &bytes) == 0);
	assert(bytes == 5844 && r.Magic == GU_READY_MAGIC && r.Version == 1 && r.SampleBytes == 176);
	assert(r.Capacity == 32 && r.Count <= 32 && r.Latest.Sequence == r.Sequence);
	return r;
}
static struct gu_readiness_sample latest(void) { return record().Latest; }
static void change_decode(void) { put16(4, 0x406); fake_clock_us += 10; }
static void start(const WCHAR *ids, unsigned bus)
{
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs);
	memset(fake_config, 0, sizeof(fake_config)); memset(bar, 0, sizeof(bar));
	put32(0, 0x249c10de); put16(4, 0x404); put16(6, 0x10); put32(0x10, 0xfb000000);
	fake_config[0x34] = 0x40; fake_config[0x40] = 1; fake_config[0x41] = 0x50;
	fake_config[0x50] = 0x10; put32(0x54, 1u << 28);
	bar[0] = 0xb74000a1; bar[GU_GFW_PLM_OFFSET/4] = 1;
	bar[GU_GFW_BOOT_OFFSET/4] = 0xff; bar[GU_GFW_CPUCTL_OFFSET/4] = 0x10;
	bar[GU_FEAT_PLM_OFFSET/4] = 0x123;
	memset(&memory, 0, sizeof(memory)); memory.Type = CmResourceTypeMemory;
	memory.u.Memory.Start.QuadPart = 0xfb000000; memory.u.Memory.Length = sizeof(bar);
	resources.items = &memory; resources.count = 1;
	fake_bar0_physical = memory.u.Memory.Start; fake_bar0_virtual = bar;
	fake_reg_read = read_bar; fake_after_adapter_create = NULL;
	fake_bus_available = fake_bar0_available = 1; fake_fail_adapter = fake_registry_fail = 0;
	fake_config_short_at = -1; fake_clock_us = 1000;
	fake_config_reads = fake_bar0_maps = fake_bar0_unmaps = fake_asset_loads = fake_delay_calls = 0;
	fake_reset_calls = fake_config_writes = fake_mode_reads = 0; reads = 0;
	assert(DriverEntry(NULL, NULL) == 0);
	device = FakeDevice(bus, 0, ids); assert(FakeAddDevice(device) == 0); cb = FakePnpCallbacks(device);
}
static void prepare(void)
{ assert(cb->EvtDevicePrepareHardware(device, (WDFCMRESLIST)&resources, (WDFCMRESLIST)&resources) == 0); }
static void fill(void)
{ assert(cb->EvtDeviceD0Entry(device, 4) == 0); assert(FakeFill(device) == 0); }
static void stop(void)
{
	assert(cb->EvtDeviceD0Exit(device, 3) == 0); assert(cb->EvtDeviceReleaseHardware(device, NULL) == 0);
	WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_live_buffers && !fake_reset_calls && !fake_interface_refs);
	assert(!fake_os_allocs && !fake_pool_live && fake_bar0_maps == fake_bar0_unmaps);
	assert(!fake_asset_loads && !fake_config_writes && !fake_delay_calls && !fake_mode_reads);
}
static void ready_start(void)
{ start(target, 1); fake_after_adapter_create = change_decode; prepare(); }
static void save(const char *name)
{
	struct gu_readiness_record r = record(); FILE *f = fopen(name, "wb"); assert(f);
	assert(fwrite(&r, sizeof(r), 1, f) == 1 && fclose(f) == 0);
}
int main(void)
{
	struct gu_readiness_record r;
	unsigned i;
	unsigned long config_reads;
	start(target, 1); prepare(); r = record();
	assert(r.Count == 2 && r.Samples[0].Event == GU_RD_PRE_ADAPTER && r.Latest.Event == GU_RD_POST_ADAPTER);
	assert(r.Samples[0].Command == 0x404 && r.Latest.Command == 0x404 && !reads && fake_live_adapters == 1);
	assert(r.Latest.AdapterStatus == 0 && r.Latest.AddressWidth == 32 && r.Latest.DmaVersion == 3);
	fill(); assert(latest().BarSkip == GU_RD_DECODE_OFF && !reads); save("readiness-decode-off.bin"); stop();
	ready_start(); r = record();
	assert(r.Samples[0].Command == 0x404 && r.Latest.Command == 0x406 && !reads);
	assert(r.Latest.TimeLo > r.Samples[0].EndLo);
	fill(); r = record(); assert(r.Count == 4 && r.Samples[2].Event == GU_RD_D0_ENTRY);
	assert(r.Latest.Event == GU_RD_FILL && r.Latest.EntryAssessment == GU_RD_CANDIDATE && reads == 8);
	assert((r.Latest.Valid & 0xfff) == 0xfff && r.Latest.EndLo - r.Latest.TimeLo == 8);
	assert(r.Latest.GfwResult == 0 && r.Latest.FeaturePlm == 0x123);
	save("readiness-candidate.bin");
	assert(FakeRegistryValue(L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\Device Parameters\\GpuUnlockReadiness", L"Record", NULL, NULL, NULL) != 0);
	assert(FakeFill(device) == 0 && latest().BarSkip == GU_RD_REPEAT_FILL && reads == 8);
	assert(FakeFlush(device) == 0 && latest().Event == GU_RD_FLUSH);
	assert(cb->EvtDeviceD0Exit(device, 3) == 0); fill(); assert(reads == 8 && latest().D0Epoch == 2);
	for (i=0; i<40; ++i) assert(cb->EvtDeviceQueryStop(device) == 0);
	r = record(); assert(r.Count == 32 && r.Dropped == r.Sequence-32 && r.Samples[0].Event == 1);
	fake_registry_fail = 1; assert(cb->EvtDeviceQueryStop(device) == 0);
	fake_registry_fail = 0; assert(cb->EvtDeviceQueryRemove(device) == 0);
	assert(latest().PreviousWriteStatus == (ULONG)STATUS_ACCESS_DENIED);
	config_reads = fake_config_reads; cb->EvtDeviceSurpriseRemoval(device);
	assert(latest().BarSkip == GU_RD_REMOVED); fill(); prepare();
	assert(fake_config_reads == config_reads && reads == 8); stop();
	/* Independent readiness failures, each at a fresh first Fill. */
	ready_start(); bar[GU_GFW_CPUCTL_OFFSET/4] = 0; fill();
	assert(latest().EntryAssessment == GU_RD_GFW_RUNNING); save("readiness-gfw-running.bin"); stop();
	ready_start(); bar[0x1fa828/4] = 0x100; fill(); assert(latest().EntryAssessment == GU_RD_WPR2_UP); stop();
	ready_start(); bar[GU_FEAT_SS0_OFFSET/4]=0x88888888; bar[GU_FEAT_SS1_OFFSET/4]=8;
	fill(); assert(latest().EntryAssessment == GU_RD_ALREADY_UNLOCKED); stop();
	ready_start(); put32(0x54, 0); fill(); assert(latest().EntryAssessment == GU_RD_FLR_UNCONFIRMED); stop();
	for (i=0; i<7; ++i) {
		ready_start(); bar[0] = (u32[]){0, ~0u, 0xbadf0012, 0x17300001, 0x172000a1, 0xb72000a1, 0xb76000a1}[i]; fill();
		assert(reads == 1 && latest().EntryAssessment == (i>=3 ? GU_RD_WRONG_CHIP : GU_RD_INACCESSIBLE)); stop();
	}
	for (i=0; i<7; ++i) {
		static const unsigned offsets[] = {GU_GFW_PLM_OFFSET,GU_GFW_BOOT_OFFSET,GU_GFW_CPUCTL_OFFSET,
			GU_FEAT_PLM_OFFSET,GU_FEAT_SS0_OFFSET,GU_FEAT_SS1_OFFSET,0x1fa828};
		ready_start(); bar[offsets[i]/4] = ~0u; fill();
		assert(reads == 8 && latest().EntryAssessment == GU_RD_INACCESSIBLE); stop();
		ready_start(); bar[offsets[i]/4] = 0xbadf0012; fill();
		assert(latest().EntryAssessment == GU_RD_INACCESSIBLE); stop();
	}
	for (i=0; i<12; ++i) {
		static const int offsets[] = {0,4,6,0x10,0x14,0x18,0x1c,0x20,0x24,0x34,0x40,0x44};
		ready_start(); fake_config_short_at = offsets[i]; fill(); assert(!reads);
		assert(latest().ReadFailureOffset == (ULONG)offsets[i]); stop();
	}
	ready_start(); put32(0, ~0u); fill(); assert(!reads && latest().BarSkip == GU_RD_CONFIG_INVALID); stop();
	ready_start(); put16(4, 0xffff); fill(); assert(!reads); stop();
	ready_start(); put16(0x44, 3); fill(); assert(!reads && latest().BarSkip == GU_RD_PM_NOT_D0); stop();
	ready_start(); put16(6, 0); fill(); assert(!reads && latest().BarSkip == GU_RD_PM_UNKNOWN); stop();
	ready_start(); fake_config[0x41]=0x40; fill(); assert(!reads && (latest().Flags & GU_RD_BAD_CAP_LIST)); stop();
	ready_start(); put32(0x10, 0xfc000000); fill(); assert(!reads && latest().BarSkip == GU_RD_BAR_CHANGED); stop();
	start(target,1); fake_fail_adapter=1; prepare(); assert(!FakeEnabler(device));
	assert(latest().AdapterStatus == (ULONG)STATUS_NOT_SUPPORTED); stop();
	start(target,1); fake_bar0_available=0; fake_after_adapter_create=change_decode; prepare(); fill();
	assert(!reads && latest().BarSkip == GU_RD_NO_MAPPING); stop();
	start(target,1); fake_bus_available=0; prepare(); fill(); assert(!reads && !latest().Valid); stop();
	ready_start(); assert(FakeFill(device) == 0 && !reads && latest().BarSkip == GU_RD_NOT_D0); stop();
	/* Release/rebalance creates a new adapter and explicit cycle, no leaks. */
	ready_start(); fill(); assert(cb->EvtDeviceD0Exit(device,3)==0);
	assert(cb->EvtDeviceReleaseHardware(device,NULL)==0 && !fake_live_adapters);
	prepare(); fill(); assert(latest().Cycle==2 && reads==16); stop();
	/* Parent cleanup without release must not touch deleted child handles. */
	ready_start(); WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_interface_refs && !fake_os_allocs && fake_bar0_maps==fake_bar0_unmaps);
	start(L"PCI\\VEN_10DE&DEV_249C&SUBSYS_00000000&REV_A1",1); prepare();
	assert(!fake_config_reads && !fake_live_adapters); stop();
	start(target,2); prepare(); assert(!fake_config_reads && !fake_live_adapters); stop();
	puts("PASS: reset-free readiness production driver; pre/post adapter histories, gated 8-register Fill snapshot, cold predicates, faults, lifecycle and zero forbidden operations");
	return 0;
}
