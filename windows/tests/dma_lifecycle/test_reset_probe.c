/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_reset_probe.h"
#include "../../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>
#include <stdlib.h>
NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
extern void (*fake_after_adapter_create)(void);
extern void (*fake_before_config_read)(u32);
int fake_mse_no_set_bus;
static const WCHAR target[] = L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static const WCHAR path[] = L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\GpuUnlockResetProbe";
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *cb;
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory;
static u32 bar[0x900000 / 4];
static int skip_arm;
static unsigned reads, enable_mode, restore_mode, cancel_at_read, delay_mode;
static u16 write_values[4];
static void put16(unsigned offset, u16 value) { memcpy(fake_config + offset, &value, 2); }
static void put32(unsigned offset, u32 value) { memcpy(fake_config + offset, &value, 4); }
static u16 command(void) { u16 v; memcpy(&v, fake_config+4, 2); return v; }
static struct gu_reset_probe_record record(void)
{
	struct gu_reset_probe_record r; ULONG bytes=sizeof(r);
	assert(FakeRegistryValue(path,L"Record",NULL,(char *)&r,&bytes)==0);
	assert(bytes==sizeof(r) && r.Magic==GU_RESET_PROBE_MAGIC && r.Version==1 && r.SampleBytes==sizeof(struct gu_reset_probe_sample) && r.Capacity==32);
	assert(r.Count<=32 && r.Latest.Sequence==r.Sequence); return r;
}
static struct gu_reset_probe_sample latest(void) { return record().Latest; }
static struct gu_reset_probe_sample entry(void)
{
	struct gu_reset_probe_record r=record(); unsigned i;
	for(i=0;i<r.Count;i++) if(r.Samples[i].Event==GU_RP_ENTRY) return r.Samples[i];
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
	if(mode==6) GuResetProbeCancel(device,TRUE);
	if(mode==7) put32(0x14,0xaa000000);
	return 2;
}
static u32 read_bar(const volatile void *address)
{
	size_t offset=(size_t)((const volatile u8 *)address-(const volatile u8 *)bar);
	u16 pm; memcpy(&pm,fake_config+0x44,2);
	assert((command()&2) && !(pm&3) && !(offset&3) && offset<sizeof(bar));
	assert(fake_live_adapters==1 && !fake_live_buffers && fake_reset_calls<=1);
	assert(offset==0 || offset==GU_GFW_PLM_OFFSET || offset==GU_GFW_BOOT_OFFSET ||
		offset==GU_GFW_CPUCTL_OFFSET || offset==GU_FEAT_PLM_OFFSET ||
		offset==GU_FEAT_SS0_OFFSET || offset==GU_FEAT_SS1_OFFSET || offset==0x1fa828);
	reads++; fake_clock_us++;
	if(cancel_at_read && reads==cancel_at_read) GuResetProbeCancel(device,TRUE);
	return bar[offset/4];
}
static void delay(void)
{
	if(delay_mode==1 && fake_delay_calls==2) bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;
	if(delay_mode==2) GuResetProbeCancel(device,FALSE);
	if(delay_mode==3) GuResetProbeCancel(device,TRUE);
	if(delay_mode==4) put32(0x10,0xfc000000);
	if(delay_mode==5) {
		put16(4,(u16)(command()|0x100));
		if(fake_delay_calls==2) bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;
	}
	if(delay_mode==6) fake_clock_us-=1000; /* stagnant clock: poll ceiling */
}
static void arm(unsigned value)
{
    WDFKEY key;
    DECLARE_CONST_UNICODE_STRING(name,L"GpuUnlockResetProbe");
    DECLARE_CONST_UNICODE_STRING(token,L"ResetConsumed");
    WDFKEY scope;
    assert(WdfDeviceOpenRegistryKey(device,PLUGPLAY_REGKEY_DEVICE,KEY_CREATE_SUB_KEY,NULL,&scope)==0);
    assert(WdfRegistryCreateKey(scope,&name,KEY_QUERY_VALUE|KEY_SET_VALUE,REG_OPTION_NON_VOLATILE,NULL,NULL,&key)==0);
    assert(WdfRegistryAssignULong(key,&token,value)==0);
    WdfRegistryClose(key); WdfRegistryClose(scope);
}
static void start(const WCHAR *ids,unsigned bus)
{
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs);
	memset(fake_config,0,sizeof(fake_config)); memset(bar,0,sizeof(bar));
	put32(0,0x249c10de); put16(4,0x404); put16(6,0x10); put32(0x10,0xfb000000);
	fake_config[0x34]=0x40; fake_config[0x40]=1; fake_config[0x41]=0x50;
	fake_config[0x50]=0x10; put32(0x54,1u<<28);
	bar[0]=0xb74000a1; bar[GU_GFW_PLM_OFFSET/4]=1; bar[GU_GFW_BOOT_OFFSET/4]=0xff;
	bar[GU_GFW_CPUCTL_OFFSET/4]=0x10; bar[GU_FEAT_PLM_OFFSET/4]=0xffffff8f;
	bar[GU_GFW_PLM_OFFSET/4]=0x8b8f; bar[GU_GFW_BOOT_OFFSET/4]=0x3ff;
	bar[GU_FEAT_SS0_OFFSET/4]=0x24075000; bar[GU_FEAT_SS1_OFFSET/4]=7;
	memset(&memory,0,sizeof(memory)); memory.Type=CmResourceTypeMemory;
	memory.u.Memory.Start.QuadPart=0xfb000000; memory.u.Memory.Length=sizeof(bar);
	resources.items=&memory; resources.count=1;
	fake_bar0_physical=memory.u.Memory.Start; fake_bar0_virtual=bar; fake_reg_read=read_bar;
	fake_after_adapter_create=NULL; fake_before_config_read=NULL; fake_on_delay=delay;
	fake_bus_available=fake_bar0_available=1; fake_fail_adapter=fake_registry_fail=0;
	fake_mse_no_set_bus=0; fake_config_short_at=-1; fake_clock_us=1000; fake_clock_jump_us=0;
	fake_config_reads=fake_bar0_maps=fake_bar0_unmaps=fake_asset_loads=fake_delay_calls=0;
	fake_reset_calls=fake_config_writes=fake_mode_reads=0; fake_reset_mode=1; fake_on_reset_success=NULL;
	reads=enable_mode=restore_mode=cancel_at_read=delay_mode=0;
	fake_registry_flush_calls=fake_registry_flush_fail=0;
	assert(DriverEntry(NULL,NULL)==0); device=FakeDevice(bus,0,ids);
	assert(FakeAddDevice(device)==0); cb=FakePnpCallbacks(device); if(!skip_arm) arm(0);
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
	assert(!fake_live_adapters && !fake_live_buffers && fake_reset_calls<=1 && !fake_interface_refs);
	assert(!fake_os_allocs && !fake_pool_live && fake_bar0_maps==fake_bar0_unmaps);
	assert(!fake_asset_loads && !fake_mode_reads);
}
static void save(const char *name)
{
	struct gu_reset_probe_record r=record(); FILE *f=fopen(name,"wb"); assert(f);
	assert(fwrite(&r,sizeof(r),1,f)==1 && fclose(f)==0);
}

static int reset_effect;
static void reset_change(void)
{
    assert(fake_registry_flush_calls==1);
    fake_clock_us+=100;
    switch(reset_effect) {
    case 1: put16(4,(u16)(command()&~2u)); break;
    case 2: put32(0x14,0xaa000000); break;
    case 3: put16(4,(u16)(command()&~4u)); break;
    case 4: bar[0]=0xb72000a1; break;
    case 5: bar[GU_FEAT_SS0_OFFSET/4]^=0x4000; break;
    case 6: bar[0x1fa828/4]=0x100; break;
    case 7: bar[0]=~0u; break;
    case 8: put16(0x44,3); break;
    case 9: GuResetProbeCancel(device,TRUE); break;
    case 10: bar[GU_GFW_CPUCTL_OFFSET/4]=0; break;
    }
}
static void start_effect(int effect)
{ start(target,1); reset_effect=effect; fake_on_reset_success=reset_change; }
int main(int argc,char **argv)
{
    struct gu_reset_probe_record r, retained; ULONG retained_bytes;
    struct gu_reset_probe_sample s;
    unsigned i, oldreads, writes;
    if(argc>1) {
        start_effect(0); fake_reset_mode=atoi(argv[1]); prepare();
        assert(cb->EvtDeviceD0Entry(device,4)==0);
        if(setjmp(fake_fatal_jump)==0) { FakeFill(device); assert(!"unsafe reset returned to NVIDIA"); }
        assert(fake_fatal_reason==5 && !fake_live_buffers && fake_interface_refs==2);
        assert(!(latest().Trace.Flags&GU_RP_RUN_FINISHED));
        if(fake_reset_mode==5) assert(FakeCompletePendingReset(STATUS_SUCCESS));
        /* The callback context and both interfaces remain alive at fail-stop. */
        puts("Reset completion fail-stop and retained context: PASS"); return 0;
    }
    skip_arm=1; start_effect(0); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_DISARMED && !fake_config_writes && !fake_reset_calls && !reads);
    stop(); skip_arm=0;
    start_effect(0); arm(2); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_DISARMED && !fake_reset_calls); stop();
    start_effect(0); arm(1); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_DISARMED && !fake_config_writes && !fake_reset_calls && !reads);
    save("reset-consumed.bin"); stop();
    start_effect(0); fake_registry_flush_fail=1; prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_DISARMED && !fake_reset_calls && command()==0x404);
    stop();
    normal(); r=record(); s=entry();
    assert(s.EntryAssessment==GU_RP_CANDIDATE && r.SampleBytes==sizeof(s));
    assert(latest().Trace.Outcome==GU_RP_RESET_COMPLETE && latest().Trace.StateVerify==127);
    assert(fake_reset_calls==1 && fake_config_writes==2 && reads==16 && command()==0x404);
    assert(latest().Trace.CompletionCount==1 && latest().Trace.RequestStatus==0 && latest().Trace.CompletionStatus==0);
    assert(latest().Trace.Flags&GU_RP_STATE_VERIFIED);
    save("reset-complete.bin");
    writes=fake_config_writes; oldreads=reads;
    assert(FakeFill(device)==0 && latest().Event==GU_RP_FILL_LATER);
    assert(FakeFlush(device)==0); assert(cb->EvtDeviceD0Exit(device,3)==0); fill();
    assert(latest().D0Epoch==2 && fake_config_writes==(int)writes && reads==oldreads && fake_reset_calls==1);
    assert(cb->EvtDeviceReleaseHardware(device,NULL)==0); prepare(); fill();
    assert(latest().Cycle==2 && fake_config_writes==(int)writes && reads==oldreads && fake_reset_calls==1);
    for(i=0;i<40;i++) assert(cb->EvtDeviceQueryStop(device)==0);
    assert(record().Count==32 && record().Dropped==record().Sequence-32);
    save("reset-no-replay.bin"); stop();
    retained_bytes=sizeof(retained);
    assert(FakeRegistryValue(path,L"TrialRecord",NULL,(char *)&retained,&retained_bytes)==0);
    assert(retained.Latest.Trace.Outcome==GU_RP_RESET_COMPLETE);
    skip_arm=1; start_effect(0); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_DISARMED && !fake_config_writes && !fake_reset_calls && !reads);
    r=record(); retained_bytes=sizeof(r);
    assert(FakeRegistryValue(path,L"TrialRecord",NULL,(char *)&r,&retained_bytes)==0);
    assert(memcmp(&r,&retained,sizeof(r))==0); /* later boot keeps the previous trial */
    stop(); skip_arm=0;
    start_effect(1); fake_reset_mode=2; prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_COMPLETE && fake_config_writes==3 && fake_reset_calls==1);
    assert(latest().Trace.ReenableBytes==2 && latest().Trace.ReenableCommand==0x406 && command()==0x404);
    save("reset-mse-dropped.bin"); stop();
    start_effect(0); put16(4,0x406); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_COMPLETE && !fake_config_writes && command()==0x406);
    save("reset-mse-originally-on.bin"); stop();
    start_effect(1); put16(4,0x406); prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_COMPLETE && fake_config_writes==1 && command()==0x406); stop();
    for(i=2;i<=10;i++) {
        start_effect((int)i); prepare(); fill();
        assert(latest().Trace.Outcome!=GU_RP_RESET_COMPLETE && !(latest().Trace.Flags&GU_RP_STATE_VERIFIED));
        assert(fake_reset_calls==1);
        if(i==2 || i==3 || i==8 || i==9) assert(reads==8); /* no post-reset MMIO through invalid config */
        if(i==5) save("reset-selectors-changed.bin");
        if(i==9) save("reset-cancelled.bin");
        stop();
    }
    start_effect(0); fake_reset_mode=0; prepare(); fill();
    assert(!fake_reset_calls && latest().Trace.Outcome==GU_RP_RESET_UNAVAILABLE && command()==0x404);
    save("reset-unavailable.bin"); stop();
    for(i=3;i<=4;i++) {
        start_effect(0); fake_reset_mode=(int)i; prepare(); fill();
        assert(fake_reset_calls==1 && latest().Trace.Outcome==GU_RP_RESET_FAILED && command()==0x404 && reads==8);
        if(i==3) save("reset-refused.bin"); else save("reset-completed-failure.bin"); stop();
    }
    start_effect(0); fake_reset_mode=8; prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESET_FAILED && !(latest().Trace.Flags&GU_RP_RESET_COMPLETED)); stop();
    start_effect(0); restore_mode=1; prepare(); fill();
    assert(latest().Trace.Outcome==GU_RP_RESTORE_UNVERIFIED && !(latest().Trace.Flags&GU_RP_STATE_VERIFIED));
    save("reset-restore-failed.bin"); stop();
    start_effect(1); restore_mode=1; prepare(); fill();
    assert(latest().Trace.Outcome!=GU_RP_RESET_COMPLETE && reads==8); stop();
    start_effect(0); fake_registry_fail=1; prepare(); fill();
    assert(!fake_reset_calls && !fake_config_writes && !reads); fake_registry_fail=0; stop();
    start_effect(0); bar[0x1fa828/4]=0x100; prepare(); fill();
    assert(!fake_reset_calls && command()==0x404 && latest().Trace.Outcome==GU_RP_ENTRY_BLOCKED); stop();
    start(L"PCI\\VEN_1002&DEV_249C&SUBSYS_11141D05&REV_A1",1); prepare();
    assert(!fake_live_adapters && !fake_interface_refs); WdfObjectDelete(device);
    start(target,2); prepare(); assert(!fake_live_adapters && !fake_interface_refs); WdfObjectDelete(device);
    assert(!fake_pool_live && !fake_asset_loads && !fake_mode_reads);
    puts("Reset/restoration lifecycle, fault paths and no replay: PASS"); return 0;
}
