/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "../../driver/pnp_dma.h"
#include <stdio.h>

NTSTATUS DriverEntry(PDRIVER_OBJECT,PUNICODE_STRING);
static const WCHAR target[]=L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1";
static WDFDEVICE current;
static int provider_calls, pipeline_return, shutdown_mode, surprise, cleanup, handoffs, teardown;
static int cancel_before_arm;

static NTSTATUS pipeline(WDFDEVICE d,void *context)
{
	struct gu_owner_token first, second, scratch;
	uint64_t address;
	unsigned char value=0x55;
	assert(context==&provider_calls && fake_reset_calls>=1);
	assert(fake_live_buffers==0); /* Pre-FLR completed before the first map. */
	++provider_calls;
	assert(GuPnpDmaAllocate(d,4096,&first,&address)==0);
	assert(GuPnpDmaCopy(d,first,0,&value,1,1)==0);
	if(cancel_before_arm) {
		int resets=fake_reset_calls;
		GuDmaSurpriseRemoval(d);
		assert(GuPnpDmaCancelled(d) && fake_live_buffers==1);
		assert(GuPnpDmaArm(d)==GU_OWNER_OFFLINE);
		assert(GuPnpDmaAllocate(d,4096,&scratch,&address)==GU_OWNER_OFFLINE);
		assert(GuPnpDmaReset(d)==STATUS_NOT_SUPPORTED);
		assert(fake_reset_calls==resets); /* no reset after removal */
		assert(GuPnpDmaFree(d,first)==GU_OWNER_OK);
		return STATUS_SUCCESS;
	}
	assert(GuPnpDmaArm(d)==0); /* Before the fake firmware sees any address. */
	assert(GuPnpDmaFree(d,first)==GU_OWNER_BUSY);
	assert(GuPnpDmaCopy(d,first,0,&value,1,1)==GU_OWNER_BUSY);
	/* Multi-stage firmware can prepare NEW buffers without recycling pages
	 * still visible to the previous stage. Re-arm publishes the new batch. */
	assert(GuPnpDmaAllocate(d,8192,&second,&address)==0);
	assert(GuPnpDmaCopy(d,second,8191,&value,1,1)==0);
	assert(GuPnpDmaAllocate(d,4096,&scratch,&address)==0);
	assert(GuPnpDmaFree(d,scratch)==0); /* Never published. */
	assert(GuPnpDmaArm(d)==0);
	assert(GuPnpDmaFree(d,second)==GU_OWNER_BUSY);
	assert(fake_live_buffers==2);
	assert(FakePnpCallbacks(d)->EvtDeviceQueryStop(d)==STATUS_DEVICE_BUSY);
	assert(FakePnpCallbacks(d)->EvtDeviceQueryRemove(d)==STATUS_DEVICE_BUSY);
	fake_reset_mode=shutdown_mode;
	if(surprise) FakePnpCallbacks(d)->EvtDeviceSurpriseRemoval(d);
	if(cleanup) FakeDeleteFirstBuffer(d);
	if(teardown==1) FakePnpCallbacks(d)->EvtDeviceD0Exit(d,3);
	if(teardown==2) FakeFlush(d);
	if(teardown==3) FakePnpCallbacks(d)->EvtDeviceReleaseHardware(d,NULL);
	return pipeline_return;
}
/* The provider binds its transaction at each prepare and unbinds at release;
 * this suite substitutes its own pipeline the same way. */
static struct gu_pnp_transaction transaction = { pipeline, NULL, &provider_calls, GU_PNP_ENTRY_RESET_LEGACY };
static WDFDEVICE create(void)
{
	WDFDEVICE d=FakeDevice(1,0,target);
	assert(FakeAddDevice(d)==0);
	assert(GuPnpDmaSetTransaction(d,&transaction)==0);
	return d;
}
static void prepare(WDFDEVICE d)
{
	WDF_PNPPOWER_EVENT_CALLBACKS *p=FakePnpCallbacks(d);
	assert(GuPnpDmaSetTransaction(d,&transaction)==0);
	assert(p->EvtDevicePrepareHardware && p->EvtDeviceReleaseHardware &&
	       p->EvtDeviceD0Exit && p->EvtDeviceSurpriseRemoval &&
	       p->EvtDeviceQueryStop && p->EvtDeviceQueryRemove);
	assert(p->EvtDevicePrepareHardware(d,NULL,NULL)==0);
}
static void start_nvidia_if_success(NTSTATUS status)
{
	if(status==STATUS_SUCCESS) {
		assert(fake_live_buffers==0); ++handoffs;
	}
}
static void release(WDFDEVICE d)
{
	WDF_PNPPOWER_EVENT_CALLBACKS *p=FakePnpCallbacks(d);
	assert(p->EvtDeviceD0Exit(d,3)==0);
	assert(p->EvtDeviceReleaseHardware(d,NULL)==0);
	WdfObjectDelete(d);
	assert(!fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
}
int main(void)
{
	int mode;
	NTSTATUS status;
	WDF_PNPPOWER_EVENT_CALLBACKS *p;
	assert(DriverEntry(NULL,NULL)==0);
	fake_reset_mode=1; shutdown_mode=2;
	current=create(); prepare(current);
	assert(fake_reset_calls==0); /* Reset is not issued before D0. */
	assert(GuPnpDmaArm(current)==GU_OWNER_OFFLINE);
	status=FakeFill(current); assert(status==0 && fake_reset_calls==2);
	start_nvidia_if_success(status);
	assert(provider_calls==1 && handoffs==1 && GuPnpDmaArm(current)==GU_OWNER_OFFLINE);
	p=FakePnpCallbacks(current);
	assert(p->EvtDeviceQueryStop(current)==0 && p->EvtDeviceQueryRemove(current)==0);
	assert(p->EvtDeviceD0Exit(current,3)==0);
	assert(FakeFill(current)==0 && provider_calls==1 && fake_reset_calls==2);
	/* D0 resume neither repeats firmware nor resets NVIDIA. A real PnP
	 * release/prepare starts a new, separately owned cold-start attempt. */
	assert(p->EvtDeviceD0Exit(current,3)==0 && p->EvtDeviceReleaseHardware(current,NULL)==0);
	prepare(current); assert(FakeFill(current)==0 && provider_calls==2 && fake_reset_calls==4);
	release(current);
	/* Firmware error still resets before freeing. The reset completed, so the
	 * device is safe and the start is handed to NVIDIA; the result itself is
	 * the provider's to record, not a reason to fail the device. */
	fake_reset_mode=1; shutdown_mode=1; pipeline_return=STATUS_DEVICE_HUNG;
	current=create(); prepare(current); status=FakeFill(current);
	/* Six resets so far: entry and shutdown for each of the two starts above,
	 * then entry and the shutdown that this failed firmware still gets. */
	assert(status==STATUS_SUCCESS && !fake_live_buffers && fake_reset_calls==6);
	start_nvidia_if_success(status); assert(handoffs==2); release(current);
	pipeline_return=0;
	/* Missing reset support leaves no enabler and runs nothing, and the
	 * function driver above still starts. */
	fake_reset_mode=0; current=create();
	assert(FakePnpCallbacks(current)->EvtDevicePrepareHardware(current,NULL,NULL)==STATUS_SUCCESS);
	assert(!FakeEnabler(current) && !fake_live_buffers); WdfObjectDelete(current);
	/* Every unsafe shutdown outcome reaches a nonreturning fatal sink with
	 * both published buffers and the adapter still alive. No live crash. */
	for(mode=3;mode<=8;++mode) {
		fake_reset_mode=1; shutdown_mode=mode; fake_fatal_reason=0;
		current=create(); prepare(current);
		if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(current); assert(!"unsafe shutdown returned"); }
		assert(fake_fatal_reason && fake_fatal_armed_buffers==2 && fake_live_adapters==1);
		FakeCrashDiscard(current);
		assert(!fake_live_buffers && !fake_live_adapters && !fake_interface_refs);
	}
	/* Surprise removal is not treated as physical absence or reset proof. */
	fake_reset_mode=1; shutdown_mode=1; surprise=1;
	current=create(); prepare(current);
	if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(current); assert(!"surprise removal returned"); }
	assert(fake_fatal_reason==8 && fake_fatal_armed_buffers==2);
	FakeCrashDiscard(current); surprise=0;
	/* Automatic WDF parent cleanup cannot bypass the published-page guard. */
	fake_reset_mode=1; cleanup=1; current=create(); prepare(current);
	if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(current); assert(!"unsafe child cleanup returned"); }
	assert(fake_fatal_reason==1 && fake_fatal_armed_buffers==2);
	FakeCrashDiscard(current); cleanup=0;
	/* Power/resource teardown cannot reset/free underneath an active CPU
	 * firmware writer. Ordinary query-stop/remove above is a busy veto. */
	for(teardown=1;teardown<=3;++teardown) {
		fake_reset_mode=1; current=create(); prepare(current);
		if(setjmp(fake_fatal_jump)==0) { (void)FakeFill(current); assert(!"concurrent teardown returned"); }
		assert(fake_fatal_armed_buffers==2 && fake_live_adapters==1);
		FakeCrashDiscard(current);
	}
	teardown=0;
	/* Removal immediately before Arm cannot publish the existing mapping,
	 * admit another mapping, or issue a reset after the notification. */
	fake_reset_mode=1; cancel_before_arm=1; current=create(); prepare(current);
	assert(FakeFill(current)==STATUS_SUCCESS && !fake_live_buffers);
	{
		struct gu_pnp_status record;
		GuPnpDmaGetStatus(current,&record);
		assert(record.cancelled && !record.exposed);
	}
	release(current); cancel_before_arm=0;
	/* Wrong GPU: pass-through callbacks, no DMA owner or reset interface. */
	current=FakeDevice(1,0,L"PCI\\VEN_1002&DEV_1638"); assert(FakeAddDevice(current)==0);
	p=FakePnpCallbacks(current);
	assert(p->EvtDevicePrepareHardware(current,NULL,NULL)==0 && !FakeEnabler(current));
	assert(p->EvtDeviceQueryRemove(current)==0 && p->EvtDeviceD0Exit(current,3)==0);
	p->EvtDeviceSurpriseRemoval(current); assert(p->EvtDeviceReleaseHardware(current,NULL)==0);
	WdfObjectDelete(current);
	puts("PASS: real DriverEntry/AddDevice callback chain, mandatory pre-FLR, two-stage exposure, completed reset before free/handoff, failed firmware handed off after its reset, resume suppression, unsafe-reset/cleanup fatal guards, AMD pass-through");
	return 0;
}
