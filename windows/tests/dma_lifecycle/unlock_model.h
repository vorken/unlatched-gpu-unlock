/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Device and OS model of the unlock-attempt suite. Included by
 * test_unlock_attempt.c; nothing here is part of a driver.
 *
 * The device answers configuration reads from an array and records every
 * configuration write. A reset can be made to change the configuration
 * space. The model's hive refuses to be flushed at the first Fill, as the
 * laptop's does. The token's marker file is memory that survives from one
 * simulated load to the next, as a file survives to the next boot.
 */
#ifndef GU_TEST_UNLOCK_MODEL_H
#define GU_TEST_UNLOCK_MODEL_H
#include "fake_os.h"
#include "../../driver/pnp_txn.h"
#include "../../driver/pnp_unlock.h"
#include "../../driver/pnp_retry.h"
#define POLICY_RETRY 262144u
static struct gu_retry_record retry_seed;
static int retry_seed_valid;
extern u64 fake_boot_estimate_offset;
#include "../../hal.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"
#include <stdio.h>

NTSTATUS DriverEntry(PDRIVER_OBJECT,PUNICODE_STRING);

static const WCHAR target[]=L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static WDFDEVICE device;
static WDF_PNPPOWER_EVENT_CALLBACKS *cb;
static u8 *regs;					/* the model's BAR0 */
static CM_PARTIAL_RESOURCE_DESCRIPTOR memory[2];
static struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } resources;
static unsigned char expected[0x1000];		/* what the OS had programmed */
static unsigned resets_ok,dma_hits,dma_misses,writes;
/* What the simulated reset changes: 0 nothing (the laptop's preserved the
 * header), 1 the capability registers, 2 those and the header. */
static int bar0_dead,reset_effect,msix_enabled,remove_at,break_layout;
static void (*after_reset)(void);
static ULONG expect_age=60;
static const char *case_name;

/* For the bus model's diagnostics. */
const char *fake_unlock_case(void) { return case_name ? case_name : "?"; }
static void put16(ULONG at,u16 v) { memcpy(fake_config+at,&v,2); }
static void put32(ULONG at,u32 v) { memcpy(fake_config+at,&v,4); }
static u16 get16(ULONG at) { u16 v;memcpy(&v,fake_config+at,2);return v; }
static u32 get32(ULONG at) { u32 v;memcpy(&v,fake_config+at,4);return v; }
#define COMMAND() get16(4)

static u32 reg_read(const volatile void *va)
{
	/* BAR0 answers only while the Command register lets it decode. */
	if(!(COMMAND()&2)) return ~0u;
	/* The engine alone reads the layout register; a zero there rejects the
	 * layout before any buffer exists. */
	if(break_layout && (uintptr_t)va-(uintptr_t)regs==0x1183a4) return 0;
	return bar0_dead ? ~0u : gu_sim_readl((const void *)va);
}
static void reg_write(u32 value,volatile void *va)
{
	/* Removal before anything is launched, or at the GSP Falcon start: that
	 * register follows the engine's write barrier, so the owner is armed. */
	if(remove_at==1 || (remove_at==2 && ((uintptr_t)va-(uintptr_t)regs==0x00110100u ||
	                     (uintptr_t)va-(uintptr_t)regs==0x00110130u))) {
		remove_at=0;
		cb->EvtDeviceSurpriseRemoval(device);
	}
	++writes;
	gu_sim_writel(value,(void *)va);
}
/* Only the OS resets the device, never a register the engine writes. The
 * model's FLR is applied when a reset completes, then whatever it changes. */
static void reset_changes(void)
{
	if(reset_effect>=1) {
		/* Capability registers as a reset could clear them. What is
		 * hardware-initialized stays: the MSI-X size, the BAR indexes. */
		put16(0x4a,(u16)(get16(0x4a)&~0xc000u));
		put16(0x60,0); put16(0x68,0); put16(0x80,0); put16(0x88,0);
		put32(0x1a8,get32(0x1a8)&~0x00001f00u); put32(0x1b0,get32(0x1b0)&~0x00001f00u);
		put32(0x144,0); put32(0x168,0); put32(0x16c,0);
		put32(0x108,0); put32(0x10c,0); put32(0x114,0); put32(0x118,0);
	}
	if(reset_effect==2) {
		/* The header as well: what the laptop's reset was seen not to do. */
		put32(0x10,0); put32(0x20,0); put32(0x0c,0); put32(0x3c,get32(0x3c)&~0xffu);
		put16(4,(u16)(COMMAND()&~0x0004u));	/* mastering off; the span's decode bit is left */
	}
	if(after_reset) after_reset();
}
static void on_reset_success(void)
{
	++resets_ok;
	gu_sim_flr(NULL);
	reset_changes();
}
static const u8 *owner_dma(u64 logical,size_t *size)
{
	const void *cpu=FakeBufferAt(device,logical,size);
	if(cpu) ++dma_hits; else ++dma_misses;
	return cpu;
}

/* Header as the laptop answers at its first Fill: bus mastering on, INTx
 * disabled, memory decode off. BAR0 is 32-bit; BAR4 is 64-bit. Then what
 * pci.sys and the firmware program: MSI-X, the PCIe capability, and the
 * extended capabilities AER, LTR, L1 PM substates, Resizable BAR and one
 * vendor-defined capability that ends the list. */
static void model(void)
{
	memset(fake_config,0,sizeof(fake_config));
	put32(0x00,0x249c10deu);
	put16(0x04,0x0404); put16(0x06,0x0010); put32(0x0c,0x00001000u);
	put32(0x10,0xfb000000u); put32(0x20,0xf600000cu); put32(0x24,0x00000000u);
	put32(0x3c,0x00000111u);
	fake_config[0x34]=0x40;
	fake_config[0x40]=0x01; fake_config[0x41]=0x48;		/* PM -> MSI-X */
	put16(0x42,0x0003); put16(0x44,0x0000);			/* PMCSR: D0 */
	fake_config[0x48]=0x11; fake_config[0x49]=0x58;		/* MSI-X -> PCIe */
	put16(0x4a,(u16)(msix_enabled ? 0xc007u : 0x0007u));
	put32(0x4c,0x00002004u); put32(0x50,0x00003004u);
	fake_config[0x58]=0x10; fake_config[0x59]=0x00;		/* PCIe, end of the conventional list */
	put16(0x5a,0x0002); put32(0x5c,1u<<28);			/* function-level reset */
	put16(0x60,0x2810u); put16(0x62,0x0000);			/* DEVCTL / DEVSTA */
	put32(0x64,0x00011c41u);
	put16(0x68,0x0041u); put16(0x6a,0x1001u);			/* LNKCTL: L0s, common clock / LNKSTA */
	put32(0x78,0x00020000u); put16(0x80,0x0028u);		/* DEVCAP2 / DEVCTL2: LTR */
	put16(0x88,0x0042u);					/* LNKCTL2 */
	put32(0x100,(0x140u<<20)|0x0001u);			/* advanced error reporting */
	put32(0x108,0x0000c110u); put32(0x10c,0x00047010u); put32(0x114,0x00002000u);
	put32(0x118,0x00001400u);
	put32(0x140,(0x160u<<20)|0x0018u); put32(0x144,0x1f401f40u);	/* LTR */
	put32(0x160,(0x1a0u<<20)|0x001eu); put32(0x164,0x00000114u);	/* L1 PM substates */
	put32(0x168,0x00082011u); put32(0x16c,0x00403810u);
	put32(0x1a0,(0x1c0u<<20)|0x0015u); put32(0x1a4,0x00000040u);	/* two resizable BARs */
	put32(0x1a8,0x00001240u); put32(0x1b0,0x00000f41u);
	put32(0x1c0,0x0000000bu); put32(0x1c4,0x014a4e49u);		/* VSEC length 0x14, revision 0xa */
	put32(0x1c8,0x13572468u); put32(0x1cc,0x2468ace0u); put32(0x1d0,0x11111111u);
	memcpy(expected,fake_config,sizeof(expected));
}
/* The capability dwords reset_changes clears, in the order the record lists
 * them: by owner, then by offset. With MSI-X disabled its control register
 * has nothing set to lose, so the first entry is missing then. */
static const ULONG capability_changed[]={
	0x048,0x060,0x068,0x080,0x088,				/* MSI-X control, DEVCTL, LNKCTL, DEVCTL2, LNKCTL2 */
	0x108,0x10c,0x114,0x118,					/* AER */
	0x144,0x168,0x16c,						/* LTR, L1 substates */
	0x1a8,0x1b0							/* resizable BAR sizes */
};
#define CAPABILITY_CHANGED (sizeof(capability_changed)/sizeof(capability_changed[0]))
#define MSIIX_FIRST (msix_enabled ? 0u : 1u)
static ULONG capability_count(void) { return (ULONG)CAPABILITY_CHANGED-MSIIX_FIRST; }
static ULONG capability_at(ULONG i) { return capability_changed[i+MSIIX_FIRST]; }
static const ULONG header_changed[]={0x00c,0x010,0x020,0x03c};
#define HEADER_CHANGED (sizeof(header_changed)/sizeof(header_changed[0]))

/* -------------------------------------------------------- records and log */
static struct gu_unlock_status record(void)
{
	struct gu_unlock_status u; ULONG n=sizeof(u);
	assert(FakeRegistryValue(FAKE_STATUS_PATH,L"UnlockRecord",NULL,(char *)&u,&n)==0);
	assert(n==sizeof(u) && u.Magic==GU_UNLOCK_MAGIC && u.Version==GU_UNLOCK_VERSION && u.Bytes==sizeof(u));
	return u;
}
static const struct gu_unlock_diff *diff_at(const struct gu_unlock_status *u,ULONG offset)
{
	unsigned i;
	for(i=0;i<GU_UNLOCK_DIFFS;i++) if(u->Diff[i].Offset==offset) return &u->Diff[i];
	return NULL;
}
static struct gu_cold_status cold(void)
{
	struct gu_cold_status s; ULONG n=sizeof(s);
	assert(FakeRegistryValue(FAKE_STATUS_PATH,L"ColdRecord",NULL,(char *)&s,&n)==0);
	assert(n==sizeof(s) && s.Magic==GU_COLD_MAGIC); return s;
}
static ULONG status_value(const WCHAR *name)
{
	ULONG n=0;
	assert(FakeRegistryValue(FAKE_STATUS_PATH,name,&n,NULL,NULL)==0);
	return n;
}
static struct gu_startup_record startup(void)
{
	struct gu_startup_record s; ULONG n=sizeof(s);
	assert(FakeRegistryValue(FAKE_PARAMETERS_PATH,L"StartupLatest",NULL,(char *)&s,&n)==0 && n==sizeof(s));
	assert(s.Magic==GU_STARTUP_MAGIC && s.Version==1 && s.Bytes==sizeof(s)); return s;
}
static ULONG count_events(ULONG code)
{
	struct gu_startup_record s=startup(); unsigned i; ULONG count=0;
	for(i=0;i<s.Count;i++) if(s.Events[i].Code==code) ++count;
	return count;
}
static int has_event(ULONG code,NTSTATUS status)
{
	struct gu_startup_record s=startup(); unsigned i;
	for(i=0;i<s.Count;i++) if(s.Events[i].Code==code && s.Events[i].Status==(ULONG)status) return 1;
	return s.Latest.Code==code && s.Latest.Status==(ULONG)status;
}
/* Every configuration write of an attempt is the cold span's own: the
 * Command word, opened for the span and returned afterwards. Nothing else. */
static void only_span_writes(ULONG count)
{
	ULONG i;
	if(fake_config_log_count!=count)
		fprintf(stderr,"'%s': %lu configuration writes, expected %lu\n",case_name,(unsigned long)fake_config_log_count,(unsigned long)count);
	assert(fake_config_log_count==count && count<=2);
	for(i=0;i<count;i++) {
		const struct fake_config_write *w=&fake_config_log[i];
		/* The span opens the decode and returns it: nothing else. */
		int span=(w->Offset==4 && w->Length==2 && (i==0 ? (w->Value&2) : !(w->Value&2)));
		if(!span)
			fprintf(stderr,"'%s': write %lu is %#x <- %#x (%lu bytes), not the span's Command word\n",case_name,
				(unsigned long)i,(unsigned)w->Offset,(unsigned)w->Value,(unsigned long)w->Length);
		assert(span);
	}
}
static int config_as_left(ULONG bytes)
{
	return memcmp(fake_config,expected,bytes)==0;
}
static void consumed(void)
{
	assert(fake_registry_mode==0 && fake_mode_writes==1);
}
static void dump(void)
{
	char log[GU_TXN_LOG_BYTES]; ULONG length=sizeof(log);
	fputs(fake_dbglog,stderr);
	if(FakeRegistryValue(FAKE_STATUS_PATH,L"Log",NULL,log,&length)==0) { fputs("--- record:\n",stderr); fputs(log,stderr); }
	fflush(stderr);
}
/* Fixtures for the offline decoders. */
static void save_record(const char *name)
{
	struct gu_unlock_status u=record(); FILE *f=fopen(name,"wb");
	assert(f && fwrite(&u,sizeof(u),1,f)==1 && fclose(f)==0);
}
static void save_startup(const char *name)
{
	struct gu_startup_record s=startup(); FILE *f=fopen(name,"wb");
	assert(f && fwrite(&s,sizeof(s),1,f)==1 && fclose(f)==0);
}

/* ---------------------------------------------------------- a driver load */
/* Flags placed before the image reads them: 1 no arm time, 2 no identity,
 * 4 the arm time value absent, 8 trace writes failing, 16 keep the marker
 * file of the previous load, 32 the arm accepts an undurable token, 64 an
 * unknown policy value. */
#define KEEP_MARKER 16u
#define POLICY_ACCEPT 32u
#define POLICY_INVALID 64u
#define POLICY_AUTO 128u
#define AUTO_NO_DURABLE 256u
#define AUTO_DISABLED 512u
#define AUTO_FAIL_OPEN 1024u
#define AUTO_LATE_ENTRY 2048u
#define AUTO_BAD_ENABLE 4096u
#define AUTO_UNREADABLE_MARKER 8192u
#define AUTO_DIRTY_BOOT 16384u
#define AUTO_MISSING_SHUTDOWN 32768u
#define AUTO_FUTURE_SHUTDOWN 65536u
#define AUTO_ZERO_SHUTDOWN 131072u
static void start_ex(int mode,LONGLONG age,ULONG flags)
{
	u64 now=134000000000000000ull+(u64)fake_boot_id*1000000000ull+10000000ull;
	u64 arm=age>=0 ? now-(u64)age*10000000ull : now+(u64)(-age)*10000000ull;
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs && !fake_os_allocs && !fake_pool_live);
	assert(fake_bar0_maps==fake_bar0_unmaps);
	fake_boot_estimate_offset=0;
	fake_registry_mode=mode; fake_now_filetime=now; fake_arm_lo=(ULONG)arm; fake_arm_hi=(ULONG)(arm>>32);
	fake_config_return_override_offset=-1; fake_config_return_override_length=0;
	fake_attempt_lo=0x13572468u; fake_attempt_hi=0x8642ace0u;
	fake_attempt_policy=flags&POLICY_AUTO ? GU_UNLOCK_NEXT_BOOT : (flags&POLICY_ACCEPT ? GU_UNLOCK_ACCEPT_UNDURABLE : 3);
	fake_auto_enabled=flags&AUTO_BAD_ENABLE ? 2 : !(flags&AUTO_DISABLED);
    fake_shutdown_time=now-15000000ull; fake_shutdown_status=STATUS_SUCCESS; fake_shutdown_reads=0;
    if(flags&AUTO_DIRTY_BOOT) fake_shutdown_time=arm;
    if(flags&AUTO_MISSING_SHUTDOWN) fake_shutdown_status=STATUS_OBJECT_NAME_NOT_FOUND;
    if(flags&AUTO_FUTURE_SHUTDOWN) fake_shutdown_time=now+10000000ull;
    if(flags&AUTO_ZERO_SHUTDOWN) fake_shutdown_time=0;
	fake_attempt_policy_missing=!(flags&(POLICY_ACCEPT|POLICY_INVALID|POLICY_AUTO));
	fake_mode_open_fail=fake_mode_write_fail=fake_mode_readback_bad=0; fake_mode_reads=fake_mode_writes=0;
	fake_trace_write_fail=(flags&8) ? 1 : 0; fake_trace_fail_event=0; fake_trace_on_write=NULL; fake_registry_fail=0;
	fake_unlock_write_fail=0; fake_unlock_writes=0; fake_fail_work_item=0;
	fake_before_handoff_write=NULL; fake_handoff_writes=0;
	fake_teardown_writes=0;
	fake_registry_flush_fail=0; fake_registry_flush_calls=0; fake_registry_flush_status=STATUS_REGISTRY_IO_FAILED;
	fake_sequence_write_fail=0; fake_trial_missing=0; fake_context_fail_name=NULL;
	fake_fail_lock=fake_fail_memory=fake_fail_device_create=0; fake_property_fail=-1;
	fake_assets_available=1; fake_bus_available=1; fake_bar0_available=1; fake_os_alloc_fail_after=-1;
	fake_config_space=0x1000; fake_config_long_fail=0; fake_config_short_at=-1; fake_config_write_fail_mask=0;
	fake_on_config_write=NULL; fake_config_log_count=0; fake_config_writes=0; fake_config_reads=0;
	fake_marker_corrupt=0; fake_marker_write_status=fake_marker_read_status=STATUS_SUCCESS;
	fake_marker_writes=0; fake_marker_reads=0;
	if(flags&1) fake_arm_lo=fake_arm_hi=0;
	if(flags&2) fake_attempt_lo=fake_attempt_hi=0;
	fake_attempt_missing=(flags&4) ? 4 : 0;
	if(!(flags&KEEP_MARKER)) {
		/* What Arm durably prepared before this simulated driver load. */
		memset(fake_marker,0,GU_MARKER_BYTES);
		snprintf(fake_marker,GU_MARKER_BYTES,"gpuunlock prepared %08x%08x%08x%08x",
			(unsigned)fake_attempt_hi,(unsigned)fake_attempt_lo,(unsigned)fake_arm_hi,(unsigned)fake_arm_lo);
		fake_marker_present=1; fake_marker_bytes=GU_MARKER_BYTES;
	}
	if(flags&AUTO_NO_DURABLE) { fake_registry_flush_fail=1; fake_marker_write_status=STATUS_NOT_SUPPORTED; }
	if(flags&AUTO_UNREADABLE_MARKER) fake_marker_read_status=STATUS_ACCESS_DENIED;
	if(flags&AUTO_FAIL_OPEN) fake_mode_open_fail=1;
	if(flags&AUTO_LATE_ENTRY) fake_now_filetime+=180ull*10000000ull;
	fake_retry_write_fail=fake_retry_read_bad=0;
    memset(fake_retry_committed,0,sizeof(fake_retry_committed));
    if(flags&POLICY_RETRY) {
        if(!retry_seed_valid) {
            memset(&retry_seed,0,sizeof(retry_seed));retry_seed.Magic=GU_RETRY_MAGIC;
            retry_seed.Version=1;retry_seed.Bytes=64;retry_seed.Max=5;
            retry_seed.SessionLo=fake_attempt_lo;retry_seed.SessionHi=fake_attempt_hi;
            retry_seed.ArmLo=fake_arm_lo;retry_seed.ArmHi=fake_arm_hi;
            retry_seed.Checksum=GuRetryChecksum(&retry_seed);retry_seed_valid=1;
        }
        fake_attempt_policy=GU_UNLOCK_BOOT_RETRY;fake_attempt_policy_missing=0;
        fake_attempt_lo=retry_seed.SessionLo;fake_attempt_hi=retry_seed.SessionHi;
        fake_arm_lo=retry_seed.ArmLo;fake_arm_hi=retry_seed.ArmHi;
        FakeRegistrySetBytes(FAKE_PARAMETERS_PATH,L"BootRetryJournal",REG_BINARY,&retry_seed,sizeof(retry_seed));
    }
    assert(DriverEntry(NULL,NULL)==0);
	gu_sim_init(); regs=gu_sim_iomap(NULL,0,0); gu_sim_set_dma_lookup(owner_dma);
	fake_on_reset_success=on_reset_success; fake_reg_read=reg_read; fake_reg_write=reg_write;
	model();
	memset(memory,0,sizeof(memory)); memory[0].Type=memory[1].Type=CmResourceTypeMemory;
	memory[0].u.Memory.Start.QuadPart=0xfb000000; memory[0].u.Memory.Length=0x900000;
	memory[1].u.Memory.Start.QuadPart=0xf6000000; memory[1].u.Memory.Length=0x10000;
	resources.items=memory; resources.count=2;
	fake_bar0_physical=memory[0].u.Memory.Start; fake_bar0_virtual=regs;
	resets_ok=0; dma_hits=0; dma_misses=0; writes=0; bar0_dead=0; after_reset=NULL; remove_at=0; break_layout=0;
	fake_reset_calls=0; fake_reset_mode=1; fake_next_logical=0x12000000;
	fake_logical_stride=0; fake_peak_buffers=0;	/* contiguous logical addresses, as common buffers are */
	fake_clock_us=0; fake_clock_jump_us=0; fake_delay_total=0; fake_delay_calls=0;
	fake_dbglog[0]=0; fake_dbg_capture=0; fake_bar0_maps=0; fake_bar0_unmaps=0; fake_asset_loads=0;
	device=FakeDevice(1,0,target);
	assert(FakeAddDevice(device)==0); cb=FakePnpCallbacks(device);
}
static void start(int mode,LONGLONG age) { start_ex(mode,age,0); }
static void prepare(void)
{ assert(cb->EvtDevicePrepareHardware(device,(WDFCMRESLIST)&resources,(WDFCMRESLIST)&resources)==0); }
static void fill(void) { assert(cb->EvtDeviceD0Entry(device,4)==0); assert(FakeFill(device)==0); }
static void stop(void)
{
	assert(cb->EvtDeviceD0Exit(device,3)==0);
	assert(cb->EvtDeviceReleaseHardware(device,NULL)==0);
	WdfObjectDelete(device);
	/* Nothing of ours outlives the device: no mapping, adapter, interface,
	 * BAR0 mapping, firmware buffer or OS allocation. */
	assert(!fake_live_adapters && !fake_live_buffers && !fake_interface_refs);
	assert(fake_os_allocs==0 && fake_pool_live==0 && fake_bar0_maps==fake_bar0_unmaps);
	gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
}
/* A halted machine keeps everything; the counters are reset for the next case. */
static void halted(int reason)
{
	assert(fake_fatal_reason==reason && fake_fatal_armed_buffers==fake_live_buffers && fake_live_buffers>0);
	FakeCrashDiscard(device);
	assert(!fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
	gu_sim_set_dma_lookup(NULL); gu_sim_shutdown();
	fake_os_allocs=0; fake_pool_live=0; fake_bar0_maps=fake_bar0_unmaps=0;
}
static void fwsec_fails(void) { gu_sim_writel(0x00010000u,regs+(0x1400+0x0e*4)); }
static void image_unreadable(void) { fake_config_long_fail=1; }
static void vendor_changes(void)
{
	ULONG at;
	/* Sixty-four dwords outside the header and every capability. */
	for(at=0x200;at<0x300;at+=4) put32(at,0x12345678u+at);
}

/* ------------------------------------------------------ what records say */
/* The token in the laptop's model: the hive refuses the flush, the marker
 * file is written through and read back. */
static void token_by_marker(const struct gu_unlock_status *u)
{
	assert(u->Policy==GU_UNLOCK_REQUIRE_DURABLE);
	assert(u->ConsumeStatus==(ULONG)STATUS_SUCCESS && u->ReadbackStatus==(ULONG)STATUS_SUCCESS && u->Readback==0);
	assert(u->FlushStatus==(ULONG)STATUS_REGISTRY_IO_FAILED && u->MarkerStatus==(ULONG)STATUS_SUCCESS);
	assert(u->Durable==1 && !u->UndurableAccepted && !u->ReplayRefused);
	assert(fake_marker_present && fake_marker_writes==1 && fake_marker[0]=='g');
	assert(fake_registry_flush_calls>=1);
}
/* What the record says after an attempt that reached the engine on a ready
 * entry and unlocked the card, with a token made durable by the marker. */
static void unlocked_record(const struct gu_unlock_status *u)
{
	assert(u->Stage==GU_UNLOCK_OBSERVED && u->AttemptLo==0x13572468u && u->AttemptHi==0x8642ace0u && u->ArmAgeSeconds==expect_age);
	token_by_marker(u);
	assert(u->SnapshotStatus==(ULONG)STATUS_SUCCESS && u->SnapshotBytes==fake_config_space);
	assert(u->Ss0Before==0x40171022u && u->Ss1Before==2);
	assert(u->Ss0After==0x88888888u && u->Ss1After==8 && u->PlmAfter==~0u && u->Wpr2HiAfter==0);
	assert(u->EngineResult==0 && u->EngineHi==0);
	assert(u->Cancelled==0 && u->Aborted==0 && u->Retained==0 && u->Exposed==1 && u->ResetFailures==0);
	assert(u->Observations==3 && u->FailedObservations==0);	/* after the reset, at the end of the hook, in End */
	assert(strstr(u->Log,"PCIe FLR returned: result=0") && strstr(u->Log,"pre-FLR selectors: ss0=0x88888888 expected=0x88888888 ss1=0x8"));
}
static void unlocked_status(void)
{
	assert(status_value(L"Stage")==GU_TXN_ENGINE_COMPLETE && status_value(L"Mode")==4);
	assert(status_value(L"EngineResult")==0 && status_value(L"Unlocked")==1);
	assert(status_value(L"Entry")==GU_PNP_ENTRY_COLD_PROVIDER && (NTSTATUS)status_value(L"EntryReset")==STATUS_NOT_SUPPORTED);
	assert(status_value(L"Cancelled")==0 && status_value(L"Aborted")==0 && status_value(L"Exposed")==1 && status_value(L"ResetFailures")==0);
}
static void ready_span(void)
{
	struct gu_cold_status c=cold();
	assert(c.Result==GU_COLD_READY && c.OriginalCommand==0x404 && c.EnabledCommand==0x406 && c.RestoredCommand==0x404);
	assert(c.Flags==(GU_COLD_STARTED|GU_COLD_FINISHED|GU_COLD_ORIGINAL_VALID|GU_COLD_ENABLE_ATTEMPTED|
	                  GU_COLD_ENABLE_VERIFIED|GU_COLD_RESTORE_ATTEMPTED|GU_COLD_RESTORE_VERIFIED|
	                  GU_COLD_ENTRY_READY|GU_COLD_ENGINE_RAN));
}
/* The start returns, then the deferred rewrite runs: later in the boot the
 * hive accepts the token's flush. It is queued once and works once run. */
static void rewrite_queued(void)
{
	ULONG before=(ULONG)fake_unlock_writes;
	assert(FakeQueuedWorkItems(device)==1);
	fake_registry_flush_status=STATUS_SUCCESS;
	assert(FakeRunWorkItems(device)==1 && FakeQueuedWorkItems(device)==0 && (ULONG)fake_unlock_writes==before+1);
	assert(record().LaterFlushStatus==(ULONG)STATUS_SUCCESS && has_event(GU_ST_ATTEMPT_LATER_FLUSH,STATUS_SUCCESS));
}
/* A later D0 entry or Fill neither repeats the engine nor touches the device. */
static void no_replay(void)
{
	ULONG before=fake_config_log_count; int resets=fake_reset_calls;
	assert(cb->EvtDeviceD0Exit(device,3)==0);
	fill();
	assert(fake_reset_calls==resets && fake_config_log_count==before && !fake_live_buffers && fake_mode_writes==1);
}
#endif
