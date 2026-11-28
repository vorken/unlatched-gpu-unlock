/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Device-scoped lower filter. No legacy helper, global display class filter,
 * control-device IOCTLs, raw PCI replay, automatic unlock or resume unlock.
 *
 * Inert unless the operator selects Parameters\Mode. Failures are recorded
 * and passed through whenever no DMA or outstanding reset can escape. */
#include "pnp_dma.h"
#include "pnp_txn.h"

typedef struct _GU_FILTER_CONTEXT {
	BOOLEAN initialized, provider;
} GU_FILTER_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_FILTER_CONTEXT, GuGetFilter);
static EVT_WDF_DRIVER_DEVICE_ADD GuDeviceAdd;
static EVT_WDF_DEVICE_PREPARE_HARDWARE GuPrepare;
static EVT_WDF_DEVICE_RELEASE_HARDWARE GuRelease;
static EVT_WDF_DEVICE_D0_EXIT GuD0Exit;
static EVT_WDF_DEVICE_D0_ENTRY GuD0Entry;
static EVT_WDF_DEVICE_SURPRISE_REMOVAL GuSurprise;
static EVT_WDF_DEVICE_QUERY_STOP GuQueryStop;
static EVT_WDF_DEVICE_QUERY_REMOVE GuQueryRemove;
static ULONG GuDriverMode;
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuFilterCleanup;
static void GuFilterCleanup(WDFOBJECT Object)
{
	if (GuGetFilter(Object)->provider) GuPnpTxnCleanup((WDFDEVICE)Object);
}

static NTSTATUS GuPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	GU_FILTER_CONTEXT *filter = GuGetFilter(Device);
	NTSTATUS status;
	if (!filter->initialized) return STATUS_SUCCESS;
	(void)GuStartupEvent(GU_ST_PREPARE, STATUS_SUCCESS, filter->provider, 0, 0, 0);
	/* The provider prepares first: it binds the transaction, which the owner
	 * only accepts while unprepared. A provider that cannot prepare leaves
	 * no transaction behind and records why. */
	if (filter->provider) {
		status = GuPnpTxnPrepare(Device, Raw, Translated);
		(void)GuStartupEvent(GU_ST_PROVIDER_PREPARE, status, 0, 0, 0, 0);
	}
	status = GuDmaPrepareHardware(Device, Raw, Translated);
	(void)GuStartupEvent(GU_ST_OWNER_PREPARE, status, 0, 0, 0, 0);
	if (!NT_SUCCESS(status)) {
		/* Without a prepared owner nothing of ours runs on this device. */
		if (filter->provider) GuPnpTxnFailed(Device, status, "DMA owner prepare");
		GuDmaReleaseHardware(Device, Translated);
		if (filter->provider) GuPnpTxnRelease(Device);
	}
	(void)GuStartupCommit();
	return STATUS_SUCCESS;
}
static NTSTATUS GuRelease(WDFDEVICE Device, WDFCMRESLIST Translated)
{
	GU_FILTER_CONTEXT *filter = GuGetFilter(Device);
	if (!filter->initialized) return STATUS_SUCCESS;
	(void)GuStartupEvent(GU_ST_RELEASE, STATUS_SUCCESS, filter->provider, 0, 0, 0);
	/* Owner first: a launched device may still owe a reset. BAR0 and the bus
	 * interface stay valid until the owner has finished with the device. */
	GuDmaReleaseHardware(Device, Translated);
	if (filter->provider) GuPnpTxnRelease(Device);
	return STATUS_SUCCESS;
}
static NTSTATUS GuD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
	if (!GuGetFilter(Device)->initialized) return STATUS_SUCCESS;
	if (GuGetFilter(Device)->provider) GuPnpTxnCancel(Device, FALSE, TRUE);
	(void)GuStartupEvent(GU_ST_D0_EXIT, STATUS_SUCCESS, (ULONG)Target, 0, 0, 0);
	return GuDmaD0Exit(Device, Target);
}
static NTSTATUS GuD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Previous)
{
	UNREFERENCED_PARAMETER(Previous);
	if (GuGetFilter(Device)->provider) GuPnpTxnD0Entry(Device);
	(void)GuStartupEvent(GU_ST_D0_ENTRY, STATUS_SUCCESS, (ULONG)Previous, GuGetFilter(Device)->provider, 0, 0);
	return STATUS_SUCCESS;
}
static void GuSurprise(WDFDEVICE Device)
{
	if (GuGetFilter(Device)->provider) GuPnpTxnCancel(Device, TRUE, TRUE);
	(void)GuStartupEvent(GU_ST_CANCEL, STATUS_SUCCESS, 1, 1, 0, 0);
	if (GuGetFilter(Device)->initialized) GuDmaSurpriseRemoval(Device);
}
static NTSTATUS GuQueryStop(WDFDEVICE Device)
{
	if (GuGetFilter(Device)->provider) GuPnpTxnCancel(Device, FALSE, FALSE);
	(void)GuStartupEvent(GU_ST_CANCEL, STATUS_SUCCESS, 0, 0, 1, 0);
	return GuGetFilter(Device)->initialized ? GuDmaQueryStop(Device) : STATUS_SUCCESS;
}
static NTSTATUS GuQueryRemove(WDFDEVICE Device)
{
	if (GuGetFilter(Device)->provider) GuPnpTxnCancel(Device, FALSE, FALSE);
	(void)GuStartupEvent(GU_ST_CANCEL, STATUS_SUCCESS, 0, 0, 0, 1);
	return GuGetFilter(Device)->initialized ? GuDmaQueryRemove(Device) : STATUS_SUCCESS;
}
static NTSTATUS GuDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
	WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
	WDF_OBJECT_ATTRIBUTES attributes;
	GU_FILTER_CONTEXT *filter;
	WDFDEVICE device;
	NTSTATUS status;
	struct gu_pnp_target_detail target;
	struct gu_pnp_init_detail init;
	UNREFERENCED_PARAMETER(Driver);
	(void)GuStartupEvent(GU_ST_DEVICE_ADD, STATUS_SUCCESS, GuDriverMode, 0, 0, 0);
	/* Mode 0: strictly pass-through, not even a callback of ours. */
	if (!GuOsModeEnabled(GuDriverMode))
		return STATUS_SUCCESS;
	WdfFdoInitSetFilter(DeviceInit);
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
	callbacks.EvtDevicePrepareHardware = GuPrepare;
	callbacks.EvtDeviceReleaseHardware = GuRelease;
	callbacks.EvtDeviceD0Exit = GuD0Exit;
	callbacks.EvtDeviceD0Entry = GuD0Entry;
	callbacks.EvtDeviceSurpriseRemoval = GuSurprise;
	callbacks.EvtDeviceQueryStop = GuQueryStop;
	callbacks.EvtDeviceQueryRemove = GuQueryRemove;
	WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_FILTER_CONTEXT);
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	attributes.EvtCleanupCallback = GuFilterCleanup;
	status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
	(void)GuStartupEvent(GU_ST_DEVICE_CREATE, status, 0, 0, 0, 0);
	if (!NT_SUCCESS(status)) { (void)GuStartupCommit(); return status; }
	/* Wrong target is strictly pass-through, including callbacks. Never get
	 * a DMA adapter for AMD or other NVIDIA instances, even if mis-scoped. */
	status = GuPnpDmaValidateTargetEx(device, &target);
	(void)GuStartupEvent(GU_ST_TARGET_IDS, target.IdsStatus, target.IdsBytes, target.IdsMatch, 0, 0);
	(void)GuStartupEvent(GU_ST_TARGET_BUS, target.BusStatus, target.BusBytes, target.Bus, 0, 0);
	(void)GuStartupEvent(GU_ST_TARGET_ADDRESS, target.AddressStatus, target.AddressBytes, target.Address, 0, 0);
	(void)GuStartupEvent(GU_ST_TARGET_RESULT, status, 0, 0, 0, 0);
	if (!NT_SUCCESS(status)) { (void)GuStartupCommit(); return STATUS_SUCCESS; }
	filter = GuGetFilter(device);
	status = GuPnpDmaInitializeEx(device, &init);
	(void)GuStartupEvent(GU_ST_OWNER_CONTEXT, init.Context, 0, 0, 0, 0);
	(void)GuStartupEvent(GU_ST_OWNER_LOCK, init.Lock, 0, 0, 0, 0);
	(void)GuStartupEvent(GU_ST_OWNER_MEMORY, init.Memory, 0, 0, 0, 0);
	(void)GuStartupEvent(GU_ST_OWNER_INIT, status, 0, 0, 0, 0);
	if (!NT_SUCCESS(status)) { (void)GuStartupCommit(); return STATUS_SUCCESS; }
	filter->initialized = TRUE;
	/* Without a provider context the owner simply never gets a transaction. */
	status = GuPnpTxnInitialize(device, GuDriverMode);
	filter->provider = NT_SUCCESS(status);
	(void)GuStartupEvent(GU_ST_PROVIDER_INIT, status, 0, 0, 0, 0);
	(void)GuStartupCommit();
	return STATUS_SUCCESS;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
	WDF_DRIVER_CONFIG config;
	WDFDRIVER driver = NULL;
	NTSTATUS status;
	WDF_DRIVER_CONFIG_INIT(&config, GuDeviceAdd);
	status = WdfDriverCreate(Driver, Registry, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
	if (!NT_SUCCESS(status)) return status;
	/* Read once: 0 unless the operator set it. A change needs a reload. */
	GuDriverMode = GuOsReadMode(driver);
	return STATUS_SUCCESS;
}
