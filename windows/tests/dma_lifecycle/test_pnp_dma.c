/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "../../driver/pnp_dma.h"
#include <stdio.h>

static const WCHAR target[]=L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static WDFDEVICE new_device(void) {
	WDFDEVICE d=FakeDevice(1,0,target); assert(GuPnpDmaInitialize(d)==0); return d;
}
static void start(WDFDEVICE d) {
	assert(GuDmaPrepareHardware(d,NULL,NULL)==0); assert(FakeFill(d)==0);
}
static void stop(WDFDEVICE d) {
	assert(FakeFlush(d)==0); assert(GuDmaD0Exit(d,3)==0); assert(GuDmaReleaseHardware(d,NULL)==0);
}
/* No answer set: the plain model decides. */
static void no_answers(void) { int k,r; for(k=0;k<3;k++) for(r=0;r<3;r++) FakeAnswer(k,r,0,0); }
static uint64_t audit_address;
static NTSTATUS audit_answer(WDFDMAENABLER e,size_t length,WDF_COMMON_BUFFER_CONFIG *config,uint64_t *address)
{
	(void)e; (void)length; (void)config; *address=audit_address; return STATUS_SUCCESS;
}
int main(void) {
	WDFDEVICE a=new_device(), b=new_device(), wrong;
	struct gu_owner_token old, fresh, other, extra;
	uint64_t address, address2;
	unsigned char v=0x55, read=0xa5;
	unsigned i, n;
	/* No allocation before prepare or before the DMA power callback. */
	assert(GuPnpDmaInitialize(a)==STATUS_INVALID_DEVICE_STATE);
	assert(GuPnpDmaAllocate(a,4096,&old,&address)==GU_OWNER_OFFLINE);
	assert(GuDmaPrepareHardware(a,NULL,NULL)==0);
	assert(GuPnpDmaAllocate(a,4096,&old,&address)==GU_OWNER_OFFLINE);
	assert(FakeFill(a)==0);
	assert(GuPnpDmaAllocate(a,4096,&old,&address)==0 && address==0x12000000);
	assert(GuDmaPrepareHardware(a,NULL,NULL)==STATUS_INVALID_DEVICE_STATE);
	assert(GuPnpDmaCopy(a,old,4095,&read,1,0)==0 && read==0);
	assert(GuPnpDmaCopy(a,old,4095,&v,1,1)==0);
	assert(GuPnpDmaCopy(a,old,4095,&read,1,0)==0 && read==v);
	assert(GuPnpDmaCopy(a,old,UINT32_MAX,&v,2,1)==GU_OWNER_INVALID);
	assert(GuPnpDmaCopy(a,old,4096,&v,1,1)==GU_OWNER_INVALID);
	/* Per-device ownership: an identical epoch/serial is insufficient. */
	start(b);
	assert(GuPnpDmaAllocate(b,4096,&other,&address2)==0);
	assert(GuPnpDmaCopy(b,old,0,&read,1,0)==GU_OWNER_STALE);
	assert(GuPnpDmaFree(a,other)==GU_OWNER_STALE);
	/* Sleep flush invalidates handles without resetting the whole context. */
	assert(FakeFlush(a)==0);
	assert(GuPnpDmaFree(a,old)==GU_OWNER_STALE);
	assert(GuPnpDmaAllocate(a,4096,&fresh,&address)==GU_OWNER_OFFLINE);
	assert(FakeFill(a)==0);
	assert(GuPnpDmaAllocate(a,4096,&fresh,&address)==0);
	assert(fresh.epoch!=old.epoch && fresh.serial!=old.serial);
	assert(GuPnpDmaCopy(a,old,0,&read,1,0)==GU_OWNER_STALE);
	/* PnP release also drains if no power flush was delivered (failed start). */
	assert(GuDmaReleaseHardware(a,NULL)==0);
	assert(!FakeEnabler(a) && fake_live_adapters==3 && fake_live_buffers==1);
	assert(GuDmaReleaseHardware(a,NULL)==0);
	start(a);
	assert(GuPnpDmaFree(a,fresh)==GU_OWNER_STALE);
	assert(GuPnpDmaAllocate(a,4096,&fresh,&address)==0);
	/* Allocation failure and invalid bus addresses leave no live mapping. */
	fake_fail_buffer=1;
	assert(GuPnpDmaAllocate(a,4096,&extra,&address)==GU_OWNER_NOMEM);
	assert(!extra.serial && !address);
	fake_fail_buffer=0;
	fake_next_logical=0xfffff000ULL;
	assert(GuPnpDmaAllocate(a,8192,&extra,&address)==GU_OWNER_ADDRESS);
	fake_next_logical=0x14000001;
	assert(GuPnpDmaAllocate(a,4096,&extra,&address)==GU_OWNER_ADDRESS);
	fake_next_logical=0x15000000;
	/* Capacity failure must not evict an existing allocation. */
	for(i=1;i<4;++i) assert(GuPnpDmaAllocate(a,4096,&extra,&address)==0);
	assert(GuPnpDmaAllocate(a,4096,&extra,&address)==GU_OWNER_NOMEM);
	assert(GuPnpDmaCopy(a,fresh,0,&read,1,0)==0);
	GuDmaSurpriseRemoval(a);
	assert(GuPnpDmaFree(a,fresh)==GU_OWNER_STALE);
	assert(FakeFill(a)==STATUS_INVALID_DEVICE_STATE);
	assert(GuDmaReleaseHardware(a,NULL)==0);
	assert(GuDmaPrepareHardware(a,NULL,NULL)==STATUS_INVALID_DEVICE_STATE);
	WdfObjectDelete(a);
	stop(b); WdfObjectDelete(b);
	/* A failed prepare can be released and retried without stale adapters. */
	a=new_device(); fake_fail_adapter=1;
	assert(GuDmaPrepareHardware(a,NULL,NULL)==STATUS_NOT_SUPPORTED);
	assert(!FakeEnabler(a));
	assert(GuDmaReleaseHardware(a,NULL)==0);
	fake_fail_adapter=0; start(a); stop(a); WdfObjectDelete(a);
	/* Wrong GPU and wrong BDF are rejected before any DMA adapter is created. */
	wrong=FakeDevice(1,0,L"PCI\\VEN_1002&DEV_1638");
	assert(GuPnpDmaInitialize(wrong)==0);
	assert(GuDmaPrepareHardware(wrong,NULL,NULL)==STATUS_NOT_SUPPORTED);
	assert(!FakeEnabler(wrong)); WdfObjectDelete(wrong);
	wrong=FakeDevice(2,0,target); assert(GuPnpDmaInitialize(wrong)==0);
	assert(GuDmaPrepareHardware(wrong,NULL,NULL)==STATUS_NOT_SUPPORTED);
	WdfObjectDelete(wrong);
	assert(!fake_live_buffers && !fake_live_adapters);
	/* The WDF status is diagnostic, independent of the owner's return code.
	 * No-WDF admission failures must never reuse an earlier allocation result.
	 * On the laptop the framework's feature for an address range is off: it
	 * refuses such a request itself, with STATUS_INFO_LENGTH_MISMATCH, and no
	 * bus driver is asked. */
	{
		struct gu_pnp_allocation_detail detail;
		struct gu_pnp_mapping mapping;
		NTSTATUS errors[]={(NTSTATUS)0xc000000du,(NTSTATUS)0xc000009au}, ranged;
		int on;
		for(on=0;on<2;on++) {
			fake_kmdf_bounds=on;
			a=new_device(); start(a);
			ranged=on ? errors[0] : STATUS_INFO_LENGTH_MISMATCH;
			for(i=0;i<sizeof(errors)/sizeof(errors[0]);i++) {
				if(on) ranged=errors[i];
				fake_common_buffer_status=errors[i];
				assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_NOMEM);
				assert(!mapping.cpu && !mapping.logical && !mapping.length && !extra.serial);
				assert(detail.Attempted && detail.Status==ranged && detail.Length==61440);
				assert(detail.Alignment==4095 && detail.Tries==GU_DMA_REQUESTS && detail.Selected==GU_DMA_REQUESTS);
				for(n=0;n<3;n++) assert(detail.Tried[n].Status==errors[i] && detail.Tried[n].Logical==GU_DMA_UNUSABLE);
				for(n=3;n<GU_DMA_REQUESTS;n++) assert(detail.Tried[n].Status==ranged && detail.Tried[n].Logical==GU_DMA_UNUSABLE);
				assert(!detail.Unusable && !fake_live_buffers);
				assert(!detail.EnablerStatus[0] && !detail.EnablerStatus[1] && !detail.EnablerStatus[2]);
			}
			/* Every plain request is answered, each time with an address the
			 * engine cannot use: an address failure, not a refusal, and nothing
			 * is left behind. With the feature off, the ranges are refused;
			 * with it on, every request answers and none is refused. */
			fake_common_buffer_status=0; fake_next_logical=0x19000001; ranged=on ? 0 : STATUS_INFO_LENGTH_MISMATCH;
			assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_ADDRESS);
			assert(detail.Attempted && detail.Status==ranged && detail.Tries==GU_DMA_REQUESTS && detail.Selected==GU_DMA_REQUESTS);
			assert(detail.Unusable==(on ? GU_DMA_REQUESTS : 3) && !fake_live_buffers);
			for(n=0;n<(on ? GU_DMA_REQUESTS : 3);n++) assert(detail.Tried[n].Status==0 && (detail.Tried[n].Logical&4095)==1);
			assert(GuPnpDmaMapEx(a,0,&extra,&mapping,&detail)==GU_OWNER_INVALID);
			assert(!detail.Attempted && detail.Status==STATUS_NOT_SUPPORTED && !detail.Length && !detail.Maximum);
			for(n=0;n<GU_DMA_REQUESTS;n++) assert(detail.Tried[n].Status==GU_DMA_UNTRIED);
			assert(GuPnpDmaMapEx(a,60416,&extra,NULL,&detail)==GU_OWNER_INVALID);
			assert(!detail.Attempted && detail.Status==STATUS_NOT_SUPPORTED);
			stop(a);
			assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_OFFLINE);
			assert(!detail.Attempted && detail.Status==STATUS_NOT_SUPPORTED && !detail.Length);
			WdfObjectDelete(a);
			assert(!fake_live_buffers && !fake_live_adapters);
		}
		fake_kmdf_bounds=0; fake_common_buffer_status=0; no_answers();
		a=new_device(); start(a);
		/* The first request is the reference port's exact one, and it is
		 * enough when it answers: one request, the first of the start. */
		fake_next_logical=0x19000000;
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_OK);
		assert(detail.Attempted && detail.Status==0 && detail.Length==mapping.length && mapping.length==61440);
		assert(detail.Tries==1 && detail.Request==0 && detail.Selected==0 && detail.First==1);
		assert(mapping.logical==0x19000000 && detail.Minimum==0 && detail.Maximum==0);
		assert(detail.Tried[1].Status==GU_DMA_UNTRIED);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK);
		stop(a); WdfObjectDelete(a);
		puts("PASS: WDF common-buffer allocation diagnostics preserve exact NTSTATUS and parameters, list every request, distinguish address rejection and clear stale status on owner refusal");
	}
	/* How one buffer is asked for when the framework refuses a request: the
	 * other requests, in order, until one answers inside the engine's 4 GiB.
	 * From then on that request is asked first. As on the laptop, the
	 * framework's feature for an address range is off unless a case says so. */
	{
		struct gu_pnp_allocation_detail detail;
		struct gu_pnp_mapping mapping;
		struct gu_owner_token keep;
		NTSTATUS refused=(NTSTATUS)0xc000009au;
		int k,r;
		/* 1. The laptop's likely story: the reference port's request is
		 *    refused; the device's own enabler answers. */
		a=new_device(); start(a);
		FakeAnswer(2,2,refused,0); fake_next_logical=0x1b000000;
		assert(GuPnpDmaMapEx(a,60416,&keep,&mapping,&detail)==GU_OWNER_OK);
		assert(mapping.logical==0x1b000000 && mapping.length==61440 && fake_live_buffers==1);
		assert(detail.Tries==2 && detail.Request==1 && detail.Selected==1 && detail.First==1 && detail.Status==0);
		assert(detail.Minimum==0 && detail.Maximum==0 && !detail.Unusable);
		assert(detail.Tried[0].Status==refused && detail.Tried[0].Logical==GU_DMA_UNUSABLE);
		assert(detail.Tried[1].Status==0 && detail.Tried[1].Logical==0x1b000000);
		for(n=2;n<GU_DMA_REQUESTS;n++) assert(detail.Tried[n].Status==GU_DMA_UNTRIED);
		/* The simulated device finds the buffer under the device's own enabler. */
		assert(FakeBufferAt(a,0x1b000000+60000,NULL) && !FakeBufferAt(a,0x1b000000+61440,NULL));
		assert(GuPnpDmaMapEx(a,4096,&extra,&mapping,&detail)==GU_OWNER_OK);
		assert(detail.Tries==1 && detail.Request==1 && detail.Selected==1 && !detail.First && !detail.Unusable);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK && GuPnpDmaFree(a,keep)==GU_OWNER_OK && !fake_live_buffers);
		stop(a); no_answers();
		/* 2. An answer above 4 GiB is not used: the buffer goes back at once
		 *    and the next request is made. */
		a=new_device(); start(a);
		FakeAnswer(2,2,STATUS_SUCCESS,0x123456000ULL); FakeAnswer(0,2,refused,0); fake_next_logical=0x1c000000;
		assert(GuPnpDmaMapEx(a,8192,&keep,&mapping,&detail)==GU_OWNER_OK);
		assert(mapping.logical==0x1c000000 && mapping.length==8192 && fake_live_buffers==1);
		assert(detail.Tries==3 && detail.Selected==2 && detail.Unusable==1);
		assert(detail.Tried[0].Status==0 && detail.Tried[0].Logical==0x123456000ULL);
		assert(GuPnpDmaFree(a,keep)==GU_OWNER_OK && !fake_live_buffers);
		stop(a); no_answers();
		/* 3. The port's defaults do not answer, the device's own enabler does. */
		a=new_device(); start(a);
		FakeAnswer(2,2,refused,0); fake_next_logical=0x1d000000;
		assert(GuPnpDmaMapEx(a,60416,&keep,&mapping,&detail)==GU_OWNER_OK);
		assert(detail.Tries==2 && detail.Selected==1 && mapping.logical==0x1d000000 && fake_live_buffers==1);
		assert(GuPnpDmaMapEx(a,4096,&extra,&mapping,&detail)==GU_OWNER_OK);
		assert(detail.Tries==1 && detail.Request==1 && detail.Selected==1);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK && GuPnpDmaFree(a,keep)==GU_OWNER_OK);
		stop(a); no_answers();
		/* 4. Where the framework's feature for ranges is on, a range can
		 *    answer when the plain calls do not. */
		a=new_device(); start(a);
		fake_kmdf_bounds=1;
		for(k=0;k<3;k++) FakeAnswer(k,2,refused,0);
		fake_next_logical=0x1e000000;
		assert(GuPnpDmaMapEx(a,60416,&keep,&mapping,&detail)==GU_OWNER_OK);
		assert(detail.Tries==4 && detail.Selected==3 && detail.Request==3 && mapping.logical==0x1e000000);
		assert(detail.Minimum==0x1000 && detail.Maximum==0xffffffffULL);
		for(n=0;n<3;n++) assert(detail.Tried[n].Status==refused);
		assert(detail.Tried[3].Status==0 && detail.Tried[4].Status==GU_DMA_UNTRIED);
		assert(GuPnpDmaMapEx(a,4096,&extra,&mapping,&detail)==GU_OWNER_OK && detail.Tries==1 && detail.Request==3);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK && GuPnpDmaFree(a,keep)==GU_OWNER_OK);
		stop(a); fake_kmdf_bounds=0; no_answers();
		/* 5. The laptop's worst case: no plain call answers, and the framework
		 *    refuses the ranges itself. Every request is recorded. */
		a=new_device(); start(a);
		for(k=0;k<3;k++) FakeAnswer(k,2,refused,0);
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_NOMEM);
		assert(detail.Tries==GU_DMA_REQUESTS && detail.Selected==GU_DMA_REQUESTS && !detail.Unusable);
		assert(detail.Status==STATUS_INFO_LENGTH_MISMATCH && !fake_live_buffers);
		for(n=0;n<3;n++) assert(detail.Tried[n].Status==refused);
		for(n=3;n<GU_DMA_REQUESTS;n++) assert(detail.Tried[n].Status==STATUS_INFO_LENGTH_MISMATCH && detail.Tried[n].Logical==GU_DMA_UNUSABLE);
		/* 6. Everything answers above 4 GiB (the feature on). */
		fake_kmdf_bounds=1;
		for(k=0;k<3;k++) for(r=0;r<3;r++) FakeAnswer(k,r,STATUS_SUCCESS,0x100000000ULL+0x1000*(k*3+r));
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_ADDRESS);
		assert(detail.Status==0 && detail.Tries==GU_DMA_REQUESTS && detail.Unusable==GU_DMA_REQUESTS && !fake_live_buffers);
		assert(detail.Tried[5].Logical==0x100000000ULL+0x3000);
		stop(a); fake_kmdf_bounds=0; no_answers();
		/* 7. Without the other two enablers, only the device's own requests
		 *    exist: its plain call and its range. */
		a=new_device(); fake_fail_enabler_after=1; start(a); fake_fail_enabler_after=0;
		assert(fake_live_adapters==1);
		for(k=0;k<3;k++) FakeAnswer(k,2,refused,0);
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_NOMEM);
		assert(detail.Tries==2 && !detail.EnablerStatus[0]);
		assert(detail.EnablerStatus[1]==STATUS_INSUFFICIENT_RESOURCES && detail.EnablerStatus[2]==STATUS_INSUFFICIENT_RESOURCES);
		assert(detail.Tried[1].Status==refused && detail.Tried[4].Status==STATUS_INFO_LENGTH_MISMATCH);
		for(n=0;n<GU_DMA_REQUESTS;n++) if(n!=1 && n!=4) assert(detail.Tried[n].Status==GU_DMA_UNTRIED);
		no_answers(); fake_next_logical=0x1f000000;
		assert(GuPnpDmaMapEx(a,4096,&extra,&mapping,&detail)==GU_OWNER_OK && detail.Tries==1 && detail.Selected==1);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK);
		stop(a);
		WdfObjectDelete(a);
		assert(!fake_live_buffers && !fake_live_adapters);
		puts("PASS: a refused common-buffer request is followed by the other documented requests, an address above 4 GiB is returned unused, the request that answered is asked first afterwards, and nothing is left behind");
	}
	puts("PASS: production PnP callbacks, two owners, D0/stop/restart/remove/failures, stale tokens, logical bounds, cleanup ordering");
	{
		struct gu_pnp_allocation_detail detail;
		struct gu_pnp_mapping mapping;
		uint64_t rejected[]={0,0x1001,0xfffff000ULL};
		unsigned char reasons[]={GU_DMA_BELOW_PAGE,GU_DMA_UNALIGNED,GU_DMA_ABOVE_RANGE};
		no_answers(); fake_kmdf_bounds=1; a=new_device(); start(a);
		for(i=0;i<3;i++) FakeAnswer((int)i,2,STATUS_INSUFFICIENT_RESOURCES,0);
		fake_next_logical=0x20000000;
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_OK && detail.Selected==3);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK);
		FakeAnswer(2,0,STATUS_INSUFFICIENT_RESOURCES,0);
		FakeAnswer(2,2,STATUS_SUCCESS,0x21000000);
		FakeAnswer(0,0,STATUS_SUCCESS,0x22000000);
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_OK);
		assert(mapping.logical==0x21000000 && detail.Tries==2 && detail.Selected==0);
		assert(detail.Order[0]==3 && detail.Order[1]==0 && detail.Tried[3].Attempted && detail.Tried[0].Attempted);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK);
		assert(GuPnpDmaMapEx(a,60416,&extra,NULL,&detail)==GU_OWNER_INVALID);
		assert(!detail.Attempted && detail.Selected==GU_DMA_REQUESTS && detail.Status==STATUS_NOT_SUPPORTED);
		for(i=0;i<GU_DMA_REQUESTS;i++) assert(!detail.Tried[i].Attempted && detail.Order[i]==GU_DMA_REQUESTS);
		no_answers(); fake_common_buffer_hook=audit_answer;
		for(i=0;i<3;i++) {
			audit_address=rejected[i];
			assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_ADDRESS);
			assert(!mapping.cpu && !mapping.logical && !mapping.length && !extra.serial && !fake_live_buffers);
			assert(detail.Tries==GU_DMA_REQUESTS && detail.Unusable==GU_DMA_REQUESTS);
			for(n=0;n<GU_DMA_REQUESTS;n++) assert(detail.Tried[n].Attempted && detail.Tried[n].Rejection==reasons[i]);
		}
		audit_address=0x100000000ULL-61440;
		assert(GuPnpDmaMapEx(a,60416,&extra,&mapping,&detail)==GU_OWNER_OK && mapping.logical==audit_address);
		assert(GuPnpDmaFree(a,extra)==GU_OWNER_OK);
		fake_common_buffer_hook=NULL; fake_kmdf_bounds=0; stop(a); WdfObjectDelete(a);
		assert(!fake_live_buffers && !fake_live_adapters);
		puts("PASS: learned-request failure preserves canonical fallback order, diagnostics preserve actual order, invalid spans are released with precise reasons and empty results stay unattempted");
	}
	return 0;
}
