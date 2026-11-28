/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_mse.h"
#include "../../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>
NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
extern void (*fake_after_adapter_create)(void);
extern void (*fake_before_config_read)(u32);
int fake_mse_no_set_bus;
static const WCHAR target[] = L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static const WCHAR path[] = L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\GpuUnlockMseProbe";
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *cb;
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory;
static u32 bar[0x900000 / 4];
static unsigned reads, enable_mode, restore_mode, cancel_at_read, delay_mode;
static u16 write_values[4];
static void put16(unsigned offset, u16 value) { memcpy(fake_config + offset, &value, 2); }
static void put32(unsigned offset, u32 value) { memcpy(fake_config + offset, &value, 4); }
static u16 command(void) { u16 v; memcpy(&v, fake_config+4, 2); return v; }
static struct gu_mse_record record(void)
{
	struct gu_mse_record r; ULONG bytes=sizeof(r);
	assert(FakeRegistryValue(path,L"Record",NULL,(char *)&r,&bytes)==0);
	assert(bytes==9144 && r.Magic==GU_MSE_MAGIC && r.Version==2 && r.SampleBytes==276 && r.Capacity==32);
	assert(r.Count<=32 && r.Latest.Sequence==r.Sequence); return r;
}
static struct gu_mse_sample latest(void) { return record().Latest; }
static struct gu_mse_sample entry(void)
{
	struct gu_mse_record r=record(); unsigned i;
	for(i=0;i<r.Count;i++) if(r.Samples[i].Event==GU_MS_ENTRY) return r.Samples[i];
	assert(!"missing entry snapshot"); return r.Latest;
}
ULONG FakeMseBusSet(PVOID context,ULONG which,PVOID buffer,ULONG offset,ULONG length)
{
	u16 value,old; unsigned mode;
	assert(context==device && which==PCI_WHICHSPACE_CONFIG && offset==4 && length==2);
	memcpy(&value,buffer,2); old=command();
	/* The production driver may change ONLY Command.MSE, including cleanup. */
	assert(((value^old)&~2u)==0 && fake_interface_refs && fake_live_adapters==1 && !fake_live_buffers);
	assert(fake_config_writes<4); write_values[fake_config_writes]=value;
	mode=fake_config_writes++ ? restore_mode : enable_mode;
	fake_clock_us+=5;
	if(mode==1) return 0;              /* refused, no side effect */
	if(mode==2) return 2;              /* accepted but ignored */
	if(mode==3) { memcpy(fake_config+4,&value,1); return 1; }
	put16(4,value);
	if(mode==4) return 0;              /* applied despite short result */
	if(mode==5) put16(4,(u16)(value^0x100));
	if(mode==6) GuMseCancel(device,TRUE);
	if(mode==7) put32(0x14,0xaa000000);
	return 2;
}
static u32 read_bar(const volatile void *address)
{
	size_t offset=(size_t)((const volatile u8 *)address-(const volatile u8 *)bar);
	u16 pm; memcpy(&pm,fake_config+0x44,2);
	assert((command()&2) && !(pm&3) && !(offset&3) && offset<sizeof(bar));
	assert(fake_live_adapters==1 && !fake_live_buffers && !fake_reset_calls);
	assert(offset==0 || offset==GU_GFW_PLM_OFFSET || offset==GU_GFW_BOOT_OFFSET ||
		offset==GU_GFW_CPUCTL_OFFSET || offset==GU_FEAT_PLM_OFFSET ||
		offset==GU_FEAT_SS0_OFFSET || offset==GU_FEAT_SS1_OFFSET || offset==0x1fa828);
	reads++; fake_clock_us++;
	if(cancel_at_read && reads==cancel_at_read) GuMseCancel(device,TRUE);
	return bar[offset/4];
}
static void delay(void)
{
	if(delay_mode==1 && fake_delay_calls==2) bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;
	if(delay_mode==2) GuMseCancel(device,FALSE);
	if(delay_mode==3) GuMseCancel(device,TRUE);
	if(delay_mode==4) put32(0x10,0xfc000000);
	if(delay_mode==5) {
		put16(4,(u16)(command()|0x100));
		if(fake_delay_calls==2) bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;
	}
	if(delay_mode==6) fake_clock_us-=1000; /* stagnant clock: poll ceiling */
}
static void start(const WCHAR *ids,unsigned bus)
{
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs);
	memset(fake_config,0,sizeof(fake_config)); memset(bar,0,sizeof(bar));
	put32(0,0x249c10de); put16(4,0x404); put16(6,0x10); put32(0x10,0xfb000000);
	fake_config[0x34]=0x40; fake_config[0x40]=1; fake_config[0x41]=0x50;
	fake_config[0x50]=0x10; put32(0x54,1u<<28);
	bar[0]=0xb74000a1; bar[GU_GFW_PLM_OFFSET/4]=1; bar[GU_GFW_BOOT_OFFSET/4]=0xff;
	bar[GU_GFW_CPUCTL_OFFSET/4]=0x10; bar[GU_FEAT_PLM_OFFSET/4]=0x123;
	memset(&memory,0,sizeof(memory)); memory.Type=CmResourceTypeMemory;
	memory.u.Memory.Start.QuadPart=0xfb000000; memory.u.Memory.Length=sizeof(bar);
	resources.items=&memory; resources.count=1;
	fake_bar0_physical=memory.u.Memory.Start; fake_bar0_virtual=bar; fake_reg_read=read_bar;
	fake_after_adapter_create=NULL; fake_before_config_read=NULL; fake_on_delay=delay;
	fake_bus_available=fake_bar0_available=1; fake_fail_adapter=fake_registry_fail=0;
	fake_mse_no_set_bus=0; fake_config_short_at=-1; fake_clock_us=1000; fake_clock_jump_us=0;
	fake_config_reads=fake_bar0_maps=fake_bar0_unmaps=fake_asset_loads=fake_delay_calls=0;
	fake_reset_calls=fake_config_writes=fake_mode_reads=0;
	reads=enable_mode=restore_mode=cancel_at_read=delay_mode=0;
	assert(DriverEntry(NULL,NULL)==0); device=FakeDevice(bus,0,ids);
	assert(FakeAddDevice(device)==0); cb=FakePnpCallbacks(device);
}
static void prepare(void)
{ assert(cb->EvtDevicePrepareHardware(device,(WDFCMRESLIST)&resources,(WDFCMRESLIST)&resources)==0); }
static void fill(void)
{ assert(cb->EvtDeviceD0Entry(device,4)==0); assert(FakeFill(device)==0); }
static void normal(void) { start(target,1); prepare(); fill(); }
static void stop(void)
{
	assert(cb->EvtDeviceD0Exit(device,3)==0); assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
	WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_live_buffers && !fake_reset_calls && !fake_interface_refs);
	assert(!fake_os_allocs && !fake_pool_live && fake_bar0_maps==fake_bar0_unmaps);
	assert(!fake_asset_loads && !fake_mode_reads);
}
static void save(const char *name)
{
	struct gu_mse_record r=record(); FILE *f=fopen(name,"wb"); assert(f);
	assert(fwrite(&r,sizeof(r),1,f)==1 && fclose(f)==0);
}
static void config_short_after_enable(u32 offset)
{ if(fake_config_writes && offset==4) fake_config_short_at=4; }
int main(void)
{
	struct gu_mse_record r; struct gu_mse_sample s; unsigned i,writes,oldreads; unsigned long config_reads;
	start(target,1); prepare();
	assert(!reads && !fake_config_writes && record().Count==2);
	fill(); r=record(); s=entry();
	assert(r.Count==8 && r.Samples[3].Event==GU_MS_FILL_BEFORE && r.Samples[3].Command==0x404);
	assert(r.Samples[4].Command==0x406 && r.Samples[6].Command==0x404 && r.Latest.Event==GU_MS_FINISH);
	assert(s.EntryAssessment==GU_MS_CANDIDATE && (s.Valid&0x3fff)==0x3fff);
	assert(latest().Trace.Outcome==GU_MS_ENTRY_CANDIDATE && reads==8 && fake_config_writes==2);
	assert(command()==0x404 && write_values[0]==0x406 && write_values[1]==0x404);
	assert(latest().Trace.Flags==0x1bf && latest().Trace.PollCount==1 && latest().Trace.MmioReads==8);
	assert(latest().Trace.EnableBytes==2 && latest().Trace.RestoreBytes==2 && latest().Trace.RestoreCommand==0x404);
	save("mse-candidate.bin");
	/* Exact scope; no duplicated Device Parameters component. */
	assert(FakeRegistryValue(L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\Device Parameters\\GpuUnlockMseProbe",L"Record",NULL,NULL,NULL)!=0);
	writes=fake_config_writes; oldreads=reads;
	assert(FakeFill(device)==0 && latest().Event==GU_MS_FILL_LATER);
	assert(FakeFlush(device)==0); assert(cb->EvtDeviceD0Exit(device,3)==0); fill();
	assert(latest().D0Epoch==2 && fake_config_writes==(int)writes && reads==oldreads);
	assert(cb->EvtDeviceD0Exit(device,3)==0); assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
	prepare(); fill(); assert(latest().Cycle==2 && fake_config_writes==(int)writes && reads==oldreads);
	for(i=0;i<40;i++) assert(cb->EvtDeviceQueryStop(device)==0);
	r=record(); assert(r.Count==32 && r.Dropped==r.Sequence-32 && r.Samples[5].Event==GU_MS_ENTRY);
	save("mse-lifecycle.bin");
	config_reads=fake_config_reads; cb->EvtDeviceSurpriseRemoval(device); fill(); prepare();
	assert(fake_config_reads==config_reads && reads==oldreads && fake_config_writes==(int)writes); stop();
	/* If MSE was already enabled, never write/restore an unowned bit. */
	start(target,1); put16(4,0x406); prepare(); fill();
	assert(!fake_config_writes && reads==8 && command()==0x406);
	assert(latest().Trace.Outcome==GU_MS_ENTRY_CANDIDATE && !(latest().Trace.Flags&GU_MS_ENABLE_ATTEMPTED));
	save("mse-already-on.bin"); stop();
	for(i=1;i<=4;i++) {
		start(target,1); enable_mode=i; prepare(); fill();
		assert(!reads && latest().Trace.Outcome==GU_MS_ENABLE_FAILED && command()==0x404);
		assert(latest().Trace.Flags&GU_MS_RESTORE_VERIFIED);
		assert(fake_config_writes==(i>=3 ? 2:1));
		if(i==3) save("mse-partial-enable.bin"); stop();
	}
	for(i=1;i<=4;i++) {
		start(target,1); restore_mode=i; prepare(); fill();
		assert(reads==8 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED && fake_config_writes==2);
		assert(!(latest().Trace.Flags&GU_MS_RESTORE_VERIFIED));
		if(i==1) save("mse-restore-failed.bin"); stop();
	}
	start(target,1); enable_mode=5; prepare(); fill();
	assert(!reads && command()==0x504 && latest().Trace.Outcome==GU_MS_STATE_CHANGED);
	assert(latest().Trace.Flags&GU_MS_RESTORE_VERIFIED); stop();
	start(target,1); restore_mode=5; prepare(); fill();
	assert(command()==0x504 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED); stop();
	start(target,1); fake_mse_no_set_bus=1; prepare(); fill();
	assert(!reads && !fake_config_writes && latest().Trace.EnableStatus==(ULONG)STATUS_NOT_SUPPORTED); stop();
	start(target,1); fake_before_config_read=config_short_after_enable; prepare(); fill();
	assert(!reads && fake_config_writes==1 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED);
	fake_before_config_read=NULL; stop();
	/* GFW completion, strict timeout/overshoot and stalled-clock bounds. */
	start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; delay_mode=1; prepare(); fill();
	assert(latest().Trace.Outcome==GU_MS_ENTRY_CANDIDATE && latest().Trace.PollCount==3);
	assert(latest().Trace.FirstGfwResult==(ULONG)-EAGAIN && reads==14 && command()==0x404);
	save("mse-gfw-wait.bin"); stop();
	start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; prepare(); fill();
	assert(entry().EntryAssessment==GU_MS_GFW_TIMEOUT && latest().Trace.Outcome==GU_MS_ENTRY_BLOCKED);
	assert(latest().Trace.PollCount<=2051 && fake_delay_calls<=2050 && command()==0x404);
	save("mse-gfw-timeout.bin"); stop();
	start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; fake_clock_jump_us=3000000; prepare(); fill();
	assert(reads==4 && latest().Trace.PollCount==1 && entry().EntryAssessment==GU_MS_GFW_TIMEOUT); stop();
	start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; delay_mode=6; prepare(); fill();
	assert(latest().Trace.PollCount==2051 && fake_delay_calls==2051); stop();
	for(i=2;i<=4;i++) {
		start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; delay_mode=i; prepare(); fill();
		assert(reads==4 && fake_config_writes==1 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED);
		if(i==3) { config_reads=fake_config_reads; cb->EvtDeviceSurpriseRemoval(device); assert(fake_config_reads==config_reads); }
		stop();
	}
	start(target,1); bar[GU_GFW_CPUCTL_OFFSET/4]=0; delay_mode=5;
	/* Also finish GFW after two delays, retaining the unrelated live bit. */
	prepare(); fill(); assert(command()==0x504 && latest().Trace.Outcome==GU_MS_STATE_CHANGED);
	assert(entry().EntryAssessment==GU_MS_CANDIDATE && latest().Trace.PollCount==3); stop();
	for(i=1;i<=8;i++) {
		start(target,1); cancel_at_read=i; prepare(); fill();
		assert(reads==i && fake_config_writes==1 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED); stop();
	}
	start(target,1); enable_mode=6; prepare(); fill();
	assert(!reads && fake_config_writes==1 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED); stop();
	start(target,1); enable_mode=7; prepare(); fill();
	assert(!reads && fake_config_writes==1 && latest().Trace.Outcome==GU_MS_RESTORE_UNVERIFIED); stop();
	for(i=0;i<7;i++) {
		start(target,1); bar[0]=(u32[]){0,~0u,0xbadf0012,0x17300001,0x172000a1,0xb72000a1,0xb76000a1}[i]; prepare(); fill();
		assert(reads==1 && command()==0x404 && latest().Trace.Outcome==GU_MS_ENTRY_BLOCKED); stop();
	}
	for(i=0;i<7;i++) {
		static const unsigned offsets[]={GU_GFW_PLM_OFFSET,GU_GFW_BOOT_OFFSET,GU_GFW_CPUCTL_OFFSET,
			GU_FEAT_PLM_OFFSET,GU_FEAT_SS0_OFFSET,GU_FEAT_SS1_OFFSET,0x1fa828};
		start(target,1); bar[offsets[i]/4]=~0u; prepare(); fill();
		assert(latest().Trace.Outcome==GU_MS_ENTRY_BLOCKED && command()==0x404);
		assert(entry().EntryAssessment==(i==3 ? GU_MS_ALREADY_UNLOCKED : GU_MS_INACCESSIBLE)); stop();
	}
	start(target,1); bar[0x1fa828/4]=0x100; prepare(); fill(); assert(entry().EntryAssessment==GU_MS_WPR2_UP); stop();
	start(target,1); bar[GU_FEAT_SS0_OFFSET/4]=0x88888888; bar[GU_FEAT_SS1_OFFSET/4]=8;
	prepare(); fill(); assert(entry().EntryAssessment==GU_MS_ALREADY_UNLOCKED); stop();
	start(target,1); put32(0x54,0); prepare(); fill(); assert(entry().EntryAssessment==GU_MS_FLR_UNCONFIRMED); stop();
	for(i=0;i<12;i++) {
		static const int offsets[]={0,4,6,0x10,0x14,0x18,0x1c,0x20,0x24,0x34,0x40,0x44};
		start(target,1); prepare(); fake_config_short_at=offsets[i]; fill();
		assert(!reads && !fake_config_writes); stop();
	}
	start(target,1); put16(0x44,3); prepare(); fill(); assert(!reads && !fake_config_writes); stop();
	start(target,1); fake_config[0x41]=0x40; prepare(); fill(); assert(!reads && !fake_config_writes); stop();
	start(target,1); put32(0,~0u); prepare(); fill(); assert(!reads && !fake_config_writes); stop();
	start(target,1); fake_bar0_available=0; prepare(); fill(); assert(!reads && !fake_config_writes); stop();
	start(target,1); fake_bus_available=0; prepare(); fill(); assert(!reads && !fake_config_writes); stop();
	start(target,1); fake_fail_adapter=1; prepare(); assert(!FakeEnabler(device) && !fake_config_writes); stop();
	start(target,1); prepare(); fake_registry_fail=1; fill();
	assert(!reads && !fake_config_writes); fake_registry_fail=0; assert(cb->EvtDeviceQueryStop(device)==0);
	assert(latest().Trace.Gate==GU_MS_JOURNAL_FAILED); stop();
	start(target,1); prepare(); assert(FakeFill(device)==0 && !reads && !fake_config_writes); stop();
	start(target,1); fake_fail_adapter=1; prepare(); assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
	fake_fail_adapter=0; prepare(); fill(); assert(!reads && !fake_config_writes && latest().Trace.Gate==GU_MS_NOT_FIRST_PREPARE); stop();
	normal(); WdfObjectDelete(device); assert(!fake_live_adapters && !fake_interface_refs && !fake_os_allocs);
	start(L"PCI\\VEN_10DE&DEV_249C&SUBSYS_00000000&REV_A1",1); prepare(); assert(!fake_config_reads && !fake_live_adapters); stop();
	start(target,2); prepare(); assert(!fake_config_reads && !fake_live_adapters); stop();
	puts("PASS: production MSE probe; exact word-only writes, verified enable/restore including partial errors, bounded GFW, cancellation, cold predicates, once-only lifecycle, zero reset/firmware/DMA-buffer/MMIO-write operations");
	return 0;
}
