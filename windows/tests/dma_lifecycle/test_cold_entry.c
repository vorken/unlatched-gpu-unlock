/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_txn.h"
#include "../../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>
NTSTATUS DriverEntry(PDRIVER_OBJECT,PUNICODE_STRING);
extern void (*fake_after_adapter_create)(void);
extern void (*fake_before_config_read)(u32);
int fake_mse_no_set_bus;
static const WCHAR ids[]=L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static const WCHAR *target_ids=ids;
static unsigned target_bus=1;
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *cb;
static u32 bar[0x900000/4];
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory;
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static unsigned reads,enable_mode,restore_mode,delay_mode;
static int requested_budget=1;
static NTSTATUS entry_flush_status;
static NTSTATUS add_status=STATUS_SUCCESS;
static void put16(unsigned at,u16 v) { memcpy(fake_config+at,&v,2); }
static void put32(unsigned at,u32 v) { memcpy(fake_config+at,&v,4); }
static u16 command(void) { u16 v;memcpy(&v,fake_config+4,2);return v; }
static struct gu_cold_status cold(void)
{
    struct gu_cold_status s;ULONG n=sizeof(s);
    assert(FakeRegistryValue(FAKE_STATUS_PATH,L"ColdRecord",NULL,(char *)&s,&n)==0);
    assert(n==sizeof(s) && s.Magic==GU_COLD_MAGIC && s.Version==1 && s.Bytes==sizeof(s)); return s;
}
static ULONG number(const WCHAR *name)
{ ULONG n;assert(FakeRegistryValue(FAKE_STATUS_PATH,name,&n,NULL,NULL)==0);return n; }
static NTSTATUS inert_pipeline(WDFDEVICE d, void *context) { (void)d; (void)context; return 0; }
static void no_publication(void)
{
    struct gu_owner_token token;struct gu_pnp_mapping m;gu_dma_u64 address=99;
    assert(GuPnpDmaAllocate(device,4096,&token,&address)==GU_OWNER_OFFLINE && !address && !token.serial);
    assert(GuPnpDmaMap(device,4096,&token,&m)==GU_OWNER_OFFLINE && !m.cpu && !m.logical);
    assert(GuPnpDmaArm(device)==GU_OWNER_OFFLINE);
    assert(GuPnpDmaReset(device)==STATUS_INVALID_DEVICE_STATE);
    assert(!fake_live_buffers && !fake_reset_calls);
}
ULONG FakeMseBusSet(PVOID context,ULONG which,PVOID buffer,ULONG at,ULONG n)
{
    u16 v;unsigned fault=fake_config_writes ? restore_mode:enable_mode;
    assert(context==device && which==PCI_WHICHSPACE_CONFIG && at==4 && n==2);
    assert(fake_registry_mode==(fake_cold_budget ? 3 : 0) && fake_registry_flush_calls>=1 && fake_budget_writes==1);
    assert(fake_token_persisted_budget==fake_cold_budget && fake_token_persisted_mode==fake_registry_mode && fake_journal_committed);
    memcpy(&v,buffer,2);assert(((v^command())&~2u)==0);
    assert(fake_live_adapters==1 && fake_interface_refs==1 && !fake_live_buffers);
    no_publication();++fake_config_writes;fake_clock_us+=5;
    if(fault==1) return 0;
    if(fault==2) return 2;
    if(fault==3) {memcpy(fake_config+4,&v,1);return 1;}
    put16(4,v);
    if(fault==4) return 0;
    if(fault==5) put16(4,(u16)(v^0x100));
    if(fault==6) GuPnpTxnCancel(device,FALSE,FALSE);
    if(fault==7) cb->EvtDeviceSurpriseRemoval(device);
    if(fault==8) put32(0x14,0xaa000000);
    if(fault==9) GuPnpTxnCancel(device,FALSE,TRUE);
    return 2;
}
static u32 read_bar(const volatile void *va)
{
    size_t at=(size_t)((const volatile u8 *)va-(const volatile u8 *)bar);
    u16 pm;memcpy(&pm,fake_config+0x44,2);
    assert((command()&2) && !(pm&3) && !(at&3) && at<sizeof(bar));
    assert(fake_registry_mode==(fake_cold_budget ? 3 : 0) && fake_registry_flush_calls>=1 && fake_budget_writes==1);
    assert(fake_token_persisted_budget==fake_cold_budget && fake_token_persisted_mode==fake_registry_mode && fake_journal_committed);
    assert(fake_live_adapters==1 && fake_interface_refs==1);
    no_publication();reads++;fake_clock_us++;
    assert(at==0 || at==GU_GFW_PLM_OFFSET || at==GU_GFW_BOOT_OFFSET ||
           at==GU_GFW_CPUCTL_OFFSET || at==GU_FEAT_PLM_OFFSET ||
           at==GU_FEAT_SS0_OFFSET || at==GU_FEAT_SS1_OFFSET || at==0x1fa828);
    return bar[at/4];
}
static void delayed(void)
{
    if(delay_mode==1 && fake_delay_calls==2) bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;
    if(delay_mode==2) GuPnpTxnCancel(device,FALSE,FALSE);
    if(delay_mode==3) put32(0x18,0xff000000);
    if(delay_mode==4) put16(4,(u16)(command()|0x100));
    if(delay_mode==5) fake_clock_us=1006; /* constant between polls */
}
static void start(ULONG mode)
{
    assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs);
    memset(fake_config,0,sizeof(fake_config));memset(bar,0,sizeof(bar));
    put32(0,0x249c10de);put16(4,0x404);put16(6,0x10);put32(0x10,0xfb000000);
    fake_config[0x34]=0x40;fake_config[0x40]=1;fake_config[0x41]=0x50;
    fake_config[0x50]=0x10;put32(0x54,1u<<28);
    bar[0]=0xb74000a1;bar[GU_GFW_PLM_OFFSET/4]=0x8b8f;bar[GU_GFW_BOOT_OFFSET/4]=0x3ff;
    bar[GU_GFW_CPUCTL_OFFSET/4]=0x10;bar[GU_FEAT_PLM_OFFSET/4]=0xffffff8f;
    bar[GU_FEAT_SS0_OFFSET/4]=0x24075000;bar[GU_FEAT_SS1_OFFSET/4]=7;
    memset(&memory,0,sizeof(memory));memory.Type=CmResourceTypeMemory;
    memory.u.Memory.Start.QuadPart=0xfb000000;memory.u.Memory.Length=sizeof(bar);
    resources.items=&memory;resources.count=1;
    fake_bar0_physical=memory.u.Memory.Start;fake_bar0_virtual=bar;fake_reg_read=read_bar;
    fake_after_adapter_create=NULL;fake_before_config_read=NULL;fake_on_delay=delayed;
    fake_bus_available=fake_bar0_available=1;fake_fail_adapter=fake_registry_fail=0;
    fake_mse_no_set_bus=0;fake_config_short_at=-1;fake_clock_us=1000;fake_clock_jump_us=0;
    fake_config_reads=fake_bar0_maps=fake_bar0_unmaps=fake_asset_loads=fake_delay_calls=0;
    fake_reset_calls=fake_config_writes=fake_mode_reads=0;fake_reset_mode=1;
    fake_registry_flush_fail=fake_registry_flush_calls=fake_mode_writes=0;
    fake_registry_flush_status=entry_flush_status;
    fake_token_persisted_budget=fake_token_persisted_mode=-1;fake_journal_committed=0;
    fake_cold_budget=requested_budget;fake_budget_writes=0;
    reads=enable_mode=restore_mode=delay_mode=0;fake_registry_mode=(int)mode;
    assert(DriverEntry(NULL,NULL)==0);device=FakeDevice(target_bus,0,target_ids);
    assert(FakeAddDevice(device)==add_status);cb=FakePnpCallbacks(device);
}
static void prepare(void)
{ assert(cb->EvtDevicePrepareHardware(device,(WDFCMRESLIST)&resources,(WDFCMRESLIST)&resources)==0); }
static void fill(void)
{ assert(cb->EvtDeviceD0Entry(device,4)==0);assert(FakeFill(device)==0); }
static void stop(void)
{
    assert(cb->EvtDeviceD0Exit(device,3)==0);assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
    WdfObjectDelete(device);
    assert(!fake_live_adapters && !fake_live_buffers && !fake_reset_calls && !fake_interface_refs);
    assert(!fake_os_allocs && !fake_pool_live && fake_bar0_maps==fake_bar0_unmaps && !fake_asset_loads);
}
static void save(const char *name)
{ struct gu_cold_status s=cold();FILE *f=fopen(name,"wb");assert(f);assert(fwrite(&s,sizeof(s),1,f)==1);assert(fclose(f)==0); }
static void config_short_after_enable(u32 at)
{if(fake_config_writes && at==4) fake_config_short_at=4;}
static struct gu_startup_record startup(void)
{
    struct gu_startup_record s;ULONG n=sizeof(s);
    assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,L"StartupLatest",NULL,(char *)&s,&n)==0 && n==sizeof(s));
    assert(s.Magic==GU_STARTUP_MAGIC && s.Version==1 && s.Bytes==sizeof(s));return s;
}
static int has_event(ULONG code,NTSTATUS status)
{
    struct gu_startup_record s=startup();unsigned i;
    for(i=0;i<s.Count;i++)if(s.Events[i].Code==code && s.Events[i].Status==(ULONG)status)return 1;
    return s.Latest.Code==code && s.Latest.Status==(ULONG)status;
}
static void save_startup(const char *name)
{ struct gu_startup_record s=startup();FILE *f=fopen(name,"wb");assert(f && fwrite(&s,sizeof(s),1,f)==1 && fclose(f)==0); }
static void no_attempt(void)
{ assert(fake_cold_budget==requested_budget && !fake_budget_writes && !fake_mode_writes && !fake_config_writes && !reads); }
static void trace_contention(void)
{ assert(GuStartupEvent(GU_ST_SKIP,STATUS_SUCCESS,0,0,0,0)==STATUS_DEVICE_NOT_READY); }
static void fill_during_power_trace(void)
{ assert(FakeFill(device)==0);assert(!(cold().Flags&GU_COLD_ORIGINAL_VALID)); }
static void flush_dependency_tests(void)
{
    struct gu_startup_record receipt;unsigned i,old_reads,writes;
    /* Exact boot failure is diagnostic at entry; successful strict Fill
     * commit + token + journal must precede EVERY MSE/MMIO accessor. */
    entry_flush_status=STATUS_REGISTRY_IO_FAILED;
    for(i=1;i<=2;i++) {
        requested_budget=(int)i;start(3);no_attempt();receipt=startup();
        assert(receipt.ModeSelected==3 && receipt.FlushStatus==(ULONG)STATUS_REGISTRY_IO_FAILED);
        assert(has_event(GU_ST_TRACE_FLUSH,STATUS_REGISTRY_IO_FAILED));
        prepare();no_attempt();fake_registry_flush_status=STATUS_SUCCESS;fill();
        assert(cold().Result==GU_COLD_READY && GuOsColdLoad()->Consumed && fake_cold_budget==(int)i-1);
        assert(fake_registry_mode==(i==1 ? 0 : 3) && startup().Remaining==i-1);
        assert(has_event(GU_ST_TRACE_FLUSH,STATUS_REGISTRY_IO_FAILED) && has_event(GU_ST_TRACE_FLUSH,STATUS_SUCCESS));
        if(i==2)save_startup("startup-entry-flush-recovered.bin");
        old_reads=reads;writes=(unsigned)fake_config_writes;
        assert(FakeFill(device)==0 && reads==old_reads && (unsigned)fake_config_writes==writes);stop();
    }
    requested_budget=2;start(3);prepare();fill();no_attempt();
    assert(cold().Result==GU_COLD_JOURNAL_FAILED && !GuOsColdLoad()->Consumed);
    assert(has_event(GU_ST_TOKEN_END,STATUS_REGISTRY_IO_FAILED));save_startup("startup-fill-flush-failed.bin");
    /* Recovery later in this context does not retry its failed Fill. */
    fake_registry_flush_status=STATUS_SUCCESS;assert(FakeFill(device)==0);no_attempt();
    assert(cb->EvtDeviceD0Exit(device,3)==0);fill();no_attempt();
    assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);prepare();fill();no_attempt();stop();
    /* A no-AddDevice reload with the same early error spends nothing. */
    start(3);WdfObjectDelete(device);assert(DriverEntry(NULL,NULL)==0);no_attempt();
    assert(startup().ModeSelected==3 && !has_event(GU_ST_DEVICE_ADD,0));
    entry_flush_status=STATUS_SUCCESS;fake_registry_flush_status=STATUS_SUCCESS;
    for(i=0;i<3;i++) {
        start(3);prepare();fake_journal_write_fail=i==0 ? 1 : i==2 ? 2 : 0;fake_journal_flush_fail=i==1;fill();
        assert(fake_budget_writes==1 && fake_cold_budget==1 && !reads && !fake_config_writes);
        assert(GuOsColdLoad()->Consumed && startup().Consumed && startup().Remaining==1);
        receipt=startup();assert(has_event(GU_ST_CHECKPOINT,STATUS_ACCESS_DENIED));
        assert(receipt.Latest.Code==GU_ST_COLD_END && receipt.Latest.A==GU_COLD_JOURNAL_FAILED);
        assert(fake_journal_committed==(i==2));
        fake_journal_write_fail=fake_journal_flush_fail=0;assert(FakeFill(device)==0);
        assert(!reads && !fake_config_writes && fake_budget_writes==1);stop();
    }
    for(i=0;i<6;i++) {
        requested_budget=(i==1 || i==4) ? 1 : 2;start(3);prepare();
        fake_budget_write_fail=i==0;fake_mode_write_fail=i==1;fake_token_flush_fail=i==2;
        fake_budget_readback_bad=i==3;fake_mode_readback_bad=i==4;fake_trace_fail_event=i==5 ? GU_ST_TOKEN_END : 0;
        fill();assert(!reads && !fake_config_writes && fake_budget_writes==1);
        assert(fake_cold_budget==requested_budget-(i!=0));
        assert(fake_registry_mode==(i==4 ? 0 : 3));
        assert(GuOsColdLoad()->Consumed==(i==5));
        assert(GuOsColdLoad()->Remaining==(ULONG)(requested_budget-(i==5)));
        fake_budget_write_fail=fake_mode_write_fail=fake_token_flush_fail=0;
        fake_budget_readback_bad=fake_mode_readback_bad=0;fake_trace_fail_event=0;
        assert(FakeFill(device)==0 && fake_budget_writes==1 && !reads && !fake_config_writes);stop();
    }
    requested_budget=2;
    /* Actual write failures and invalid/missing intent remain entry gates. */
    for(i=0;i<4;i++) {
        fake_trace_write_fail=i==0;fake_sequence_write_fail=i==1;fake_trial_missing=i>=2 ? (int)i-1 : 0;
        start(3);no_attempt();assert(!cb->EvtDevicePrepareHardware && GuStartupGet()->ModeSelected==0);
        WdfObjectDelete(device);fake_trace_write_fail=fake_sequence_write_fail=fake_trial_missing=0;
    }
    requested_budget=1;
    start((ULONG)-1);no_attempt();assert(!cb->EvtDevicePrepareHardware && has_event(GU_ST_MODE_QUERY,STATUS_OBJECT_NAME_NOT_FOUND));WdfObjectDelete(device);
    puts("PASS: entry C000014D deferred, strict Fill recovery for both slots, persistent failure/no retry, token and journal durability before each MSE/MMIO, journal write/flush failures consume once and block hardware, missing intent/write failures remain inert.");
}
static void startup_tests(void)
{
    struct gu_startup_record before,after;WCHAR slot[24];ULONG n;unsigned i;
    requested_budget=2;
    start(3);no_attempt();before=startup();
    assert(has_event(GU_ST_DEVICE_ADD,0) && has_event(GU_ST_TARGET_RESULT,0));
    assert(!before.Consumed && before.BudgetBefore==2);WdfObjectDelete(device);
    /* Repeated image loads in the same OS boot, with no AddDevice/Fill. */
    assert(DriverEntry(NULL,NULL)==0);before=startup();no_attempt();
    assert(!has_event(GU_ST_DEVICE_ADD,0));
    assert(DriverEntry(NULL,NULL)==0);after=startup();no_attempt();
    assert(after.Sequence==before.Sequence+1 && after.BootTimeLo==before.BootTimeLo && after.BootTimeHi==before.BootTimeHi);
    assert(swprintf(slot,24,L"Startup%u",(before.Sequence-1)%8)>0);n=sizeof(before);
    assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,slot,NULL,(char *)&after,&n)==0 && after.Sequence==before.Sequence);
    save_startup("startup-no-add.bin");
    start(3);prepare();no_attempt();assert(cb->EvtDeviceD0Entry(device,4)==0);no_attempt();
    assert(has_event(GU_ST_PREPARE,0) && has_event(GU_ST_D0_ENTRY,0) && !has_event(GU_ST_FILL,0));
    save_startup("startup-no-fill.bin");stop();
    start(3);prepare();assert(FakeFill(device)==0);no_attempt();assert(cold().Result==GU_COLD_CONFIG_FAILED);stop();
    start(3);prepare();assert(cb->EvtDeviceD0Entry(device,4)==0);assert(cb->EvtDeviceQueryStop(device)==0);
    assert(FakeFill(device)==0);no_attempt();stop();
    start(3);prepare();assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);prepare();fill();no_attempt();stop();
    target_bus=2;start(3);no_attempt();assert(has_event(GU_ST_TARGET_RESULT,STATUS_NOT_SUPPORTED));
    assert(has_event(GU_ST_TARGET_BUS,0));save_startup("startup-wrong-target.bin");WdfObjectDelete(device);target_bus=1;
    for(i=0;i<3;i++) {
        fake_property_fail=i==0 ? DevicePropertyHardwareID : i==1 ? DevicePropertyBusNumber : DevicePropertyAddress;
        start(3);no_attempt();assert(has_event(GU_ST_TARGET_RESULT,STATUS_NOT_SUPPORTED));WdfObjectDelete(device);fake_property_fail=-1;
    }
    fake_fail_device_create=1;add_status=STATUS_INSUFFICIENT_RESOURCES;start(3);no_attempt();
    assert(has_event(GU_ST_DEVICE_CREATE,STATUS_INSUFFICIENT_RESOURCES));WdfObjectDelete(device);fake_fail_device_create=0;add_status=0;
    for(i=0;i<4;i++) {
        fake_context_fail_name=i==0 ? "GU_PNP_DMA" : i==3 ? "GU_TXN" : NULL;
        fake_fail_lock=i==1;fake_fail_memory=i==2;
        start(3);no_attempt();
        if(i==3) {
            assert(has_event(GU_ST_PROVIDER_CONTEXT,STATUS_INSUFFICIENT_RESOURCES));prepare();fill();no_attempt();stop();
        } else {
            assert(has_event(i==0 ? GU_ST_OWNER_CONTEXT : i==1 ? GU_ST_OWNER_LOCK : GU_ST_OWNER_MEMORY,STATUS_INSUFFICIENT_RESOURCES));
            WdfObjectDelete(device);
        }
        fake_context_fail_name=NULL;fake_fail_lock=fake_fail_memory=0;
    }
    for(i=0;i<3;i++) {
        start(3);
        if(i==0)fake_bus_available=0;if(i==1)fake_bar0_available=0;if(i==2)fake_fail_adapter=1;
        prepare();no_attempt();assert(has_event(i==2 ? GU_ST_OWNER_PREPARE : GU_ST_PROVIDER_PREPARE,i==1 ? STATUS_INSUFFICIENT_RESOURCES : STATUS_NOT_SUPPORTED));
        stop();
    }
    start(3);prepare();fake_trial_hi^=1;fill();no_attempt();
    assert(has_event(GU_ST_TOKEN_END,STATUS_INVALID_DEVICE_STATE));fake_trial_hi^=1;stop();
    start(3);prepare();fake_cold_budget=1;fill();assert(!fake_budget_writes && !reads && !fake_config_writes);
    assert(has_event(GU_ST_TOKEN_END,STATUS_INVALID_DEVICE_STATE));stop();
    start(3);prepare();fake_token_flush_fail=1;fill();
    assert(fake_budget_writes==1 && !reads && !fake_config_writes && !GuOsColdLoad()->Consumed);
    assert(has_event(GU_ST_TOKEN_FLUSH,STATUS_ACCESS_DENIED));save_startup("startup-token-failed.bin");fake_token_flush_fail=0;stop();
    start(3);prepare();fake_trace_write_fail=1;fill();no_attempt();fake_trace_write_fail=0;stop();
    start(3);prepare();fake_trace_on_write=trace_contention;fill();no_attempt();assert(startup().Dropped);stop();
    start(3);prepare();assert(cb->EvtDeviceD0Entry(device,4)==0);fake_trace_on_write=fill_during_power_trace;
    assert(cb->EvtDeviceD0Exit(device,3)==0);no_attempt();stop();
    start(3);prepare();
    while(GuStartupGet()->Count<61)(void)GuStartupEvent(GU_ST_SKIP,STATUS_SUCCESS,0,0,0,0);
    fill();no_attempt();assert(startup().Dropped);stop();
    start(3);prepare();
    for(i=0;i<GU_STARTUP_CAPACITY+3;i++) (void)GuStartupEvent(GU_ST_SKIP,STATUS_SUCCESS,i,0,0,0);
    fill();no_attempt();after=startup();assert(after.Count==64 && after.Dropped && after.Total>after.Count);
    save_startup("startup-overflow.bin");stop();
    requested_budget=1;
    puts("PASS: startup receipts and first eligible Fill; no-AddDevice/no-D0/no-Fill, target/property/context/owner/provider/prepare faults preserve budget, changed tokens and failed persistence block MSE/MMIO, retained load receipts and bounded overflow.");
}
int main(void)
{
    struct gu_cold_status s,first;unsigned i,old_reads,writes;
    start(3);
    assert(fake_registry_mode==3 && fake_cold_budget==1 && !fake_budget_writes && !fake_mode_writes);
    {
        struct gu_pnp_transaction old={inert_pipeline,NULL,NULL,GU_PNP_ENTRY_RESET_LEGACY};
        assert(GuPnpDmaSetTransaction(device,&old)==STATUS_NOT_SUPPORTED);
        old.EntryPolicy=99;assert(GuPnpDmaSetTransaction(device,&old)==STATUS_INVALID_PARAMETER);
    }
    prepare();assert(!reads && !fake_config_writes && fake_interface_refs==1);
    no_publication();fill();s=cold();first=s;
    assert(s.Result==GU_COLD_READY && s.Flags==0x17f && s.Polls==1 && s.MmioReads==8);
    assert(s.OriginalCommand==0x404 && s.EnabledCommand==0x406 && s.RestoredCommand==0x404);
    assert(s.EnableBytes==2 && s.RestoreBytes==2 && !s.JournalStatus && command()==0x404);
    assert(number(L"ConfigWrites")==2);
    assert(number(L"Stage")==GU_TXN_COLD_COMPLETE && number(L"PublicationBlocked")==1);
    assert(number(L"Entry")==GU_PNP_ENTRY_COLD_PROVIDER && number(L"EntryResetAttempted")==0);
    assert(number(L"Resets")==0 && number(L"Exposed")==0 && number(L"Version")==2);
    save("cold-ready.bin");old_reads=reads;writes=fake_config_writes;
    save_startup("startup-ready.bin");
    {
        WDFDEVICE duplicate=FakeDevice(1,0,ids);WDF_PNPPOWER_EVENT_CALLBACKS *dup;
        assert(FakeAddDevice(duplicate)==0);dup=FakePnpCallbacks(duplicate);
        assert(dup->EvtDevicePrepareHardware(duplicate,(WDFCMRESLIST)&resources,(WDFCMRESLIST)&resources)==0);
        assert(dup->EvtDeviceD0Entry(duplicate,4)==0 && FakeFill(duplicate)==0);
        assert(reads==old_reads && fake_config_writes==(int)writes);
        assert(dup->EvtDeviceReleaseHardware(duplicate,NULL)==0);WdfObjectDelete(duplicate);
    }
    assert(FakeFill(device)==0);assert(FakeFlush(device)==0);assert(cb->EvtDeviceD0Exit(device,3)==0);fill();
    assert(reads==old_reads && fake_config_writes==(int)writes && !fake_reset_calls);
    assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);prepare();fill();
    s=cold();assert(memcmp(&s,&first,sizeof(s))==0 && reads==old_reads && fake_config_writes==(int)writes);
    stop();
    start(3);prepare();assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);prepare();fill();
    assert(cold().Result==GU_COLD_SKIPPED && !reads && !fake_config_writes);stop();
    start(3);put16(4,0x406);prepare();fill();
    assert(cold().Result==GU_COLD_READY && !fake_config_writes && command()==0x406);save("cold-mse-on.bin");stop();
    start(3);fake_reset_mode=0;put32(0x54,0);bar[GU_FEAT_SS0_OFFSET/4]=0x24071000;prepare();fill();
    assert(cold().Result==GU_COLD_READY);stop(); /* no dependency on reset capability/exact SS0 */
    start(3);bar[0x1fa828/4]=0x100;prepare();fill();
    assert(cold().Result==GU_COLD_WPR2_UP && command()==0x404);save("cold-warm.bin");stop();
    start(3);bar[GU_FEAT_PLM_OFFSET/4]=~0u;prepare();fill();assert(cold().Result==GU_COLD_ALREADY_OPEN);stop();
    start(3);bar[GU_FEAT_SS0_OFFSET/4]=0x88888888;bar[GU_FEAT_SS1_OFFSET/4]=8;prepare();fill();
    assert(cold().Result==GU_COLD_ALREADY_OPEN);stop();
    start(3);bar[0]=0xb72000a1;prepare();fill();assert(cold().Result==GU_COLD_WRONG_CHIP && reads==1);stop();
    start(3);bar[0]=~0u;prepare();fill();assert(cold().Result==GU_COLD_INACCESSIBLE && reads==1);stop();
    for(i=1;i<=5;i++) {
        start(3);prepare();
        if(i==1) put16(0x44,3);
        if(i==2) fake_config[0x51]=0x40;
        if(i==3) put32(0x14,0xaa000000);
        if(i==4) fake_config_short_at=4;
        if(i==5) put32(0,0x248c10de);
        fill();assert(cold().Result==GU_COLD_CONFIG_FAILED && !reads && !fake_config_writes);stop();
    }
    for(i=1;i<=4;i++) {
        start(3);enable_mode=i;prepare();fill();
        assert(cold().Result==GU_COLD_ENABLE_FAILED && !reads && command()==0x404);
        assert(cold().Flags&GU_COLD_RESTORE_VERIFIED);stop();
    }
    for(i=1;i<=4;i++) {
        start(3);restore_mode=i;prepare();fill();assert(cold().Result==GU_COLD_RESTORE_FAILED);
        assert(!(cold().Flags&GU_COLD_RESTORE_VERIFIED));if(i==1) save("cold-restore-failed.bin");stop();
    }
    start(3);enable_mode=5;prepare();fill();assert(cold().Result==GU_COLD_COMMAND_CHANGED && command()==0x504);stop();
    start(3);enable_mode=6;prepare();fill();assert(cold().Result==GU_COLD_CANCELLED && command()==0x404);stop();
    start(3);enable_mode=7;prepare();fill();assert(cold().Result==GU_COLD_RESTORE_FAILED && reads==0);stop();
    start(3);enable_mode=8;prepare();fill();assert(cold().Result==GU_COLD_RESTORE_FAILED && reads==0);stop();
    start(3);enable_mode=9;prepare();fill();
    assert(cold().Result==GU_COLD_RESTORE_FAILED && reads==0 && fake_config_writes==1);stop();
    start(3);fake_mse_no_set_bus=1;prepare();fill();assert(cold().Result==GU_COLD_ENABLE_FAILED && !reads && !fake_config_writes);stop();
    start(3);fake_before_config_read=config_short_after_enable;prepare();fill();
    assert(cold().Result==GU_COLD_RESTORE_FAILED && !reads);fake_before_config_read=NULL;stop();
    start(3);bar[GU_GFW_CPUCTL_OFFSET/4]=0;delay_mode=1;prepare();fill();
    assert(cold().Result==GU_COLD_READY && cold().Polls==3 && command()==0x404);stop();
    start(3);bar[GU_GFW_CPUCTL_OFFSET/4]=0;delay_mode=2;prepare();fill();
    assert(cold().Result==GU_COLD_CANCELLED && command()==0x404);stop();
    for(i=0;i<3;i++) {
        start(3);bar[GU_GFW_CPUCTL_OFFSET/4]=0;
        if(i==1) fake_clock_jump_us=3000000;
        if(i==2) delay_mode=5;
        prepare();fill();assert(cold().Result==GU_COLD_GFW_TIMEOUT && cold().Polls<=2051 && command()==0x404);
        if(i==1) assert(cold().Polls==1);stop();
    }
    start(3);bar[GU_GFW_CPUCTL_OFFSET/4]=0;delay_mode=3;prepare();fill();
    assert(cold().Result==GU_COLD_RESTORE_FAILED);stop();
    start(3);bar[GU_GFW_CPUCTL_OFFSET/4]=0;delay_mode=4;prepare();fill();
    assert(cold().Result==GU_COLD_COMMAND_CHANGED && command()==0x504);stop();
    start(3);prepare();fake_registry_fail=1;fill();assert(!fake_config_writes && !reads);fake_registry_fail=0;stop();
    start(3);prepare();assert(FakeFill(device)==0);assert(cold().Result==GU_COLD_CONFIG_FAILED && !fake_config_writes && !reads);stop();
    start(3);fake_fail_adapter=1;prepare();assert(!FakeEnabler(device) && !reads && !fake_config_writes);stop();
    start(3);fake_bus_available=0;prepare();fill();assert(!reads && !fake_config_writes);
    assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);fake_bus_available=1;prepare();fill();
    assert(cold().Result==GU_COLD_SKIPPED && !reads && !fake_config_writes);stop();
    start(3);fake_bar0_available=0;prepare();fill();assert(!reads && !fake_config_writes);stop();
    start(3);prepare();fill();WdfObjectDelete(device); /* omitted Release, child-first cleanup */
    assert(!fake_interface_refs && fake_bar0_maps==fake_bar0_unmaps && !fake_os_allocs && !fake_live_adapters);
    target_ids=L"PCI\\VEN_1002&DEV_249C&SUBSYS_11141D05&REV_A1";
    start(3);prepare();assert(!FakeEnabler(device) && !fake_interface_refs && !fake_bar0_maps);WdfObjectDelete(device);
    target_ids=ids;target_bus=2;
    start(3);prepare();assert(!FakeEnabler(device) && !fake_interface_refs && !fake_bar0_maps);WdfObjectDelete(device);
    target_bus=1;
    for(i=0;i<=4;i++) if(i!=3) {
        start(i);assert(!cb->EvtDevicePrepareHardware && !fake_live_adapters && !fake_interface_refs);
        WdfObjectDelete(device);
    }
    /* A subsequent load sees persisted Mode=0, including after a trial.
     * An operator arm while the inert image is loaded cannot promote its
     * already latched mode; only a later load can consume it. */
    start(3);prepare();fill();stop();
    assert(fake_registry_mode==0 && DriverEntry(NULL,NULL)==0);
    device=FakeDevice(1,0,ids);assert(FakeAddDevice(device)==0);
    assert(!FakePnpCallbacks(device)->EvtDevicePrepareHardware);WdfObjectDelete(device);
    start(0);fake_registry_mode=3;
    assert(FakeAddDevice(device)==0 && !cb->EvtDevicePrepareHardware);WdfObjectDelete(device);
    for(i=0;i<4;i++) {
        fake_mode_open_fail=i==0;fake_mode_write_fail=i==1;fake_mode_readback_bad=i==3;
        if(i==2) {
            start(0);WdfObjectDelete(device);fake_registry_mode=3;fake_registry_flush_fail=1;
            assert(DriverEntry(NULL,NULL)==0);device=FakeDevice(1,0,ids);assert(FakeAddDevice(device)==0);
            cb=FakePnpCallbacks(device);
        } else start(3);
        if(i==1 || i==3) {
            assert(!fake_budget_writes);prepare();fill();
            assert(cold().Result==GU_COLD_JOURNAL_FAILED && !fake_config_writes && !reads);stop();
        } else if(i==2) {
            assert(cb->EvtDevicePrepareHardware);prepare();fill();
            assert(cold().Result==GU_COLD_JOURNAL_FAILED && !fake_budget_writes && !fake_config_writes && !reads);stop();
        } else {
            assert(!cb->EvtDevicePrepareHardware && !fake_config_writes && !reads && !fake_live_adapters);
            WdfObjectDelete(device);
        }
        fake_mode_open_fail=fake_mode_write_fail=fake_mode_readback_bad=fake_registry_flush_fail=0;
    }
    {
        struct gu_cold_trial t1,t2,retained;ULONG n;FILE *file;
        struct gu_startup_record receipt1,receipt2;
        requested_budget=2;fake_boot_id=1;start(3);prepare();fill();
        n=sizeof(t1);assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Trial1",NULL,(char *)&t1,&n)==0 && n==168);
        assert(t1.Index==1 && t1.Remaining==1 && t1.Cold.Result==GU_COLD_READY && fake_registry_mode==3 && fake_cold_budget==1);
        file=fopen("cold-trial1.bin","wb");assert(file && fwrite(&t1,168,1,file)==1 && fclose(file)==0);stop();
        n=sizeof(receipt1);assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,L"StartupTrial1",NULL,(char *)&receipt1,&n)==0 && receipt1.Consumed && receipt1.Index==1);
        requested_budget=1;fake_boot_id=2;start(3);bar[0x1fa828/4]=0x100;prepare();fill();
        n=sizeof(t2);assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Trial2",NULL,(char *)&t2,&n)==0 && n==168);
        assert(t2.Index==2 && !t2.Remaining && t2.Cold.Result==GU_COLD_WPR2_UP && fake_registry_mode==0 && fake_cold_budget==0);
        assert(t2.BootTimeLo!=t1.BootTimeLo || t2.BootTimeHi!=t1.BootTimeHi);
        n=sizeof(retained);assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Trial1",NULL,(char *)&retained,&n)==0 && !memcmp(&t1,&retained,168));
        file=fopen("cold-trial2.bin","wb");assert(file && fwrite(&t2,168,1,file)==1 && fclose(file)==0);stop();
        n=sizeof(receipt2);assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,L"StartupTrial1",NULL,(char *)&receipt2,&n)==0 && !memcmp(&receipt1,&receipt2,sizeof(receipt1)));
        assert(DriverEntry(NULL,NULL)==0);device=FakeDevice(1,0,ids);assert(FakeAddDevice(device)==0);
        assert(!FakePnpCallbacks(device)->EvtDevicePrepareHardware);WdfObjectDelete(device);
    }
    for(i=0;i<5;i++) {
        requested_budget=i==0 ? -1 : i==1 ? 0 : i==2 ? 3 : 1;
        fake_budget_write_fail=i==3;fake_budget_readback_bad=i==4;
        start(3);
        if(i>=3) { assert(!fake_budget_writes);prepare();fill();assert(cold().Result==GU_COLD_JOURNAL_FAILED && !fake_config_writes && !reads);stop(); }
        else { assert(!cb->EvtDevicePrepareHardware && !fake_config_writes && !reads);WdfObjectDelete(device); }
        fake_budget_write_fail=fake_budget_readback_bad=0;
    }
    requested_budget=1;fake_trial_lo=fake_trial_hi=0;
    start(3);assert(!cb->EvtDevicePrepareHardware);WdfObjectDelete(device);fake_trial_lo=77;fake_trial_hi=88;
    puts("PASS: production cold entry through DriverEntry/owner/provider; 0404->0406->0404, readiness/faults/cancellation, no replay, deferred Fill budget and separate retained boot records, fail-closed faults, no reset query/request, no firmware/mapping/publication, child-first cleanup; retired modes inert.");
    startup_tests();
    flush_dependency_tests();
    return 0;
}
