/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Mode 4, the single unlock attempt, on the simulated GA104: the production
 * filter driver, PnP DMA owner, in-kernel HAL, cold entry, configuration
 * observation and provider, with the unmodified engine on the owner's
 * mappings. The device and OS model is in unlock_model.h.
 *
 * Two invariants run through every case:
 *   - only the cold Command span and same-attempt guarded MSI replay may
 *     write configuration; topology/resources and exact readback gate replay;
 *   - the engine runs only after the attempt's token was made durable, and a
 *     later load that finds the token unspent but the marker present refuses
 *     to repeat the attempt.
 */
#include "unlock_model.h"
#include "../../driver/pnp_hal.h"
#include "../../driver/pnp_handoff.h"
#include "../../driver/pnp_pci_state.h"

/* How often a text occurs in a log. */
static int occurrences(const char *text,const char *part) {
	int n=0; const char *p=text;
	while((p=strstr(p,part))) { n++; p++; }
	return n;
}

static void transient_changes(void) { put32(0x200,0x1234u); }
static void transient_clears(ULONG at,ULONG length,ULONG value)
{
	(void)length;
	if (at==4 && !(value&2)) put32(0x200,0);
}
static void transient_moves(ULONG at,ULONG length,ULONG value)
{
	transient_clears(at,length,value);
	if (at==4 && !(value&2)) put32(0x204,0x5678u);
}
static void master_lost(void) { put16(4,(u16)(COMMAND()&~4u)); }
static void capability_payload_changes(void) { put32(0x11c,0x1234u); put32(0x1c8,0x87654321u); }
static void unknown_payload_changes(void) { put32(0x1c8,0x87654321u); }
static void prefix_payload_changes(void) { capability_payload_changes(); put32(0x138,0x1234u); }
/* Observed: MSI at 068, next pointer 078, and the four 0.10.6 deltas.
 * ASSUMPTION: list head, PM placement and the PCIe header/type/end below.
 * These are model geometry, not a capture of the real capability chain. */
static void laptop_msi(u16 control)
{
	memset(fake_config+0x40,0,0xc0);
	fake_config[0x34]=0x60;
	put32(0x60,0x00036801u); put16(0x64,0);
	put32(0x68,((u32)control<<16)|0x7805u);
	put32(0x6c,0xfee00004u); put32(0x70,0); put16(0x74,0x69);
	put32(0x78,0x00020010u); put32(0x7c,1u<<28);
	put32(0x80,0x00092937u);
	memcpy(expected,fake_config,sizeof(expected));
}
static void laptop_msi_lost(void)
{
	put16(0x6a,(u16)(get16(0x6a)&~1u)); put32(0x6c,0);
	put32(0x80,0x00002937u); put32(0x89c,8);
}
static void msi_layout_changed(void) { laptop_msi_lost(); fake_config[0x68]=0x11; }
static void msi_payload_write_lost(ULONG at,ULONG length,ULONG value)
{ (void)length; (void)value; if(at==0x6c) put32(at,0); }
static void msi_enable_write_lost(ULONG at,ULONG length,ULONG value)
{ (void)length; (void)value; if(at==0x6a) put16(at,(u16)(get16(at)&~1u)); }
static int msi_keep_enabled;
static void msi_variant_lost(void)
{
	u16 control=get16(0x6a); ULONG data=(control&0x80) ? 12u : 8u, mask=(control&0x80) ? 16u : 12u;
	put16(0x6a,(u16)(control & ~(msi_keep_enabled ? 0x70u : 0x71u)));
	put32(0x6c,0); if(control&0x80) put32(0x70,0);
	put16(0x68+data,0);
	if(control&0x100) { put32(0x68+mask,0); put32(0x68+mask+4,0xa5a5a5a5u); }
}
static void msi_bar_changed(void) { laptop_msi_lost(); put32(0x10,0xf9000000u); }
static void msi_readonly_changed(void) { laptop_msi_lost(); put16(0x6a,(u16)(get16(0x6a)^0x80u)); }
static struct gu_handoff_record handoff_record(void)
{
	struct gu_handoff_record r; ULONG length=sizeof(r);
	assert(FakeRegistryValue(FAKE_STATUS_PATH,L"PciHandoffRecord",NULL,(char *)&r,&length)==0);
	assert(length==sizeof(r) && r.Magic==GU_HANDOFF_MAGIC && r.Version==1 && r.Bytes==sizeof(r));
	return r;
}
static void save_handoff(const char *name)
{
	struct gu_handoff_record r=handoff_record(); FILE *f=fopen(name,"wb");
	assert(f && fwrite(&r,1,sizeof(r),f)==sizeof(r)); fclose(f);
}
static unsigned release_hook_fired;
static void release_during_deferred_handoff_copy(void)
{
	if(!fake_workitem_running) return;
	fake_before_handoff_write=NULL; release_hook_fired++;
	assert(cb->EvtDeviceD0Exit(device,3)==0 && cb->EvtDeviceReleaseHardware(device,NULL)==0);
}
static void finish_released_device(void)
{
	WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs && !fake_pool_live);
	gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
}
static struct gu_teardown_record teardown_record(void)
{
	struct gu_teardown_record r; ULONG length=sizeof(r);
	assert(FakeRegistryValue(FAKE_STATUS_PATH,L"PciTeardownRecord",NULL,(char *)&r,&length)==0);
	assert(length==sizeof(r) && r.Magic==GU_TEARDOWN_MAGIC && r.Version==1 && r.Bytes==sizeof(r));
	return r;
}
static void save_teardown(const char *name)
{
	struct gu_teardown_record r=teardown_record(); FILE *f=fopen(name,"wb");
	assert(f && fwrite(&r,1,sizeof(r),f)==sizeof(r)); fclose(f);
}
static uint64_t rejected_dma_address;
static NTSTATUS rejected_dma_answer(WDFDMAENABLER e,size_t length,WDF_COMMON_BUFFER_CONFIG *config,uint64_t *address)
{
	(void)e; (void)length; (void)config; *address=rejected_dma_address; return STATUS_SUCCESS;
}

int main(void)
{
	struct gu_unlock_status u; ULONG i,n,count; int age;
	assert(NT_SUCCESS(STATUS_TIMEOUT) && STATUS_TIMEOUT!=STATUS_SUCCESS);

#ifdef GU_LARGE_FIRMWARE
	/* The pinned .fwimage geometry with synthetic bytes and the production
	 * owner capacity: the attempt as the laptop will size it. */
	for(reset_effect=0;reset_effect<=1;reset_effect++) {
		case_name=reset_effect ? "production geometry, reset changes the capabilities" : "production geometry";
		start(4,60); prepare(); fill();
		if(!gu_sim_unlocked()) dump();
		assert(gu_sim_unlocked() && dma_misses==0 && dma_hits>0 && fake_reset_calls==1 && !fake_live_buffers);
		assert(fake_peak_buffers>=20611 && fake_peak_buffers<33000);
		consumed(); unlocked_status(); ready_span();
		only_span_writes(2);
		assert(COMMAND()==0x404);
		u=record(); unlocked_record(&u);
		assert(strstr(u.Log,"common buffer trace: first allocation replay"));
		assert(strstr(u.Log,"scope=bounded_tail") && strstr(u.Log,"requests=206"));
		assert(u.Resets==1 && u.FinalDifferences==reset_effect*(ULONG)capability_count() && u.Listed==reset_effect*(ULONG)capability_count());
		assert(u.CapabilityDifferences==reset_effect*(ULONG)capability_count() && !u.HeaderDifferences && !u.VendorDifferences);
		rewrite_queued();
		stop();
	}
	puts("PASS: production-capacity owner and HAL, real engine, 84,226,048-byte synthetic firmware over 20,606 live mappings, the single unlock attempt unlocked the model once with a durable token, wrote no configuration register but the span's Command word, and recorded what the reset changed");
	return 0;
#endif
	
    {
        struct gu_retry_record spent,first;ULONG size;unsigned first_boot=fake_boot_id;
        retry_seed_valid=0;
        start_ex(0,86400,POLICY_RETRY);
        assert(!cb->EvtDevicePrepareHardware && !fake_bar0_maps && !fake_mode_writes && !fake_registry_flush_calls);
        WdfObjectDelete(device);gu_sim_set_dma_lookup(NULL);gu_sim_shutdown();
        start_ex(4,86400,POLICY_RETRY|AUTO_DISABLED);
        assert(!cb->EvtDevicePrepareHardware && !fake_bar0_maps && !fake_mode_writes);
        WdfObjectDelete(device);gu_sim_set_dma_lookup(NULL);gu_sim_shutdown();
        for(n=1;n<=5;n++) {
            case_name="five unconfirmed full boots use distinct durable attempts";
            start_ex(n==1 ? 4 : 0,86400,POLICY_RETRY|AUTO_MISSING_SHUTDOWN);
            assert(cb->EvtDevicePrepareHardware && GuOsAttempt()->Latched);
            assert(!fake_registry_flush_calls && !fake_marker_reads && !fake_marker_writes && !fake_shutdown_reads);
            laptop_msi(0x81);after_reset=laptop_msi_lost;
            fake_registry_flush_status=STATUS_SUCCESS;prepare();fake_boot_estimate_offset=1234;fill();u=record();
            assert(gu_sim_unlocked() && u.Durable && !u.UndurableAccepted && u.Policy==GU_UNLOCK_BOOT_RETRY);
            assert(((u64)u.AttemptHi<<32|u.AttemptLo)==GuRetryId(&retry_seed,n));
            size=sizeof(spent);assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,L"BootRetryJournal",NULL,(char *)&spent,&size)==0);
            assert(size==sizeof(spent) && GuRetryValid(&spent) && spent.Used==n && fake_registry_mode==0);
            assert(GuRetryBoot(&spent)==(((u64)GuStartupGet()->BootTimeHi<<32)|GuStartupGet()->BootTimeLo));
            assert(!memcmp(fake_retry_committed,&spent,sizeof(spent)));
            if(n==1)first=spent;
            if(n==5){save_record("unlock-retry.bin");save_startup("startup-retry.bin");save_handoff("handoff-retry.bin");}
            stop();retry_seed=spent;fake_boot_id++;
        }
        puts("PASS: five distinct full-boot attempts consume a flushed journal before the real engine, including unclean predecessor boots");
        case_name="sixth retry load is inert";
        start_ex(0,86400,POLICY_RETRY);
        assert(!cb->EvtDevicePrepareHardware && !GuOsAttempt()->Latched && !fake_mode_writes && !fake_bar0_maps);
        WdfObjectDelete(device);gu_sim_set_dma_lookup(NULL);gu_sim_shutdown();
        puts("PASS: sixth unconfirmed full boot is inert with exhausted five-attempt journal");
        retry_seed=first;fake_boot_id=first_boot;
        case_name="same-boot driver reload cannot spend another retry";
        start_ex(0,86400,POLICY_RETRY);
        assert(!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_bar0_maps);
        WdfObjectDelete(device);gu_sim_set_dma_lookup(NULL);gu_sim_shutdown();
        puts("PASS: retry journal prevents same-boot reload replay");
        fake_boot_id+=10;retry_seed_valid=0;
        case_name="retry journal must be durable, marker cannot substitute";
        start_ex(4,86400,POLICY_RETRY);prepare();fill();u=record();
        assert(!GuOsAttempt()->Durable && !GuOsAttempt()->UndurableAccepted && !writes && !fake_config_writes && !fake_reset_calls);
        assert(!fake_marker_reads && !fake_marker_writes);stop();
        puts("PASS: failed retry-journal flush refuses before MSE MMIO and engine with no marker bypass");
        fake_boot_id++;retry_seed_valid=0;
        case_name="retry journal write failure refuses all GPU writes";
        start_ex(4,86400,POLICY_RETRY);fake_retry_write_fail=1;
        prepare();fill();assert(!writes && !fake_config_writes && !fake_reset_calls && !GuOsAttempt()->Durable);
        fake_retry_write_fail=0;stop();
        retry_seed_valid=0;
        start_ex(4,86400,POLICY_RETRY);fake_retry_read_bad=1;
        prepare();fill();assert(!writes && !fake_config_writes && !fake_reset_calls && !GuOsAttempt()->Durable);
        fake_retry_read_bad=0;stop();
        puts("PASS: retry journal write failure cannot expose the GPU");
        retry_seed.Checksum^=1;case_name="corrupt retry journal refuses at entry";
        start_ex(4,86400,POLICY_RETRY);
        assert(!cb->EvtDevicePrepareHardware && !fake_bar0_maps && !fake_mode_writes);
        WdfObjectDelete(device);gu_sim_set_dma_lookup(NULL);gu_sim_shutdown();
        puts("PASS: corrupt retry journal refuses before marker I/O or GPU setup");
        retry_seed_valid=0;
    }

	/* Automatic arming preserves the original durable-before-Fill engine path. */
    case_name="automatic ticket consumes only at the proven Fill checkpoint";
    start_ex(4,86400,POLICY_AUTO);
    laptop_msi(0x81); after_reset=laptop_msi_lost;
    assert(!GuOsAttempt()->Consumed && !fake_mode_writes && !fake_marker_reads && !fake_marker_writes && !fake_registry_flush_calls);
    assert(fake_shutdown_reads==1 && !fake_bar0_maps && !fake_asset_loads);
    fake_registry_flush_status=STATUS_SUCCESS;
    prepare(); fill(); u=record();
    assert(u.Policy==GU_UNLOCK_NEXT_BOOT && u.EngineResult==0 && u.Durable && !u.UndurableAccepted);
    assert(gu_sim_unlocked() && fake_mode_writes==1);
    save_record("unlock-auto.bin"); save_startup("startup-auto.bin"); save_handoff("handoff-auto.bin");
    stop();
    puts("PASS: automatic arming keeps entry read-only and consumes durably at the original cold Fill before engine access");
    case_name="no health renewal leaves next boot inert";
    start_ex(0,86400,POLICY_AUTO);
    assert(!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_bar0_maps);
    WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
    puts("PASS: absent health renewal makes the following load inert without GPU access");
    {
        const LONGLONG ages[]={0,-3600,86400,86400,86400};
        const ULONG options[]={POLICY_AUTO,POLICY_AUTO,POLICY_AUTO|AUTO_DISABLED,POLICY_AUTO|AUTO_LATE_ENTRY,POLICY_AUTO|AUTO_BAD_ENABLE};
        for(n=0;n<5;n++) {
            case_name="automatic tickets reject invalid time or enrollment value";
            start_ex(4,ages[n],options[n]);
            assert(!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_bar0_maps && !fake_marker_reads);
            WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
        }
        puts("PASS: next-boot ticket rejects same-boot reload clock rollback disabled or non-one enrollment and late runtime entry");
    }
    {
        const ULONG cases[]={AUTO_DIRTY_BOOT,AUTO_MISSING_SHUTDOWN,AUTO_FUTURE_SHUTDOWN,AUTO_ZERO_SHUTDOWN};
        for(n=0;n<4;n++) {
            case_name="shutdown admission refuses dirty or uncertain predecessor";
            start_ex(4,86400,POLICY_AUTO|cases[n]);
            assert(!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_marker_reads && !fake_marker_writes);
            assert(!fake_bar0_maps && !fake_asset_loads && !fake_reset_calls);
            WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
        }
        puts("PASS: a crash-left ticket and missing zero or future shutdown evidence refuse before marker I/O or GPU setup");
    }
    case_name="automatic ticket never accepts an undurable token";
    start_ex(4,86400,POLICY_AUTO|AUTO_NO_DURABLE);
    assert(!GuOsAttempt()->Consumed && !fake_mode_writes);
    prepare(); fill(); u=record();
    assert(GuOsAttempt()->Consumed && !GuOsAttempt()->Durable && !GuOsAttempt()->UndurableAccepted);
    assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && !fake_reset_calls && !writes && !fake_config_writes);
    stop();
    puts("PASS: automatic arming refuses engine execution when mandatory Fill persistence fails");
    case_name="unreadable marker cannot bypass successful registry flush";
    start_ex(4,86400,POLICY_AUTO|AUTO_UNREADABLE_MARKER);
    fake_registry_flush_status=STATUS_SUCCESS;
    prepare(); fill(); u=record();
    assert(GuOsAttempt()->Durable && !GuOsAttempt()->UndurableAccepted);
    assert(GuOsAttempt()->Refusal==GU_REFUSAL_REPLAY_UNRULED && u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && !writes && !fake_config_writes);
    stop();
    puts("PASS: policy-2 unreadable marker refuses possible replay even when the hive flush succeeds");
    case_name="automatic ticket cannot bypass a missing registry key";
    start_ex(4,86400,POLICY_AUTO|AUTO_FAIL_OPEN);
    assert(!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_bar0_maps);
    WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
    puts("PASS: inaccessible automatic enrollment remains inert before all device setup");

	/* A sequential run after release is necessary but insufficient: the old
	 * null guard passed it. The second case intercepts the registry copy so
	 * the unfixed worker frees its source in between pointer load and memcpy.
	 * The model rejects the dead source before dereferencing it. */
	{
		unsigned before;
		case_name="deferred rewrite after hardware release";
		start(4,60); prepare(); fill(); before=fake_handoff_writes;
		assert(FakeQueuedWorkItems(device)==1);
		assert(cb->EvtDeviceD0Exit(device,3)==0 && cb->EvtDeviceReleaseHardware(device,NULL)==0);
		assert(FakeRunWorkItems(device)==1 && fake_handoff_writes==before);
		finish_released_device();
		case_name="release interleaves with a deferred handoff registry copy";
		start(4,60); prepare(); fill(); before=fake_handoff_writes; release_hook_fired=0;
		fake_before_handoff_write=release_during_deferred_handoff_copy;
		assert(FakeRunWorkItems(device)==1 && !release_hook_fired && fake_handoff_writes==before);
		fake_before_handoff_write=NULL;
		assert(cb->EvtDeviceD0Exit(device,3)==0 && cb->EvtDeviceReleaseHardware(device,NULL)==0);
		finish_released_device();
		puts("PASS: deferred rewrite after release never accesses the handoff allocation; forced registry-copy interleaving detects the old use-after-free");
	}
	{
		unsigned long reads;
		case_name="no engine means no teardown capture or record write";
		start(4,60); prepare();
		assert(cb->EvtDeviceD0Exit(device,3)==0); reads=fake_config_reads;
		assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
		assert(fake_config_reads==reads && fake_teardown_writes==0);
		finish_released_device();
		puts("PASS: teardown capture is skipped entirely when the engine never ran");
	}
	{
		struct gu_teardown_record original,again; unsigned long reads;
		case_name="teardown capture is immutable after the first release";
		start(4,60); prepare(); fill();
		assert(cb->EvtDeviceD0Exit(device,3)==0 && cb->EvtDeviceReleaseHardware(device,NULL)==0);
		original=teardown_record(); reads=fake_config_reads;
		assert(original.ImageValid && fake_teardown_writes==1);
		GuPnpTxnRelease(device); again=teardown_record();
		assert(fake_teardown_writes==1 && fake_config_reads==reads && !memcmp(&original,&again,sizeof(original)));
		assert(FakeRunWorkItems(device)==1); finish_released_device();
		puts("PASS: teardown capture runs once per load and a repeated release cannot replace the diagnostic");
	}
	{
		struct gu_teardown_record d;
		struct gu_handoff_record before,after;
		struct gu_unlock_status old,latest;
		for(n=0;n<4;n++) {
			ULONG config_writes; unsigned long reads;
			case_name="release-time PCI configuration is diagnostic only";
			start(4,60); laptop_msi(0x81); prepare(); after_reset=laptop_msi_lost; fill();
			before=handoff_record(); old=record(); config_writes=fake_config_log_count;
			/* Model a change after the pre-NVIDIA handoff. It need not be the
			 * cause of failure: normal interrupt teardown can change MSI too. */
			put16(0x6a,0x80); put32(0x6c,0xfee01004u);
			if(n) cb->EvtDeviceSurpriseRemoval(device);
			assert(cb->EvtDeviceD0Exit(device,3)==0);
			if(n==2) fake_config_long_fail=1;
			if(n==3) put32(0,0xdeadbeefu);
			reads=fake_config_reads;
			assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
			d=teardown_record(); after=handoff_record(); latest=record();
			assert(fake_config_reads==reads+1 && fake_config_log_count==config_writes);
			assert(memcmp(&before,&after,sizeof(before))==0 && memcmp(&old,&latest,sizeof(old))==0);
			assert(d.AttemptLo==old.AttemptLo && d.AttemptHi==old.AttemptHi && d.Reason==1 && d.OwnerResets==old.Resets);
			assert(!(d.Flags&GU_TD_POWERED) && (d.Flags&GU_TD_BUS_HELD));
			if(n<2) {
				assert(d.ImageValid && !d.ReadStatus && !d.Unavailable && d.ReadBytes==4096);
				assert(d.MsiControl==0x80 && d.Image[0x6c/4]==0xfee01004u && d.Command==0x404);
				if(n) assert(d.Flags&GU_TD_REMOVED);
			} else {
				assert(!d.ImageValid && d.ReadStatus && d.Command==~0u && d.MsiControl==~0u);
				assert(d.Unavailable==(n==2 ? GU_TD_SHORT_READ : GU_TD_WRONG_IDENTITY));
			}
			if(n==0) save_teardown("teardown-present.bin");
			if(n==1) save_teardown("teardown-logically-removed.bin");
			if(n==2) save_teardown("teardown-unavailable.bin");
			if(n==3) save_teardown("teardown-wrong-identity.bin");
			assert(FakeRunWorkItems(device)==1 && fake_config_reads==reads+1 && fake_config_log_count==config_writes);
			finish_released_device();
		}
		puts("PASS: teardown captures one bus-only PCI sample after stop or logical removal, preserves GPHF/GULK, and records short/wrong-identity reads as unavailable without hardware writes");
	}
	/* Reproduce the real reset loss through the real engine/owner/provider.
	 * Only MSI address/control are repaired. Status 080 and unknown 89c stay
	 * as observed. A byte-identical final Command is not enough without this. */
	{
		struct gu_handoff_record h;
		case_name="0.10.7 laptop MSI handoff after completed engine reset";
		start(4,60); laptop_msi(0x81); prepare(); after_reset=laptop_msi_lost; fill(); consumed();
		u=record(); h=handoff_record();
		assert(u.EngineResult==0 && gu_sim_unlocked() && fake_reset_calls==1 && !fake_live_buffers);
		assert(COMMAND()==0x404 && get32(0x68)==0x00817805u && get32(0x6c)==0xfee00004u);
		assert(get32(0x80)==0x00002937u && get32(0x89c)==8);
		assert(fake_config_log_count==4 && fake_config_log[2].Offset==0x6c && fake_config_log[2].Length==4);
		assert(fake_config_log[3].Offset==0x6a && fake_config_log[3].Length==2 && fake_config_log[3].Value==0x81);
		assert(h.Outcome==GU_MSI_RESTORED && !h.RestoreStatus && h.Writes==2 && h.Offset==0x68 && h.Length==16);
		assert(h.ImageValid==7 && h.ControlBefore==0x81 && h.ControlReset==0x80 && h.ControlFinal==0x81);
		assert(h.Before[0x6c/4]==0xfee00004u && h.Reset[0x6c/4]==0 && h.Final[0x6c/4]==0xfee00004u);
		assert(h.AttemptLo==u.AttemptLo && h.AttemptHi==u.AttemptHi && h.BeforeRestoreDifferences==4);
		assert(u.FinalDifferences==2 && h.FinalDifferences==2 && status_value(L"ConfigWrites")==4);
		save_record("unlock-msi-restored.bin"); save_handoff("handoff-restored.bin"); stop();
		puts("PASS: real 0.10.6 laptop MSI loss is restored after reset, enable last, with exact same-attempt before/reset/final images and untouched status/unknown registers");

		case_name="MSI unchanged needs no write";
		start(4,60); laptop_msi(0x81); prepare(); fill();
		h=handoff_record(); only_span_writes(2);
		assert(h.Outcome==GU_MSI_UNCHANGED && !h.RestoreStatus && !h.Writes); save_handoff("handoff-unchanged.bin"); stop();
		case_name="MSI initially disabled is never enabled by restore";
		start(4,60); laptop_msi(0x80); prepare(); after_reset=laptop_msi_lost; fill();
		h=handoff_record(); only_span_writes(2);
		assert(h.Outcome==GU_MSI_NOT_APPLICABLE && !h.Writes && !(get16(0x6a)&1u)); stop();
		case_name="MSI repaired after failed firmware and owner cleanup reset";
		start(4,60); laptop_msi(0x81); prepare(); after_reset=laptop_msi_lost; fwsec_fails(); fill();
		h=handoff_record(); u=record();
		assert((LONG)u.EngineResult==-EIO && !status_value(L"Unlocked") && fake_reset_calls==1 && !fake_live_buffers);
		assert(h.Outcome==GU_MSI_RESTORED && h.ImageValid==7 && get16(0x6a)==0x81 && get32(0x6c)==0xfee00004u); stop();
		case_name="no reset means no MSI repair";
		start(4,60); laptop_msi(0x81); prepare(); fake_common_buffer_status=STATUS_INSUFFICIENT_RESOURCES; fill();
		h=handoff_record(); only_span_writes(2);
		assert(h.Outcome==GU_MSI_PENDING && !h.Calls && !h.Writes && !fake_reset_calls && h.ImageValid==5);
		save_handoff("handoff-pending.bin"); fake_common_buffer_status=STATUS_SUCCESS; stop();
		puts("PASS: unchanged or initially disabled MSI causes no capability writes; no reset means no replay; failed firmware cleanup restores MSI without claiming engine success");

		case_name="MSI topology changed: no replay";
		start(4,60); laptop_msi(0x81); prepare(); after_reset=msi_layout_changed; fill();
		h=handoff_record(); only_span_writes(2);
		assert(h.Outcome==GU_MSI_FAILED && h.RestoreStatus && !h.Writes && !status_value(L"Unlocked"));
		assert(record().EngineResult==0); save_handoff("handoff-layout-failed.bin"); stop();
		for(i=0;i<2;i++) {
			case_name=i ? "MSI enable write lost" : "MSI payload write lost";
			start(4,60); laptop_msi(0x81); prepare(); after_reset=laptop_msi_lost;
			fake_on_config_write=i ? msi_enable_write_lost : msi_payload_write_lost; fill();
			h=handoff_record(); assert(h.Outcome==GU_MSI_FAILED && h.RestoreStatus && !status_value(L"Unlocked"));
			assert(h.Writes==(i ? 2u : 1u) && !(get16(0x6a)&1u) && record().EngineResult==0);
			assert(h.LastWriteStatus && h.LastWriteActual!=h.LastWriteExpected && !fake_live_buffers);
			if(!i) save_handoff("handoff-write-failed.bin"); stop();
		}
		puts("PASS: changed MSI layout or failed payload/enable readback prevents a restored-handoff claim and never enables MSI after a failed payload");
		for(n=0;n<4;n++) {
			case_name="MSI write byte count or readback unavailable";
			start(4,60); laptop_msi(0x81); prepare(); after_reset=laptop_msi_lost;
			if(n<3) { fake_config_return_override_offset=0x6c; fake_config_return_override_length=n==2 ? 8u : n; }
			else fake_config_short_at=0x6c;
			fill(); h=handoff_record();
			assert(h.Outcome==GU_MSI_FAILED && h.RestoreStatus && h.Writes==1 && h.LastWriteActual==~0u);
			assert(!(get16(0x6a)&1u) && !status_value(L"Unlocked") && fake_config_log_count==3);
			stop();
		}
		puts("PASS: zero/short/overreported PCI writes and unreadable readback stop MSI repair before enable");
		for(n=0;n<4;n++) {
			u16 control=(u16)(0x15u | ((n&1) ? 0x80u : 0u) | ((n&2) ? 0x100u : 0u));
			ULONG data=(control&0x80) ? 12u : 8u, mask=(control&0x80) ? 16u : 12u;
			case_name="32/64-bit MSI with/without vector masking";
			start(4,60); laptop_msi(control);
			memset(fake_config+0x78,0,0x58); fake_config[0x69]=0x90;
			put32(0x90,0x00020010u); put32(0x94,1u<<28); put16(0x98,0x2937);
			if(control&0x80) put32(0x70,0x12345678u);
			put16(0x68+data,0x69);
			if(control&0x100) { put32(0x68+mask,0x55); put32(0x68+mask+4,0x10101010u); }
			memcpy(expected,fake_config,sizeof(expected));
			prepare(); msi_keep_enabled=n&1; after_reset=msi_variant_lost; fill();
			h=handoff_record(); assert(h.Outcome==GU_MSI_RESTORED && !h.RestoreStatus && get16(0x6a)==control);
			assert(get32(0x6c)==0xfee00004u && get16(0x68+data)==0x69);
			assert(fake_config_log[fake_config_log_count-1].Offset==0x6a && fake_config_log[fake_config_log_count-1].Value==control);
			if(msi_keep_enabled) assert(fake_config_log[2].Offset==0x6a && !(fake_config_log[2].Value&1u));
			if(control&0x100) {
				assert(get32(0x68+mask)==0x55 && get32(0x68+mask+4)==0xa5a5a5a5u);
				for(i=2;i<fake_config_log_count;i++) assert(fake_config_log[i].Offset!=0x68+mask+4);
			}
			if(n==3) save_handoff("handoff-masked64.bin"); stop();
		}
		puts("PASS: 32/64-bit MSI payloads and optional vector masks restore exactly, active MSI disables first, pending bits are never written");
		for(n=0;n<2;n++) {
			case_name="MSI repair refuses changed BAR or read-only layout flags";
			start(4,60); laptop_msi(0x81); prepare(); after_reset=n ? msi_readonly_changed : msi_bar_changed; fill();
			h=handoff_record(); only_span_writes(n ? 2u : 1u);
			assert(h.Outcome==GU_MSI_FAILED && h.RestoreStatus && !h.Writes && !status_value(L"Unlocked")); stop();
		}
		for(n=0;n<6;n++) {
			struct gu_os_bus *bus=NULL; struct gu_pci_state state;
			case_name="invalid conventional capability rejects the engine";
			start(4,60); laptop_msi(0x81); prepare();
			if(n==0) fake_config[0x69]=0x68; /* cycle */
			if(n==1) { fake_config[0x69]=0x40; put32(0x40,0x00810005u); } /* duplicate MSI */
			if(n==2) put16(0x6a,0x83u|0x30u); /* MME greater than MMC */
			if(n==3) put16(0x6a,0x481u); /* unsupported extended data control */
			if(n==4) { fake_config[0x69]=0x40; put32(0x40,0x00027809u); } /* invalid VSEC length */
			if(n==5) put16(0x7a,3); /* unsupported PCIe capability version */
			assert(GuOsBusAcquire(device,&bus)==STATUS_SUCCESS);
			assert(GuPciSnapshot(&state,bus)!=STATUS_SUCCESS && !state.valid);
			assert(GuPciHandoffWrite(device,&state)==STATUS_SUCCESS); h=handoff_record(); only_span_writes(0);
			assert(h.AdmissionStatus && h.Outcome==GU_MSI_FAILED && !h.Writes && !fake_reset_calls && !fake_live_buffers);
			if(n==0) save_handoff("handoff-admission-failed.bin");
			GuPciRelease(&state); GuOsBusRelease(bus); stop();
		}
		{
			struct gu_os_bus *bus=NULL; struct gu_pci_state state;
			case_name="capability-list-present lost across reset forbids MSI replay";
			start(4,60); laptop_msi(0x81); prepare();
			assert(GuOsBusAcquire(device,&bus)==STATUS_SUCCESS && GuPciSnapshot(&state,bus)==STATUS_SUCCESS);
			laptop_msi_lost(); put16(6,(u16)(get16(6)&~0x10u));
			assert(GuPciMsiRestore(&state)!=STATUS_SUCCESS && !state.handoff->Writes);
			only_span_writes(0); GuPciRelease(&state); GuOsBusRelease(bus); stop();
		}
		puts("PASS: changed BAR/read-only MSI state refuses replay; cycles, duplicate MSI and invalid controls refuse before firmware or reset");
	}

	/* 1. A cold card, in the laptop's model: the hive refuses the flush at
	 *    the first Fill, the marker file is written through. The engine
	 *    unlocks it inside the open span; nothing differed afterwards. */
	case_name="cold card, engine succeeds";
	start(4,60);
	assert(cb->EvtDevicePrepareHardware && fake_mode_reads==1);
	prepare();
	assert(fake_asset_loads==5 && fake_bar0_maps==1 && fake_reset_calls==0 && fake_marker_reads==1 && fake_marker_present);
	fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked() && dma_misses==0 && dma_hits>0 && writes>0);
	consumed();
	assert(fake_reset_calls==1 && resets_ok==1 && !fake_live_buffers);
	only_span_writes(2);
	assert(fake_config_log[0].Value==0x0406 && fake_config_log[1].Value==0x0404);
	assert(COMMAND()==0x404 && config_as_left(0x1000));
	unlocked_status(); ready_span();
	assert(status_value(L"Resets")==1 && status_value(L"ConfigWrites")==2);
	u=record(); unlocked_record(&u);
	assert(u.Resets==1 && u.FinalDifferences==0 && u.Listed==0);
	assert(!u.HeaderDifferences && !u.CapabilityDifferences && !u.VendorDifferences);
	for(i=0;i<GU_UNLOCK_DIFFS;i++) assert(u.Diff[i].Offset==0xffffffffu);
	assert(has_event(GU_ST_TOKEN_FLUSH,STATUS_REGISTRY_IO_FAILED) && has_event(GU_ST_ATTEMPT_MARKER,STATUS_SUCCESS));
	assert(has_event(GU_ST_ATTEMPT_POLICY,STATUS_SUCCESS) && has_event(GU_ST_UNLOCK_OBSERVE,STATUS_SUCCESS));
	assert(!count_events(GU_ST_TRACE_FLUSH) && !count_events(GU_ST_UNLOCK_RESTORE));
	save_record("unlock-clean.bin");
	/* The receipt is saved after the deferred rewrite, so it holds every
	 * event of one attempt. */
	rewrite_queued(); no_replay();
	save_startup("startup-unlock.bin");
	stop();

	/* 2. When the hive does accept the flush, that alone is the durable
	 *    token: no marker is written, and nothing is retried later. */
	case_name="the hive accepts the token's flush";
	start(4,60); fake_registry_flush_status=STATUS_SUCCESS; prepare(); fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked());
	consumed();
	assert(fake_registry_flush_calls==1 && fake_marker_writes==0 && fake_marker_present);
	only_span_writes(2);
	u=record();
	assert(u.Stage==GU_UNLOCK_OBSERVED && u.Durable==1 && u.FlushStatus==(ULONG)STATUS_SUCCESS);
	assert((NTSTATUS)u.MarkerStatus==STATUS_NOT_SUPPORTED && !u.ReplayRefused);
	assert(FakeRunWorkItems(device)==1 && record().LaterFlushStatus==(ULONG)STATUS_NOT_SUPPORTED && fake_registry_flush_calls==1);
	stop();

	/* Preserve the allocator's exact error in the persisted full engine log;
	 * the engine must still fail before publication/reset, with a spent token.
	 * Every request made is listed with its own status. As on the laptop, the
	 * framework refuses the three requests with a range itself. */
	{
		NTSTATUS errors[]={(NTSTATUS)0xc000000du,(NTSTATUS)0xc000009au};
		const char *plain[]={"packet32 any address: refused 0xc000000d", "packet32 any address: refused 0xc000009a"};
		for(i=0;i<2;i++) {
			char log[GU_TXN_LOG_BYTES]; ULONG bytes=sizeof(log);
			case_name="WDF allocation error reaches the engine log";
			start(4,60); prepare(); fake_common_buffer_status=errors[i]; fill(); consumed();
			u=record();
			assert((LONG)u.EngineResult==-ENOMEM && !u.Resets && !u.Exposed && u.Durable);
			assert(!fake_live_buffers && !fake_reset_calls && !u.FinalDifferences && COMMAND()==0x404);
			assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Log",NULL,log,&bytes)==0);
			assert(strstr(log,"WDF common buffer attempted=1") && strstr(log,"status=0xc0000004"));
			assert(strstr(log,"tries=6") && strstr(log,plain[i]));
			assert(strstr(log,"scatter32 0x1000-0xffffffff: refused 0xc0000004"));
			assert(occurrences(log,": refused 0x")==6);
			assert(strstr(log,"DMA allocation failed: asset=booter"));
			if(!i) save_record("unlock-wdf-allocation-failed.bin");
			fake_common_buffer_status=0; stop();
		}
		puts("PASS: exact WDF allocation errors reach persisted engine logs before DMA exposure, with token consumed and no GPU reset, and every request is listed");
	}
	/* Below-page, unaligned and crossing-end buffers are different failures;
	 * none may be described as simply an address above 4 GiB. */
	{
		uint64_t rejected[]={0,0x1001,0xfffff000ULL};
		const char *reasons[]={"rejected: below first page", "rejected: unaligned logical address", "rejected: buffer crosses the 4 GiB boundary"};
		for(i=0;i<3;i++) {
			char log[GU_TXN_LOG_BYTES]; ULONG bytes=sizeof(log);
			case_name="invalid DMA address has a precise rejection reason";
			start(4,60); prepare(); fake_kmdf_bounds=1;
			rejected_dma_address=rejected[i]; fake_common_buffer_hook=rejected_dma_answer;
			fill(); consumed(); u=record();
			assert((LONG)u.EngineResult==-ENOMEM && !u.Resets && !u.Exposed && u.Durable && !fake_live_buffers);
			assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Log",NULL,log,&bytes)==0 && strstr(log,reasons[i]));
			fake_common_buffer_hook=NULL; fake_kmdf_bounds=0; stop();
		}
		puts("PASS: invalid DMA spans are released before exposure and persisted logs distinguish below-page, alignment and end-of-range failures");
	}
	/* The laptop's likely answers, end to end: the reference port's request is
	 * refused, the device's own enabler answers, and the engine runs on to the
	 * end on that buffer. The log names the request and its address; later
	 * buffers use the request that answered. */
	{
		char log[GU_TXN_LOG_BYTES]; ULONG bytes=sizeof(log);
		case_name="common buffer: first request refused, the next answers; the engine runs on";
		start(4,60); prepare();
		FakeAnswer(2,2,(NTSTATUS)0xc000009au,0); fake_next_logical=0x12000000;
		count=(ULONG)fake_buffer_calls; fake_dbg_capture=1;
		fill(); consumed();
		u=record(); unlocked_record(&u); only_span_writes(2);
		assert(FakeRegistryValue(FAKE_STATUS_PATH,L"Log",NULL,log,&bytes)==0);
		/* The log keeps its newest messages, so by the end of a complete run
		 * its first lines may be cut; what it says about the requests stays. */
		assert(strstr(log,"common buffer requests: DMA enablers packet32=0x00000000 scatter32=0x00000000 default=0x00000000, tries=2"));
		assert(strstr(log,"default any address: refused 0xc000009a"));
		assert(strstr(log,"packet32 any address: answered 0x0000000012000000, used"));
		assert(occurrences(log,": refused 0x")>=1 && occurrences(log,", used")>=1);
		{
			char totals[160]; unsigned calls=(unsigned)fake_buffer_calls-count;
			snprintf(totals,sizeof(totals),"common buffer trace: allocations=%u requests=%u scope=bounded_tail",calls-1,calls);
			assert(strstr(log,totals));
			assert(occurrences(fake_dbglog,"common buffer requests:")>=(int)calls-1);
		}
		fake_dbg_capture=0;
		assert(strstr(log,"PCIe FLR returned: result=0"));
		save_record("unlock-allocation-fallback.bin");
		stop();
		puts("PASS: a refused first common-buffer request is followed by another that answers inside 4 GiB; the engine completes and the log names the request and its address");
	}

	/* 3. The reset changes the capability registers. They are recorded with
	 *    their owner and left as the reset left them: the engine's own checks
	 *    pass, and the card still unlocks. With and without MSI-X enabled:
	 *    there is no table to capture, because nothing writes one back. */
	for(msix_enabled=0;msix_enabled<=1;msix_enabled++) {
		case_name="reset changes the capabilities: recorded, left to the OS";
		reset_effect=1;
		start(4,60); prepare(); fill();
		if(!gu_sim_unlocked()) dump();
		assert(gu_sim_unlocked());
		consumed();
		assert(fake_reset_calls==1);
		only_span_writes(2);
		assert(COMMAND()==0x404 && get32(0x60)==0 && get32(0x144)==0 && get16(0x4a)==0x0007);
		u=record(); unlocked_record(&u);
		if(u.FinalDifferences!=capability_count() || u.Listed!=capability_count()) {
			fprintf(stderr,"'%s': final %lu listed %lu (header %lu capability %lu vendor %lu)\n",case_name,
				(unsigned long)u.FinalDifferences,(unsigned long)u.Listed,(unsigned long)u.HeaderDifferences,
				(unsigned long)u.CapabilityDifferences,(unsigned long)u.VendorDifferences);
			for(i=0;i<u.Listed;i++) fprintf(stderr,"   %#x %08x -> %08x owner %lu\n",(unsigned)u.Diff[i].Offset,
				(unsigned)u.Diff[i].Before,(unsigned)u.Diff[i].After,(unsigned long)u.Diff[i].Owner);
		}
		assert(u.FinalDifferences==capability_count() && u.Listed==capability_count());
		assert(u.CapabilityDifferences==capability_count() && !u.HeaderDifferences && !u.VendorDifferences);
		for(i=0;i<capability_count();i++) {
			assert(u.Diff[i].Offset==capability_at(i) && u.Diff[i].Owner==GU_UNLOCK_OWNER_CAPABILITY);
			assert(u.Diff[i].Before==((const u32 *)expected)[capability_at(i)/4]);
		}
		assert(u.Diff[capability_count()].Offset==0xffffffffu && diff_at(&u,0x004)==NULL && diff_at(&u,0x006)==NULL);
		if(msix_enabled==1) save_record("unlock-capabilities.bin");
		rewrite_queued();
		stop(); reset_effect=0;
	}
	msix_enabled=0;		/* the model of every later case: MSI-X not enabled, as before NVIDIA starts */

	/* 4. The reset changes the header too. The engine stops at its own
	 *    post-reset check, the differences are listed with the header first,
	 *    and still nothing is written: the span cannot even verify its close. */
	case_name="reset changes the header too: the engine stops, nothing is written";
	reset_effect=2;
	start(4,60); prepare(); fill();
	/* The model keeps the selectors the engine wrote before its reset; the
	 * driver reports what the engine said: a failure. */
	assert(fake_reset_calls==1);
	consumed();
	only_span_writes(1);
	assert(COMMAND()==0x0402);
	assert(status_value(L"Stage")==GU_TXN_COLD_BLOCKED && cold().Result==GU_COLD_RESTORE_FAILED);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_OBSERVED && (LONG)u.EngineResult==-EIO);
	assert(u.FinalDifferences==capability_count()+HEADER_CHANGED && !u.FailedObservations && u.Listed==capability_count()+HEADER_CHANGED);
	assert(u.HeaderDifferences==HEADER_CHANGED && u.CapabilityDifferences==capability_count() && !u.VendorDifferences);
	for(i=0;i<HEADER_CHANGED;i++) assert(u.Diff[i].Offset==header_changed[i] && u.Diff[i].Owner==GU_UNLOCK_OWNER_HEADER);
	for(i=0;i<capability_count();i++)
		assert(u.Diff[HEADER_CHANGED+i].Offset==capability_at(i) && u.Diff[HEADER_CHANGED+i].Owner==GU_UNLOCK_OWNER_CAPABILITY);
	assert(diff_at(&u,0x010)->Before==0xfb000000u && diff_at(&u,0x010)->After==0);
	assert(u.CommandAfterEngine==0x0402 && u.CommandFinal==0x0402 && diff_at(&u,0x004)==NULL);
	save_record("unlock-header.bin");
	assert(FakeRunWorkItems(device)==1);
	stop(); reset_effect=0;

	/* 5. Dwords outside the header and every capability are the vendor's.
	 *    More than the list holds: the count is true, the list is full, and
	 *    a header difference displaces the least important entries. */
	case_name="vendor space differs more times than the list holds";
	start(4,60); prepare(); after_reset=vendor_changes; fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked());
	consumed();
	only_span_writes(2);
	u=record();
	if(u.FinalDifferences!=64 || u.Listed!=GU_UNLOCK_DIFFS) {
		fprintf(stderr,"'%s': final %lu listed %lu (header %lu capability %lu vendor %lu) failed %lu\n",case_name,
			(unsigned long)u.FinalDifferences,(unsigned long)u.Listed,(unsigned long)u.HeaderDifferences,
			(unsigned long)u.CapabilityDifferences,(unsigned long)u.VendorDifferences,(unsigned long)u.FailedObservations);
		for(i=0;i<u.Listed && i<4;i++) fprintf(stderr,"   %#x %08x -> %08x owner %lu\n",(unsigned)u.Diff[i].Offset,
			(unsigned)u.Diff[i].Before,(unsigned)u.Diff[i].After,(unsigned long)u.Diff[i].Owner);
		fprintf(stderr,"   last %#x\n",(unsigned)u.Diff[u.Listed-1].Offset);
	}
	assert(u.FinalDifferences==64 && u.Listed==GU_UNLOCK_DIFFS && u.VendorDifferences==GU_UNLOCK_DIFFS);
	assert(!u.HeaderDifferences && !u.CapabilityDifferences);
	for(i=0;i<GU_UNLOCK_DIFFS;i++)
		assert(u.Diff[i].Offset==0x200+4*i && u.Diff[i].Owner==GU_UNLOCK_OWNER_VENDOR && u.Diff[i].After==0x12345678u+0x200+4*i);
	save_record("unlock-vendor.bin");
	stop();

	case_name="a header difference displaces the least important ones";
	reset_effect=2;
	start(4,60); prepare(); after_reset=vendor_changes; fill();
	consumed();
	only_span_writes(1);
	u=record();
	assert(u.FinalDifferences==64+capability_count()+HEADER_CHANGED && !u.FailedObservations && u.Listed==GU_UNLOCK_DIFFS);
	assert(u.HeaderDifferences==HEADER_CHANGED && u.CapabilityDifferences==capability_count());
	assert(u.VendorDifferences==GU_UNLOCK_DIFFS-HEADER_CHANGED-capability_count());
	for(i=0;i<HEADER_CHANGED;i++) assert(u.Diff[i].Owner==GU_UNLOCK_OWNER_HEADER);
	for(i=0;i<capability_count();i++) assert(u.Diff[HEADER_CHANGED+i].Owner==GU_UNLOCK_OWNER_CAPABILITY);
	assert(u.Diff[HEADER_CHANGED+capability_count()].Offset==0x200 && u.Diff[GU_UNLOCK_DIFFS-1].Owner==GU_UNLOCK_OWNER_VENDOR);
	stop(); reset_effect=0;

	/* 6. A bus that answers only 256 bytes: the image is that long, and
	 *    only what lies in it can be compared. Nothing outside is read. */
	case_name="256-byte configuration space";
	reset_effect=1;
	start(4,60); fake_config_space=0x100; prepare(); fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked());
	consumed();
	only_span_writes(2);
	u=record(); token_by_marker(&u);
	if(u.SnapshotBytes!=0x100 || u.FinalDifferences!=4 || u.Listed!=4) {
		fprintf(stderr,"'%s': image %#x final %lu listed %lu (header %lu capability %lu vendor %lu) failed %lu of %lu\n",case_name,
			(unsigned)u.SnapshotBytes,(unsigned long)u.FinalDifferences,(unsigned long)u.Listed,(unsigned long)u.HeaderDifferences,
			(unsigned long)u.CapabilityDifferences,(unsigned long)u.VendorDifferences,(unsigned long)u.FailedObservations,(unsigned long)u.Observations);
		for(i=0;i<u.Listed;i++) fprintf(stderr,"   %#x %08x -> %08x owner %lu\n",(unsigned)u.Diff[i].Offset,
			(unsigned)u.Diff[i].Before,(unsigned)u.Diff[i].After,(unsigned long)u.Diff[i].Owner);
	}
	assert(u.SnapshotBytes==0x100 && u.FinalDifferences==4 && u.Listed==4);
	assert(u.CapabilityDifferences==4 && !u.HeaderDifferences && !u.VendorDifferences);
	assert(diff_at(&u,0x060) && !diff_at(&u,0x048) && !diff_at(&u,0x144) && !diff_at(&u,0x1a8));
	rewrite_queued();
	stop(); reset_effect=0;

	/* 7. Firmware was launched and then failed. The owner's shutdown reset
	 *    runs after the provider has returned; what it changed is recorded
	 *    in End, and the device reaches NVIDIA's start as the reset left it. */
	case_name="launched, failed, the owner's reset changes the capabilities";
	reset_effect=1;
	start(4,60); prepare(); fwsec_fails(); fill();
	assert(!gu_sim_unlocked());
	consumed();
	assert(fake_reset_calls==1 && resets_ok==1 && !fake_live_buffers);
	only_span_writes(2);
	assert(COMMAND()==0x404 && get32(0x60)==0);
	assert(status_value(L"Stage")==GU_TXN_ENGINE_FAILED && (LONG)status_value(L"EngineResult")==-EIO);
	assert(status_value(L"Resets")==1 && status_value(L"Exposed")==1 && status_value(L"Unlocked")==0);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_OBSERVED && (LONG)u.EngineResult==-EIO && u.Resets==1);
	assert(u.FinalDifferences==capability_count() && u.Observations==2 && u.FailedObservations==0);
	assert(u.Ss0After!=0x88888888u && u.CommandFinal==0x404);
	save_record("unlock-failed.bin");
	rewrite_queued();
	stop(); reset_effect=0;

	/* 8. That shutdown reset is refused, or never completes: fail-stop, as
	 *    for every policy. Nothing is released. */
	for(n=3;n<=8;n++) {
		if(n==2) continue;
		case_name="launched, failed, shutdown reset fails";
		start(4,60); prepare(); fwsec_fails(); fake_reset_mode=(int)n;
		if(setjmp(fake_fatal_jump)==0) {
			assert(cb->EvtDeviceD0Entry(device,4)==0);
			NTSTATUS returned=FakeFill(device);
			fprintf(stderr,"'%s': shutdown reset mode %lu: start returned %#x after %d resets\n",case_name,(unsigned long)n,(unsigned)returned,fake_reset_calls);
			dump();
			assert(!"unsafe shutdown returned");
		}
		/* Reason 3: the request itself was refused (3, 8). Reason 4: it never
		 * produced exactly one successful completion (4, 5, 6, 7). */
		assert(fake_fatal_reason==((n==3 || n==8) ? 3 : 4) && dma_misses==0);
		/* A reset still pending on the halted machine is delivered late, while
		 * its wait block is still allocated. Nothing is released by it. */
		if(n==5) assert(FakeCompletePendingReset(STATUS_SUCCESS));
		halted(fake_fatal_reason);
	}

	/* 9. Surprise removal once the owner is armed is not a reset proof. */
	case_name="surprise removal armed";
	start(4,60); prepare(); remove_at=2;
	if(setjmp(fake_fatal_jump)==0) { fill(); assert(!"armed surprise removal returned"); }
	assert(fake_fatal_reason==8 && dma_misses==0);
	halted(8);

	/* 10. Removal before anything is launched: the engine is stopped. A
	 *     removed device is not written to, so the span cannot close; that
	 *     is reported. */
	case_name="surprise removal unarmed";
	start(4,60); prepare(); remove_at=1; fill();
	assert(!gu_sim_unlocked() && fake_reset_calls==0 && !fake_live_buffers);
	consumed();
	only_span_writes(1);
	assert(COMMAND()==0x0406);
	assert(cold().Result==GU_COLD_RESTORE_FAILED && status_value(L"Stage")==GU_TXN_COLD_BLOCKED);
	assert(status_value(L"Cancelled")==1 && status_value(L"Exposed")==0 && status_value(L"Resets")==0);
	u=record();
	assert(u.Stage==GU_UNLOCK_OBSERVED && u.Cancelled==1 && u.EngineResult!=0 && u.Resets==0 && u.CommandFinal==0x406);
	/* A cancelled HAL refuses every register read: the selectors were not
	 * read back, and the token was durable before the removal. */
	assert(u.Ss0After==~0u && u.Ss1After==~0u && u.Durable==1 && u.Observations==2 && u.FailedObservations==1 && u.FinalDifferences==~0u);
	save_record("unlock-removed.bin");
	rewrite_queued();
	stop();

	/* 11. The engine fails before it allocates or launches anything: no reset
	 *     at all, and the span closes as it does for the admission probe. */
	case_name="engine rejects the layout before launch";
	start(4,60); prepare(); break_layout=1; fill();
	assert(!gu_sim_unlocked());
	consumed();
	assert(fake_reset_calls==0 && !fake_live_buffers && dma_hits==0 && writes==0);
	only_span_writes(2);
	assert(COMMAND()==0x404 && config_as_left(0x1000));
	assert(status_value(L"Stage")==GU_TXN_ENGINE_FAILED && (LONG)status_value(L"EngineResult")==-ENODEV);
	assert(status_value(L"Exposed")==0 && status_value(L"Unlocked")==0 && status_value(L"Resets")==0);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_OBSERVED && (LONG)u.EngineResult==-ENODEV && u.Resets==0 && u.Exposed==0);
	assert(u.CommandAfterEngine==0x406 && u.CommandFinal==0x404 && u.FinalDifferences==0);
	rewrite_queued();
	stop();

	/* 12. Not a cold entry: no engine, and the token is still spent and made
	 *     durable. */
	case_name="WPR2 up at entry";
	start(4,60); prepare(); gu_sim_writel(0x1000u,regs+0x1fa828); fill();
	assert(!gu_sim_unlocked() && fake_reset_calls==0 && !fake_live_buffers && !dma_hits && !writes);
	consumed();
	only_span_writes(2);
	assert(COMMAND()==0x404 && config_as_left(0x1000));
	assert(cold().Result==GU_COLD_WPR2_UP && !(cold().Flags&GU_COLD_ENGINE_RAN));
	assert(status_value(L"Stage")==GU_TXN_COLD_BLOCKED);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_NOT_REACHED && u.EngineResult==0 && u.Resets==0);
	assert(u.Observations==0 && u.FinalDifferences==0 && u.CommandFinal==0);
	save_record("unlock-not-reached.bin");
	rewrite_queued();
	stop();

	/* 13. No image, no engine: there would be no evidence of what the reset
	 *     changed. */
	case_name="configuration image unreadable";
	start(4,60); prepare(); fake_config_long_fail=1; fill();
	assert(!gu_sim_unlocked() && fake_reset_calls==0 && !fake_live_buffers && !dma_hits);
	consumed();
	only_span_writes(2);
	assert(COMMAND()==0x404);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_SNAPSHOT && (NTSTATUS)u.SnapshotStatus!=STATUS_SUCCESS && u.SnapshotBytes==0);
	assert(u.EngineResult==0 && u.Resets==0);
	save_record("unlock-unreadable.bin");
	rewrite_queued();
	stop();

	/* 14. The image cannot be read after the reset. The engine's own checks
	 *     use short reads and still pass; the observations report what they
	 *     could not read instead of claiming that nothing differed. */
	case_name="image unreadable after the reset";
	start(4,60); prepare(); after_reset=image_unreadable; fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked() && fake_reset_calls==1);
	consumed();
	only_span_writes(2);
	assert(COMMAND()==0x404);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_OBSERVED && u.EngineResult==0 && u.Resets==1);
	assert(u.Observations==3 && u.FailedObservations==3 && u.FinalDifferences==~0u && u.Listed==0);
	assert(has_event(GU_ST_UNLOCK_OBSERVE,STATUS_DEVICE_CONFIGURATION_ERROR));
	assert(FakeRunWorkItems(device)==1);
	stop();

	/* 15. Firmware files missing: the provider does not prepare, the device
	 *     simply starts, and nothing is spent. */
	case_name="firmware missing";
	start(4,60); fake_assets_available=0; prepare(); fill();
	assert(fake_registry_mode==4 && !fake_mode_writes && fake_config_writes==0 && fake_reset_calls==0 && fake_registry_flush_calls==0);
	assert(status_value(L"Stage")==GU_TXN_PREPARE_FAILED && status_value(L"PrepareStatus")==(ULONG)STATUS_OBJECT_NAME_NOT_FOUND);
	assert(FakeQueuedWorkItems(device)==0);
	stop();

	/* 16. Observations that fail to reach the registry never change what the
	 *     attempt does with the device. */
	case_name="trace and record writes fail";
	start(4,60); prepare();
	fake_trace_fail_event=GU_ST_UNLOCK_ENGINE; fake_registry_fail=1; fake_unlock_write_fail=1;
	fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked() && fake_reset_calls==1);
	consumed();
	only_span_writes(2);
	assert(COMMAND()==0x404 && config_as_left(0x1000));
	assert(fake_unlock_writes==0 && FakeQueuedWorkItems(device)==1);	/* not one record write got through */
	stop();

	/* 17. The deferred rewrite is best effort too. */
	case_name="work item unavailable";
	start(4,60); prepare(); fake_fail_work_item=1; fill();
	assert(gu_sim_unlocked() && fake_reset_calls==1 && COMMAND()==0x404);
	consumed();
	assert(FakeQueuedWorkItems(device)==0 && FakeRunWorkItems(device)==0);
	u=record(); assert(u.Stage==GU_UNLOCK_OBSERVED && (NTSTATUS)u.LaterFlushStatus==STATUS_NOT_SUPPORTED);
	only_span_writes(2);
	stop();

	/* 18. Under the same loaded image a restarted device gets no provider:
	 *     the attempt is one per load, never per start. */
	case_name="second device under the same load";
	start(4,60); prepare(); fill();
	assert(gu_sim_unlocked() && fake_reset_calls==1 && fake_config_log_count==2);
	rewrite_queued();
	assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
	WdfObjectDelete(device);
	assert(!fake_live_adapters && !fake_live_buffers && !fake_os_allocs && fake_bar0_maps==fake_bar0_unmaps);
	n=fake_config_log_count;
	device=FakeDevice(1,0,target);
	assert(FakeAddDevice(device)==0); cb=FakePnpCallbacks(device);
	assert(cb->EvtDevicePrepareHardware);
	prepare(); fill();
	/* The second device's Fill wrote nothing: the log still holds exactly the
	 * first device's two span writes. */
	assert(fake_reset_calls==1 && fake_config_log_count==n && !fake_live_buffers && gu_sim_unlocked());
	only_span_writes(2);
	stop();

	/* 19. Arming. Only a fresh arm that carries an identity and a known
	 *     policy selects anything. A policy value that is absent is the
	 *     cautious one; five minutes is the freshness bound. */
	{
		static const LONGLONG ages[]={2000,3600,-3600,301,60,60,60,60,60};
		static const ULONG flags[]={0,0,0,0,1,2,4,8,POLICY_INVALID};
		static const char *const names[]={"arm too old","arm long expired","arm far in the future","arm just expired",
			"arm missing","no identity","arm value missing","trace unavailable at entry","unknown policy value"};
		for(n=0;n<9;n++) {
			case_name=names[n];
			start_ex(4,ages[n],flags[n]);
			assert(!cb->EvtDevicePrepareHardware && fake_registry_mode==4 && !fake_mode_writes && fake_registry_flush_calls==0);
			WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
		}
		case_name="arm at the freshness bound";
		expect_age=300; start_ex(4,300,0); prepare(); fill();
		if(!gu_sim_unlocked()) dump();
		assert(gu_sim_unlocked() && fake_reset_calls==1 && COMMAND()==0x404);
		consumed();
		u=record(); unlocked_record(&u);
		assert(u.Policy==GU_UNLOCK_REQUIRE_DURABLE && u.FinalDifferences==0);
		rewrite_queued();
		stop();
		case_name="arm just in the future";
		expect_age=0; start_ex(4,-30,0); prepare(); fill();
		assert(gu_sim_unlocked() && fake_reset_calls==1 && COMMAND()==0x404);
		consumed();
		u=record(); unlocked_record(&u);
		rewrite_queued();
		stop(); expect_age=60;
	}

	/* 20. The token is spent with one write and read back. When that write
	 *     is refused, or the arm no longer matches the one latched at entry,
	 *     nothing runs and nothing is flushed. */
	case_name="disarmed between entry and start";
	start(4,60); prepare(); fake_attempt_lo^=1; fill();
	assert(fake_registry_mode==4 && !fake_mode_writes && fake_config_writes==0 && fake_reset_calls==0 && !fake_live_buffers && fake_registry_flush_calls==0);
	assert(cold().Result==GU_COLD_JOURNAL_FAILED);
	u=record();
	assert(u.Stage==GU_UNLOCK_NOT_REACHED && (NTSTATUS)u.ConsumeStatus==STATUS_INVALID_DEVICE_STATE);
	assert(!u.Durable && (NTSTATUS)u.FlushStatus==STATUS_NOT_SUPPORTED);
	save_record("unlock-disarmed.bin");
	assert(FakeRunWorkItems(device)==1);
	stop();

	case_name="consume write fails";
	start(4,60); prepare(); fake_mode_write_fail=1; fill();
	assert(fake_registry_mode==4 && fake_config_writes==0 && fake_reset_calls==0 && fake_registry_flush_calls==0 && !fake_marker_writes);
	assert(cold().Result==GU_COLD_JOURNAL_FAILED);
	u=record();
	assert(u.Stage==GU_UNLOCK_NOT_REACHED && (NTSTATUS)u.ConsumeStatus==STATUS_ACCESS_DENIED);
	assert(FakeRunWorkItems(device)==1);
	stop();

	/* A written token is not spent without a successful zero read-back. */
	for(n=1;n<=2;n++) {
		case_name="consume readback refused";
		start(4,60); prepare(); fake_mode_readback_bad=(int)n; fill();
		assert(fake_mode_writes==1 && !fake_config_writes && !writes && !fake_reset_calls && fake_registry_flush_calls==0 && !fake_marker_writes);
		u=record(); assert(u.Stage==GU_UNLOCK_NOT_REACHED && u.ConsumeStatus!=0);
		assert(n==1 ? u.ReadbackStatus==0 && u.Readback==3 : u.ReadbackStatus!=0);
		assert(FakeRunWorkItems(device)==1);
		stop();
	}

	/* 21. Durability. With neither store accepting the token, the engine
	 *     does not run unless the arm said it may. */
	case_name="no durable store at the first Fill: the engine does not run";
	start(4,60); prepare(); fake_marker_write_status=STATUS_ACCESS_DENIED; fill();
	consumed();
	only_span_writes(0);
	assert(!fake_reset_calls && !fake_live_buffers && fake_marker_present && !writes && !dma_hits);
	assert(cold().Result==GU_COLD_JOURNAL_FAILED);
	u=record();
	assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && u.ConsumeStatus==(ULONG)STATUS_MEDIA_WRITE_PROTECTED);
	assert(!u.Durable && !u.UndurableAccepted && !u.ReplayRefused);
	assert((NTSTATUS)u.MarkerStatus==STATUS_ACCESS_DENIED && u.FlushStatus==(ULONG)STATUS_REGISTRY_IO_FAILED);
	assert(u.Observations==0 && u.EngineResult==0);
	assert(has_event(GU_ST_ATTEMPT_MARKER,STATUS_ACCESS_DENIED));
	save_record("unlock-not-durable.bin");
	fake_registry_flush_status=STATUS_SUCCESS;
	assert(FakeRunWorkItems(device)==1 && record().LaterFlushStatus==(ULONG)STATUS_SUCCESS);
	stop();

	case_name="marker that does not read back is no token";
	start(4,60); prepare(); fake_marker_corrupt=1; fill();
	consumed();
	only_span_writes(0);
	assert(!fake_reset_calls && !writes);
	u=record();
	assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && !u.Durable && u.ConsumeStatus==(ULONG)STATUS_MEDIA_WRITE_PROTECTED);
	assert((NTSTATUS)u.MarkerStatus==STATUS_DATA_ERROR && fake_marker_writes==1);
	stop();

	case_name="marker unreadable: a durable write alone does not rule out a replay";
	start(4,60); fake_marker_present=1; fake_marker_read_status=STATUS_DATA_ERROR; prepare();
	assert(FakeQueuedWorkItems(device)==0);
	fake_marker_read_status=STATUS_SUCCESS; fill();
	consumed();
	only_span_writes(0);
	assert(!fake_reset_calls && !writes && fake_marker_writes==1);
	u=record();
	assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && u.Durable==1 && u.ConsumeStatus==(ULONG)STATUS_DATA_ERROR);
	assert(!u.UndurableAccepted);
	stop();

	case_name="undurable token accepted by the arm";
	start_ex(4,60,POLICY_ACCEPT); fake_marker_write_status=STATUS_ACCESS_DENIED; prepare(); fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked());
	consumed();
	only_span_writes(2);
	u=record();
	assert(u.Stage==GU_UNLOCK_OBSERVED && u.Policy==GU_UNLOCK_ACCEPT_UNDURABLE);
	assert(!u.Durable && u.UndurableAccepted && u.ConsumeStatus==(ULONG)STATUS_SUCCESS);
	assert(u.Ss0After==0x88888888u && u.Observations==3 && u.FinalDifferences==0 && u.CommandFinal==0x404);
	save_record("unlock-undurable-accepted.bin");
	assert(FakeRunWorkItems(device)==1);
	stop();

	case_name="unreadable marker accepted by the arm";
	start_ex(4,60,POLICY_ACCEPT); fake_marker_present=1; fake_marker_read_status=STATUS_DATA_ERROR; prepare();
	fake_marker_read_status=STATUS_SUCCESS; fill();
	assert(gu_sim_unlocked());
	consumed();
	only_span_writes(2);
	u=record(); assert(u.Stage==GU_UNLOCK_OBSERVED && u.Durable==1 && u.UndurableAccepted && !u.ReplayRefused);
	save_record("unlock-durable-override.bin");
	stop();

	/* 22. Replay. The first load's flush failed and its marker was written.
	 *     The crash loses Mode=0 but not the file: the next load finds Mode=4
	 *     and the same arm, and refuses. */
	case_name="the crash lost Mode=0: the next load refuses to repeat";
	start(4,60); prepare(); fill();
	if(!gu_sim_unlocked()) dump();
	assert(gu_sim_unlocked() && fake_marker_present && fake_marker_writes==1 && fake_registry_flush_calls==1);
	assert(FakeRunWorkItems(device)==1 && fake_registry_flush_calls==2);	/* the later flush was refused too */
	stop();
	start_ex(4,60,KEEP_MARKER); prepare();
	assert(fake_marker_reads==1 && !fake_config_writes && fake_marker_present);
	fill();
	consumed();
	only_span_writes(0);
	assert(!fake_reset_calls && !fake_live_buffers && !writes && !dma_hits && fake_marker_writes==0);
	assert(cold().Result==GU_COLD_JOURNAL_FAILED && !(cold().Flags&GU_COLD_ENGINE_RAN));
	u=record();
	assert(u.Stage==GU_UNLOCK_REPLAY_REFUSED && u.ReplayRefused==1 && u.ConsumeStatus==(ULONG)STATUS_RETRY);
	assert(!u.Durable && !u.UndurableAccepted && u.FlushStatus==(ULONG)STATUS_REGISTRY_IO_FAILED);
	assert(u.Observations==0 && u.EngineResult==0 && u.Resets==0);
	assert(has_event(GU_ST_ATTEMPT_REPLAY,STATUS_REGISTRY_IO_FAILED) && !has_event(GU_ST_UNLOCK_HOOK,STATUS_SUCCESS));
	save_record("unlock-replay.bin");
	stop();

	case_name="a foreign marker is not overwritten at boot";
	start(4,60); fake_marker_present=1; memset(fake_marker,0x5a,GU_MARKER_BYTES); prepare(); fill();
	assert(!gu_sim_unlocked());
	consumed();
	only_span_writes(0);
	assert(fake_marker_writes==1 && fake_marker[0]==0x5a);
	u=record(); assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && !u.Durable && !fake_reset_calls);
	stop();
	for(n=0;n<3;n++) {
		case_name="missing or wrong-sized prepared slot refuses the fallback";
		start(4,60);
		if(n==0) fake_marker_present=0; else fake_marker_bytes=n==1 ? 63 : 65;
		prepare(); fill(); consumed(); only_span_writes(0);
		u=record(); assert(u.Stage==GU_UNLOCK_TOKEN_NOT_DURABLE && !u.Durable && !writes && !fake_reset_calls);
		stop();
	}

	/* 23. The hive still refuses later in the boot: that is recorded, and
	 *     the marker remains what makes the attempt once-only. */
	case_name="the hive still refuses later in the boot";
	start(4,60); prepare(); fill();
	assert(gu_sim_unlocked());
	assert(FakeRunWorkItems(device)==1);
	u=record();
	assert(u.LaterFlushStatus==(ULONG)STATUS_REGISTRY_IO_FAILED && u.Durable==1);
	assert(fake_registry_flush_calls==2 && has_event(GU_ST_ATTEMPT_LATER_FLUSH,STATUS_REGISTRY_IO_FAILED));
	stop();

	/* 24. Capability lists that are not well formed. The conventional one
	 *     stops the cold entry before anything. The extended one only costs
	 *     the classification: the image is still taken, the differences are
	 *     recorded with an unknown owner, and nothing is written. */
	for(n=0;n<2;n++) {
		case_name="conventional capability list not well formed";
		start(4,60);
		if(n==0) fake_config[0x41]=0x40; else fake_config[0x41]=0x42;
		prepare(); fill();
		assert(fake_registry_mode==4 && !fake_config_writes && !fake_reset_calls && !fake_marker_writes);
		assert(cold().Result==GU_COLD_CONFIG_FAILED);
		assert(FakeRunWorkItems(device)==1);
		stop();
	}
	for(n=0;n<3;n++) {
		case_name="extended capability list not well formed";
		reset_effect=1;
		start(4,60);
		if(n==0) put32(0x140,(0x100u<<20)|0x18u);		/* a cycle */
		else if(n==1) put32(0x140,(0x104u<<20)|0x18u);	/* a misaligned pointer */
		else put32(0x1a8,0x00001200u);			/* a resizable BAR capability that declares no BAR */
		prepare(); fill();
		if(!gu_sim_unlocked()) dump();
		assert(gu_sim_unlocked());
		consumed();
		only_span_writes(2);
		u=record();
		assert(u.SnapshotStatus==(ULONG)STATUS_SUCCESS && u.FinalDifferences==capability_count() && u.Listed==capability_count());
		for(i=0;i<capability_count();i++) assert(u.Diff[i].Owner==GU_UNLOCK_OWNER_UNKNOWN);
		stop(); reset_effect=0;
	}

	/* 25. The image must be the device's: a type 0 header with the expected
	 *     identity. Otherwise there is no engine. */
	case_name="not a type 0 header";
	start(4,60); put32(0x0c,0x00081000u); prepare(); fill();
	assert(!fake_reset_calls && !writes);
	consumed();
	only_span_writes(2);
	u=record(); token_by_marker(&u);
	assert(u.Stage==GU_UNLOCK_SNAPSHOT && (NTSTATUS)u.SnapshotStatus!=STATUS_SUCCESS && !u.SnapshotBytes);
	stop();

	/* 0.10.3 review regressions, through the production provider's final
	 * comparison. The OS/device model resolves a transient before handoff. */
	case_name="transient difference disappears before the final observation";
	reset_effect=0; start(4,60); prepare(); after_reset=transient_changes;
	fake_on_config_write=transient_clears; fill(); consumed(); only_span_writes(2);
	u=record();
	assert(u.Observations==3 && !u.FailedObservations && !u.FinalDifferences && !u.Listed);
	assert(u.Diff[0].Offset==~0u && !u.HeaderDifferences && !u.CapabilityDifferences && !u.VendorDifferences);
	save_record("unlock-transient-cleared.bin"); stop();
	case_name="transient difference moves before the final observation";
	start(4,60); prepare(); after_reset=transient_changes;
	fake_on_config_write=transient_moves; fill(); consumed(); only_span_writes(2);
	u=record();
	assert(u.FinalDifferences==1 && u.Listed==1 && u.VendorDifferences==1);
	assert(u.Diff[0].Offset==0x204 && u.Diff[0].Before==0 && u.Diff[0].After==0x5678 && u.Diff[1].Offset==~0u);
	save_record("unlock-transient-moved.bin"); stop();
	case_name="only Command loses mastering across reset";
	start(4,60); prepare(); after_reset=master_lost; fill(); consumed();
	u=record();
	assert(!u.FinalDifferences && !u.Listed && !u.FailedObservations);
	assert(u.CommandOriginal==0x404 && u.CommandFinal==0x400);
	save_record("unlock-command-changed.bin"); stop();
	case_name="AER header log and complete VSEC payload are capability space";
	start(4,60); prepare(); after_reset=capability_payload_changes; fill(); consumed(); only_span_writes(2);
	u=record();
	assert(u.Listed==2 && u.FinalDifferences==2 && u.CapabilityDifferences==2 && !u.VendorDifferences);
	assert(u.Diff[0].Offset==0x11c && u.Diff[1].Offset==0x1c8);
	save_record("unlock-capability-payload.bin"); stop();
	case_name="unsupported capability payload remains unknown";
	start(4,60); put32(0x1c0,0x00001234u); prepare(); after_reset=unknown_payload_changes; fill();
	u=record(); assert(u.Listed==1 && !u.CapabilityDifferences && !u.VendorDifferences && u.Diff[0].Owner==GU_UNLOCK_OWNER_UNKNOWN);
	save_record("unlock-unknown-payload.bin"); stop();
	case_name="unsupported optional AER prefix remains unknown";
	start(4,60); put32(0x118,get32(0x118)|0x800u); prepare(); after_reset=prefix_payload_changes; fill();
	u=record(); assert(u.Listed==3 && u.CapabilityDifferences==2 && !u.VendorDifferences);
	assert(u.Diff[2].Offset==0x138 && u.Diff[2].Owner==GU_UNLOCK_OWNER_UNKNOWN); stop();
	for(n=0;n<3;n++) {
		case_name="truncated VSEC or conventional capability remains unknown";
		start(4,60);
		if(n==0) put32(0x1c4,0x004a4e49u); /* VSEC smaller than its headers */
		else if(n==1) put32(0x1c4,0xffca4e49u); /* VSEC exceeds the image */
		else { fake_config[0x59]=0xfc; put32(0xfc,0x0011u); } /* MSI-X crosses 0x100 */
		prepare(); after_reset=unknown_payload_changes; fill();
		u=record();
		if(n==2) {
			/* A malformed conventional chain cannot authorize MSI replay.
			 * Reject before firmware/reset rather than interpreting overlap. */
			assert(u.Stage==GU_UNLOCK_SNAPSHOT && u.SnapshotStatus && !u.SnapshotBytes);
			assert(!fake_reset_calls && !u.Exposed && !u.Listed);
		} else assert(u.Listed==1 && u.Diff[0].Owner==GU_UNLOCK_OWNER_UNKNOWN && !u.VendorDifferences);
		stop();
	}
	puts("PASS: 0.10.3 review regressions: zeroed marker padding on every write, resolved/replaced transient differences, durable replay-risk override decoded, unverified removal and changed Command, complete VSEC/AER bodies and conservative unknown ownership");

	/* 26. Other modes select nothing here. Mode 3 stays what it was in this
	 *     image too: admission only, the engine hook never entered. */
	{
		ULONG inert[]={0,1,2,99,0xffffffffu};
		for(n=0;n<sizeof(inert)/sizeof(inert[0]);n++) {
			case_name="other mode in the unlock image";
			start_ex((int)inert[n],60,0);
			assert(!cb->EvtDevicePrepareHardware);
			WdfObjectDelete(device); gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
		}
		case_name="mode 3 in the unlock image";
		start(3,60);
		/* Mode 3 still needs its durable token: with the laptop's refusing
		 * hive it stops at the journal, which is why mode 4 exists. */
		prepare(); fill();
		assert(cold().Result==GU_COLD_JOURNAL_FAILED && !fake_config_writes && fake_registry_mode==3);
		stop();
		/* With a hive that flushes, it is admission only as before: the
		 * engine hook is never entered. */
		start(3,60); fake_registry_flush_status=STATUS_SUCCESS; prepare(); fill();
		assert(cold().Result==GU_COLD_READY && !(cold().Flags&GU_COLD_ENGINE_RAN));
		assert(fake_reset_calls==0 && !fake_live_buffers && fake_asset_loads==0 && fake_mode_writes==1);
		assert(fake_registry_mode==0 && COMMAND()==0x404 && config_as_left(0x1000));
		only_span_writes(2);
		assert(!fake_marker_writes && fake_marker_reads==0);
		stop();
	}
	/* The first-allocation replay depends only on lines dropped during this
	 * transaction. A ring that overflowed earlier, before GuHalBegin, lost
	 * nothing of this transaction's allocations. */
	{
		static struct gu_hal h;
		unsigned k;
		for(k=0;k<64;k++) GuHalLog(&h,0,"earlier line %03u padding padding padding padding padding padding padding\n",k);
		GuHalBegin(&h);
		h.dma_first_valid=TRUE; h.dma_allocations=2; h.dma_requests=2;
		GuHalEnd(&h);
		assert(!strstr(h.log,"first allocation replay"));
		assert(strstr(h.log,"common buffer trace: allocations=2 requests=2 scope=bounded_tail"));
		/* Lines dropped inside the transaction still bring the replay. */
		GuHalBegin(&h);
		h.dma_first_valid=TRUE; h.dma_allocations=2; h.dma_requests=2;
		for(k=0;k<64;k++) GuHalLog(&h,0,"engine line %03u padding padding padding padding padding padding padding\n",k);
		GuHalEnd(&h);
		assert(strstr(h.log,"common buffer trace: first allocation replay"));
	}
	(void)age; (void)count;
	puts("PASS: single unlock attempt through DriverEntry/owner/provider/HAL/cold entry with the real engine: guarded MSI replay for captured loss and read-only observations otherwise, differences recorded by owner (header, capability, vendor), durable token by hive flush or write-through marker, refusal when neither store accepts it, recorded override, replay refused from the marker, later flush, 256-byte bus, armed reset failure fail-stop, surprise removal, token read-back, arming bounds and policy, record writes failing, deferred rewrite, one attempt per load, no replay");
	return 0;
}
