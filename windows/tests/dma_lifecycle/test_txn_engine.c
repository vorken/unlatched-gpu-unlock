/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The unmodified unlock engine on the simulated GA104, driven through the
 * production filter driver, PnP DMA owner, in-kernel HAL and transaction
 * provider.
 *
 * Every DMA buffer belongs to the owner. The device model resolves the
 * addresses the engine publishes through the owner's live mappings, so a
 * transfer to anything else is counted as a miss: the property a real device
 * with DMA remapping enforces. This is a model; it shows the integration's
 * lifetime rules, not what the laptop's hardware does.
 */
#include "fake_os.h"
#include "../../driver/pnp_txn.h"
#include "../../hal.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>

NTSTATUS DriverEntry(PDRIVER_OBJECT,PUNICODE_STRING);

static const WCHAR target[]=L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static WDFDEVICE device;
static u8 *regs;			/* the model's BAR0 */
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } raw_list,translated_list;
static CM_PARTIAL_RESOURCE_DESCRIPTOR raw_items[3],translated_items[3];

static unsigned resets_ok,dma_hits,dma_misses,writes;
static int bar0_dead,fake_shutdown_mode;
static u32 model_chip_override;
static void (*after_reset)(void);
static void (*before_write)(uintptr_t offset);

/* The device is reset by the OS, not by the engine's registers. Only the
 * engine's own reset applies the model's FLR; the entry reset finds it cold. */
static void on_reset_success(void)
{
	++resets_ok;
	if(resets_ok>1) gu_sim_flr(NULL);
	if(after_reset) after_reset();
}
static u32 reg_read(const volatile void *va)
{
	u16 command;
	memcpy(&command, fake_config + 4, sizeof(command));
	return bar0_dead || !(command & 2) ? ~0u : gu_sim_readl((const void *)va);
}
static void reg_write(u32 value,volatile void *va)
{
	if(before_write) before_write((uintptr_t)va-(uintptr_t)regs);
	++writes;
	gu_sim_writel(value,(void *)va);
}
static const u8 *owner_dma(u64 logical,size_t *size)
{
	const void *cpu=FakeBufferAt(device,logical,size);
	if(cpu) ++dma_hits; else ++dma_misses;
	return cpu;
}
static void put16(ULONG at,u16 v) { memcpy(fake_config+at,&v,2); }
static void put32(ULONG at,u32 v) { memcpy(fake_config+at,&v,4); }
static void memory(CM_PARTIAL_RESOURCE_DESCRIPTOR *d,uint64_t start,uint64_t length)
{
	d->Type=CmResourceTypeMemory; d->u.Memory.Start.QuadPart=(int64_t)start; d->u.Memory.Length=length;
}
/* A started NVIDIA function as pci.sys leaves it: memory decode and bus
 * mastering on, a PM capability in D0 and PCIe with function-level reset. */
static void model(void)
{
	memset(fake_config,0,sizeof(fake_config));
	put32(0x00,0x249c10deu);
	put16(0x04,0x0007);
	put32(0x10,0xfb000000u); put32(0x14,0xf000000cu); put32(0x18,0xf200000cu);
	put32(0x1c,0xf400000cu); put32(0x20,0xf600000cu); put32(0x24,0xf800000cu);
	fake_config[0x34]=0x40;
	fake_config[0x40]=0x01; fake_config[0x41]=0x50;	/* PM, then PCIe */
	put16(0x44,0x0008); put16(0x48,0x0000);
	fake_config[0x50]=0x10; fake_config[0x51]=0x00;
	put32(0x54,1u<<28); put16(0x5a,0x0000);
	/* The aperture and the BAR0 port come first: BAR0 must be found by its
	 * bus address, not by position or size. */
	memset(raw_items,0,sizeof(raw_items)); memset(translated_items,0,sizeof(translated_items));
	memory(&raw_items[0],0xf0000000ull,0x10000000ull);
	raw_items[1].Type=CmResourceTypePort; raw_items[1].u.Port.Start.QuadPart=0xe000; raw_items[1].u.Port.Length=0x80;
	memory(&raw_items[2],0xfb000000ull,0x900000ull);
	memcpy(translated_items,raw_items,sizeof(raw_items));
	raw_list.items=raw_items; raw_list.count=3;
	translated_list.items=translated_items; translated_list.count=3;
	fake_bar0_physical.QuadPart=0xfb000000; fake_bar0_virtual=regs;
}
static ULONG status_value(const char *name)
{
	WCHAR wide[32]; ULONG number=0; size_t i;
	for(i=0; name[i] && i<31; i++) wide[i]=(WCHAR)name[i];
	wide[i]=0;
	assert(FakeRegistryValue(FAKE_STATUS_PATH,wide,&number,NULL,NULL)==0);
	return number;
}
static void status_log(char *out,ULONG capacity,ULONG *length)
{
	*length=capacity;
	assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Log",NULL,out,length)==0);
	out[capacity-1]=0;
}
/* DriverEntry through PrepareHardware, with the OS and the model reset. */
static WDFDEVICE bring_up(ULONG mode)
{
	WDF_PNPPOWER_EVENT_CALLBACKS *p;
	fake_registry_mode=(int)mode;
	fake_mode_reads=0;
	assert(DriverEntry(NULL,NULL)==0);
	gu_sim_init();
	regs=gu_sim_iomap(NULL,0,0);
	if(model_chip_override) memcpy(regs,&model_chip_override,sizeof(model_chip_override));
	gu_sim_set_dma_lookup(owner_dma);
	fake_on_reset_success=on_reset_success;
	fake_reg_read=reg_read; fake_reg_write=reg_write;
	model();
	resets_ok=0; dma_hits=0; dma_misses=0; writes=0; bar0_dead=0; after_reset=NULL; before_write=NULL;
	fake_reset_calls=0; fake_reset_mode=1; fake_next_logical=0x12000000;
	fake_logical_stride=0x1000000; fake_peak_buffers=0;
	fake_clock_us=0; fake_clock_jump_us=0; fake_delay_total=0; fake_delay_calls=0;
	fake_dbglog[0]=0; fake_dbg_capture=0; fake_config_writes=0;
	fake_bar0_maps=0; fake_bar0_unmaps=0; fake_asset_loads=0;
	assert(fake_os_allocs==0 && !fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
	device=FakeDevice(1,0,target);
	assert(FakeAddDevice(device)==0);
	p=FakePnpCallbacks(device);
	if(p->EvtDevicePrepareHardware)
		assert(p->EvtDevicePrepareHardware(device,(WDFCMRESLIST)&raw_list,(WDFCMRESLIST)&translated_list)==STATUS_SUCCESS);
	return device;
}
static void take_down(void)
{
	WDF_PNPPOWER_EVENT_CALLBACKS *p=FakePnpCallbacks(device);
	if(p->EvtDeviceD0Exit) assert(p->EvtDeviceD0Exit(device,3)==0);
	if(p->EvtDeviceReleaseHardware) assert(p->EvtDeviceReleaseHardware(device,(WDFCMRESLIST)&translated_list)==0);
	WdfObjectDelete(device);
	/* Nothing of ours outlives the device: no mapping, adapter, interface,
	 * BAR0 mapping, firmware buffer or OS allocation. */
	assert(!fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
	if(fake_os_allocs || fake_bar0_maps!=fake_bar0_unmaps)
		fprintf(stderr,"teardown of '%s': os allocations left %lu, BAR0 mapped %lu unmapped %lu\n",
			fake_case?fake_case:"?",(unsigned long)fake_os_allocs,
			(unsigned long)fake_bar0_maps,(unsigned long)fake_bar0_unmaps);
	assert(fake_os_allocs==0 && fake_bar0_maps==fake_bar0_unmaps);
	assert(fake_pool_live==0);
	gu_sim_set_dma_lookup(NULL);
	gu_sim_shutdown();
}
/* A halted machine keeps everything; the counters are reset for the next case. */
static void halted(void)
{
	assert(fake_fatal_armed_buffers==fake_live_buffers && fake_live_buffers>0 && fake_live_adapters==1);
	FakeCrashDiscard(device);
	assert(!fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
	gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
	fake_os_allocs=0; fake_pool_live=0;
}
/* The engine's own account of the last start, for a failed expectation. */
static void dump(void)
{
	char log[GU_TXN_LOG_BYTES]; ULONG length;
	fputs(fake_dbglog,stderr);
	status_log(log,sizeof(log),&length);
	fputs("--- record:\n",stderr);
	fputs(log,stderr);
	fflush(stderr);
}
static void damage_bars(void) { put32(0x10,0); }		/* the reset lost BAR0 */
static void kill_bar0(void) { bar0_dead=1; }		/* BAR0 never came back */
static void fail_next_reset(void) { fake_reset_mode=fake_shutdown_mode; }
static void fwsec_fails(void) { gu_sim_writel(0x00010000u,regs+(0x1400+0x0e*4)); }
/* GFW boot never reports completion. (The Falcon CPUCTL register doubles as
 * the model's start trigger, so it must not be written to.) */
static void gfw_never_finishes(void) { gu_sim_writel(0,regs+GU_GFW_BOOT_OFFSET); }
/* The engine's first register write precedes its first launch: nothing is
 * published yet. */
static void surprise_at_first_write(uintptr_t offset)
{
	(void)offset;
	before_write=NULL;
	FakePnpCallbacks(device)->EvtDeviceSurpriseRemoval(device);
}
/* The GSP Falcon start register is written after the engine's write barrier,
 * so the owner is armed: removal now is not a reset proof. */
static void surprise_at_launch(uintptr_t offset)
{
	if(offset==0x00110100u || offset==0x00110130u) {
		before_write=NULL;
		FakePnpCallbacks(device)->EvtDeviceSurpriseRemoval(device);
	}
}

int main(void)
{
	char log[GU_TXN_LOG_BYTES]; ULONG length; WDF_PNPPOWER_EVENT_CALLBACKS *p;
	int mode;
	assert(NT_SUCCESS(STATUS_TIMEOUT) && STATUS_TIMEOUT!=STATUS_SUCCESS);

#ifdef GU_LARGE_FIRMWARE
	/* The pinned .fwimage geometry, with synthetic bytes and the production
	 * owner capacity rather than the small suite's allocation limit. */
	fake_case="production firmware geometry";
	device=bring_up(2);
	fake_logical_stride=0;
	assert(FakeFill(device)==STATUS_SUCCESS);
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked() && dma_misses==0 && dma_hits>0);
	assert(fake_peak_buffers>=20611 && fake_peak_buffers<33000);
	assert(status_value("Stage")==GU_TXN_ENGINE_COMPLETE && status_value("Unlocked")==1);
	assert(fake_config_writes==0 && fake_reset_calls==2 && !fake_live_buffers);
	take_down();
	puts("PASS: production-capacity owner and HAL, real engine, 84,226,048-byte synthetic firmware, over 20,606 live mappings, no DMA miss or leak");
	return 0;
#endif

	/* Size modifiers are rewritten, not dropped or guessed. */
	{
		char out[160];
		assert(GuOsNormalizeFormat(out,sizeof(out),"%zu bytes %#llx/%#x %llu %lld %d %% %s %ld %u")==48);
		assert(!strcmp(out,"%Iu bytes %#I64x/%#x %I64u %I64d %d %% %s %ld %u"));
		assert(GuOsNormalizeFormat(out,sizeof(out),"")==0);
		assert(GuOsNormalizeFormat(out,20,"0123456789 0123456789 0123456789")==0);
	}

	/* Mode 2, cold card: the real engine unlocks the model through the owner. */
	fake_case="cold card";
	device=bring_up(2);
	p=FakePnpCallbacks(device);
	assert(fake_mode_reads==1);
	/* Hardware/software keys differ. Creating a child needs creation access
	 * on its parent, independent of the child's value-write access. */
	{
		WDFKEY parent, child;
		DECLARE_CONST_UNICODE_STRING(name,L"DeniedCreation");
		assert(WdfDeviceOpenRegistryKey(device,PLUGPLAY_REGKEY_DEVICE,KEY_SET_VALUE,NULL,&parent)==0);
		assert(WdfRegistryCreateKey(parent,&name,KEY_SET_VALUE,REG_OPTION_NON_VOLATILE,NULL,NULL,&child)==STATUS_ACCESS_DENIED);
		WdfRegistryClose(parent);
		assert(FakeRegistryValue(FAKE_SOFTWARE_PATH L"\\GpuUnlockStatus",L"Stage",NULL,NULL,NULL)!=0);
		/* Neither the Enum parent nor a duplicated Device Parameters scope
		 * may contain the record. The expected API-relative path is pinned. */
		{
			WCHAR hardware[200];
			assert(swprintf(hardware,160,L"Enum\\%ls\\GpuUnlockStatus",target)>0);
			assert(FakeRegistryValue(hardware,L"Stage",NULL,NULL,NULL)!=0);
			assert(swprintf(hardware,200,L"Enum\\%ls\\Device Parameters\\Device Parameters\\GpuUnlockStatus",target)>0);
			assert(FakeRegistryValue(hardware,L"Stage",NULL,NULL,NULL)!=0);
		}
	}
	assert(fake_reset_calls==0 && fake_bar0_maps==1 && fake_asset_loads==5);
	assert(status_value("Stage")==GU_TXN_PREPARED && status_value("Mode")==2);
	fake_dbg_capture=1;
	assert(FakeFill(device)==STATUS_SUCCESS);
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked());
	assert(fake_reset_calls==2 && !fake_live_buffers);	/* entry, then the engine's */
	assert(fake_config_writes==0);				/* the OS owns configuration */
	assert(dma_misses==0 && dma_hits>0 && writes>0);
	assert(status_value("Stage")==GU_TXN_ENGINE_COMPLETE);
	assert(status_value("EngineResult")==0 && status_value("Unlocked")==1);
	assert(status_value("Verify")==GU_TXN_VERIFY_ALL);
	assert(status_value("EntryReset")==0 && status_value("Entry")==GU_PNP_ENTRY_OK);
	assert(status_value("Resets")==2 && status_value("ResetFailures")==0);
	assert(status_value("Exposed")==1 && status_value("Cancelled")==0 && status_value("Aborted")==0);
	assert(status_value("ConfigWrites")>0);			/* requested; none performed */
	assert(status_value("ChipId")==0xb74000a1 && status_value("Command")==0x7);
	assert(fake_delay_total<5000000);			/* no real waiting on a live card */
	/* The record keeps the engine's own messages, correctly formatted, with
	 * the addresses it published: owner-logical, never CPU or physical. */
	status_log(log,sizeof(log),&length);
	assert(strstr(log,"pre-FLR selectors: ss0=0x88888888 expected=0x88888888 ss1=0x8"));
	assert(strstr(log,"Falcon DMA: base=0x840000") && strstr(log,"src=0x1"));
	assert(strstr(log,"restore PCI command: actual=0x3 original=0x3 mask=0x6"));
	if(!strstr(fake_dbglog,"start finished: stage=5 engine=0 entry=0 verify=0xf resets=2 failed=0 exposed=1 cancelled=0 aborted=0 unlocked=1")) dump();
	assert(strstr(fake_dbglog,"start finished: stage=5 engine=0 entry=0 verify=0xf resets=2 failed=0 exposed=1 cancelled=0 aborted=0 unlocked=1"));
	/* A D0 resume neither repeats firmware nor resets the card again. */
	assert(p->EvtDeviceD0Exit(device,3)==0);
	assert(FakeFill(device)==0 && fake_reset_calls==2 && gu_sim_unlocked());
	take_down();

	/* Firmware was launched and then failed: the owner's shutdown reset runs
	 * before the last free, and the start is still handed to NVIDIA. */
	fake_case="launched, failed";
	device=bring_up(2);
	fwsec_fails();
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==2 && !fake_live_buffers && !gu_sim_unlocked());
	assert(status_value("Stage")==GU_TXN_ENGINE_FAILED && status_value("Exposed")==1);
	assert(status_value("EngineResult")==(ULONG)-EIO && status_value("Resets")==2);
	assert(status_value("Unlocked")==0);
	/* The engine keeps its work record and page array on this path ("until
	 * power off" on Linux). The completed reset is the proof here, so the HAL
	 * releases them and take_down finds nothing left behind. */
	status_log(log,sizeof(log),&length);
	assert(strstr(log,"released 2 engine allocations a failed transaction retained"));
	take_down();

	/* An unsafe shutdown retains every published buffer. */
	for(fake_shutdown_mode=3;fake_shutdown_mode<=8;++fake_shutdown_mode) {
		if(fake_shutdown_mode==2) continue;		/* pending and completing is a success */
		fake_case="launched, failed, reset fails";
		device=bring_up(2);
		fwsec_fails();
		after_reset=fail_next_reset;
		if(setjmp(fake_fatal_jump)==0) {
			NTSTATUS returned=FakeFill(device);
			fprintf(stderr,"shutdown reset mode %d: start returned %#x after %d resets\n",
				fake_shutdown_mode,(unsigned)returned,fake_reset_calls);
			dump();
			assert(!"unsafe shutdown returned");
		}
		/* Reason 3: the request itself was refused (3, 8). Reason 4: it never
		 * produced exactly one successful completion (4, 5, 6, 7). */
		assert(fake_fatal_reason==((fake_shutdown_mode==3 || fake_shutdown_mode==8) ? 3 : 4));
		assert(dma_misses==0);
		halted();
	}
	/* Surprise removal once firmware is launched: not a reset proof. */
	fake_case="surprise removal armed";
	device=bring_up(2);
	before_write=surprise_at_launch;
	if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(device); assert(!"armed surprise removal returned"); }
	assert(fake_fatal_reason==8 && dma_misses==0);
	halted();

	/* Surprise removal before anything is launched: cancellation, no reset. */
	fake_case="surprise removal unarmed";
	device=bring_up(2);
	before_write=surprise_at_first_write;
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==1 && !fake_live_buffers && !gu_sim_unlocked());
	assert(status_value("Stage")==GU_TXN_ENGINE_ABORTED && status_value("Cancelled")==1);
	assert(status_value("Exposed")==0 && status_value("Resets")==1);
	take_down();

	/* A starved thread: every sleep overshoots the budget. The provider stops
	 * the engine instead of trusting it to notice. */
	fake_case="budget";
	device=bring_up(2);
	gfw_never_finishes();
	fake_clock_jump_us=70000000;
	assert(FakeFill(device)==STATUS_SUCCESS);
	if(status_value("Aborted")!=1) {
		fprintf(stderr,"budget case: stage=%lu aborted=%lu exposed=%lu delays=%lu total=%llu result=%ld\n",
			(unsigned long)status_value("Stage"),(unsigned long)status_value("Aborted"),
			(unsigned long)status_value("Exposed"),(unsigned long)fake_delay_calls,
			(unsigned long long)fake_delay_total,(long)(int32_t)status_value("EngineResult"));
		dump();
	}
	assert(status_value("Stage")==GU_TXN_ENGINE_ABORTED && status_value("Aborted")==1);
	assert(fake_reset_calls==1 && !fake_live_buffers && !gu_sim_unlocked());
	take_down();
	/* Control: without the overshoot the engine's own GFW budget holds. */
	fake_case="engine budget";
	device=bring_up(2);
	gfw_never_finishes();
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_delay_total>=2050000 && fake_delay_total<3000000);
	assert(status_value("Stage")==GU_TXN_ENGINE_FAILED && status_value("Aborted")==0);
	assert(status_value("EngineResult")==(ULONG)-ETIMEDOUT && status_value("Exposed")==0);
	take_down();

	/* A wrong family is rejected even if Prepare sampled that same word. */
	fake_case="GA102 masquerading as target";
	model_chip_override=0xb72000a1u;
	device=bring_up(2); model_chip_override=0;
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(status_value("Stage")==GU_TXN_VERIFY_FAILED && status_value("Verify")==0x7);
	assert(!fake_live_buffers && !gu_sim_unlocked() && !writes);
	take_down();

	/* Mode 1: reset and verify only; no firmware is read or started. */
	fake_case="probe";
	device=bring_up(1);
	assert(fake_asset_loads==0);
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==1 && !fake_live_buffers && !gu_sim_unlocked() && dma_hits==0);
	assert(status_value("Stage")==GU_TXN_PROBE_COMPLETE && status_value("Resets")==1);
	assert(status_value("Verify")==GU_TXN_VERIFY_ALL);
	/* A registry change cannot promote this loaded probe to unlock on a PnP
	 * reprepare. Only DriverEntry selects a different mode. */
	p=FakePnpCallbacks(device);
	for(mode=0;mode<3;mode++) {
		assert(p->EvtDeviceD0Exit(device,3)==0);
		assert(p->EvtDeviceReleaseHardware(device,(WDFCMRESLIST)&translated_list)==0);
		fake_registry_mode=mode==0 ? 2 : mode==1 ? 0 : -1;
		assert(p->EvtDevicePrepareHardware(device,(WDFCMRESLIST)&raw_list,(WDFCMRESLIST)&translated_list)==0);
		assert(status_value("Mode")==1 && fake_asset_loads==0 && fake_mode_reads==1);
		assert(FakeFill(device)==STATUS_SUCCESS && status_value("Stage")==GU_TXN_PROBE_COMPLETE);
	}
	take_down();
	/* Accepted asynchronous entry resets hand off only after completion. */
	fake_case="pending entry reset completed";
	device=bring_up(1); fake_reset_mode=2;
	assert(FakeFill(device)==STATUS_SUCCESS && status_value("Stage")==GU_TXN_PROBE_COMPLETE);
	take_down();

	/* The reset lost a BAR, or BAR0 never came back: nothing is loaded. */
	fake_case="reset lost a BAR";
	device=bring_up(2);
	after_reset=damage_bars;
	assert(FakeFill(device)==STATUS_SUCCESS);
	/* Each cause clears its own bit: a lost BAR register leaves BAR0 itself
	 * readable, a dead BAR0 leaves configuration intact. */
	assert(status_value("Stage")==GU_TXN_VERIFY_FAILED && status_value("Verify")==0xb);
	assert(!fake_live_buffers && !gu_sim_unlocked() && writes==0);
	take_down();
	fake_case="BAR0 never returned";
	device=bring_up(2);
	after_reset=kill_bar0;
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(status_value("Stage")==GU_TXN_VERIFY_FAILED && status_value("Verify")==0x7);
	assert(fake_delay_total>=1000000 && fake_delay_total<1100000);	/* one bounded second */
	assert(!fake_live_buffers && !gu_sim_unlocked() && writes==0);
	take_down();

	/* Refusals and completed failures can skip. An accepted reset without
	 * exactly one completion must not escape into NVIDIA start or unload. */
	for(mode=3;mode<=8;++mode) {
		fake_case="entry reset fails";
		device=bring_up(2);
		fake_reset_mode=mode;
		if(mode==5 || mode==6 || mode==7) {
			if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(device); assert(!"outstanding entry reset escaped"); }
			assert(fake_fatal_reason==4 && fake_live_buffers==0 && fake_live_adapters==1);
			assert(fake_pool_live==1 && fake_reset_calls==1 && writes==0);
			/* No release or handoff occurred. The wait block remains alive
			 * when a late callback arrives on the halted-machine model. */
			if(mode==5) assert(FakeCompletePendingReset(STATUS_SUCCESS));
			FakeCrashDiscard(device);
			gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
			fake_os_allocs=0; fake_pool_live=0;
			continue;
		}
		assert(FakeFill(device)==STATUS_SUCCESS);
		assert(!fake_live_buffers && !gu_sim_unlocked() && writes==0);
		assert(status_value("Stage")==GU_TXN_SKIPPED && status_value("Entry")==GU_PNP_ENTRY_SKIPPED);
		assert(status_value("EntryReset")== (ULONG)STATUS_DEVICE_HUNG);
		assert(status_value("ResetFailures")==1 && status_value("Resets")==0);
		p=FakePnpCallbacks(device);
		assert(p->EvtDeviceD0Exit(device,3)==0);
		assert(FakeFill(device)==0 && fake_reset_calls==1); /* never retried */
		take_down();
	}

	/* The provider cannot prepare: no transaction is bound, the device still
	 * starts, and the record says why. */
	fake_case="firmware missing";
	fake_assets_available=0;
	device=bring_up(2);
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==0 && !fake_live_buffers);
	assert(status_value("Stage")==GU_TXN_PREPARE_FAILED);
	assert(status_value("PrepareStatus")==(ULONG)STATUS_OBJECT_NAME_NOT_FOUND);
	fake_assets_available=1;
	take_down();
	fake_case="no bus interface";
	fake_bus_available=0;
	device=bring_up(2);
	assert(fake_bar0_maps==0);
	fake_bus_available=1;
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==0 && !fake_live_buffers);
	assert(status_value("Stage")==GU_TXN_PREPARE_FAILED && status_value("PrepareStatus")==(ULONG)STATUS_NOT_SUPPORTED);
	take_down();
	fake_case="BAR0 unmappable";
	fake_bar0_available=0;
	device=bring_up(2);
	fake_bar0_available=1;
	assert(FakeFill(device)==STATUS_SUCCESS);
	assert(fake_reset_calls==0 && !fake_live_buffers);
	assert(status_value("Stage")==GU_TXN_PREPARE_FAILED && status_value("PrepareStatus")==(ULONG)STATUS_INSUFFICIENT_RESOURCES);
	take_down();

	/* Mode 0 and anything unrecognised: strictly pass-through. */
	{
		ULONG inert[]={0,4,99,0xffffffffu};
		size_t i;
		for(i=0;i<sizeof(inert)/sizeof(inert[0]);++i) {
			device=bring_up(inert[i]);
			p=FakePnpCallbacks(device);
			assert(!p->EvtDevicePrepareHardware && !p->EvtDeviceReleaseHardware && !p->EvtDeviceD0Exit);
			assert(!p->EvtDeviceSurpriseRemoval && !p->EvtDeviceQueryStop && !p->EvtDeviceQueryRemove);
			assert(!FakeEnabler(device) && fake_reset_calls==0 && fake_bar0_maps==0 && fake_asset_loads==0);
			WdfObjectDelete(device);
			gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
		}
	}
	assert(fake_config_writes==0);
	puts("PASS: real engine on the simulated GA104 through the production filter, owner, HAL and provider: unlock, every published address an owner mapping, no configuration write, failed firmware reset before free, reset failure fail-stop, surprise removal armed and unarmed, budget, probe, verify gating, entry-reset failure, prepare failures, inert modes");
	return 0;
}
