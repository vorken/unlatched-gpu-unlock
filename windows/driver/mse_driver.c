/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Dedicated controlled-MSE probe. No firmware, reset or DMA buffers. */
#include "pnp_mse.h"

typedef struct _GU_MSE_FILTER { BOOLEAN enabled; } GU_MSE_FILTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_MSE_FILTER, GuMseFilter);
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuMseFilterCleanup;
static EVT_WDF_DEVICE_PREPARE_HARDWARE GuMsePrepareDevice;
static EVT_WDF_DEVICE_RELEASE_HARDWARE GuMseReleaseDevice;
static EVT_WDF_DEVICE_SURPRISE_REMOVAL GuMseSurpriseDevice;
static EVT_WDF_DRIVER_DEVICE_ADD GuMseAdd;
static void GuMseFilterCleanup(WDFOBJECT Object)
{
	if (GuMseFilter(Object)->enabled) GuMseCleanup((WDFDEVICE)Object);
}
#define GU_MSE_FORWARD_STATE(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d, WDF_POWER_DEVICE_STATE state) \
{ return GuMseFilter(d)->enabled ? Target(d, state) : STATUS_SUCCESS; }
#define GU_MSE_FORWARD(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d) \
{ return GuMseFilter(d)->enabled ? Target(d) : STATUS_SUCCESS; }
GU_MSE_FORWARD_STATE(EVT_WDF_DEVICE_D0_ENTRY, GuMseEntry, GuMseD0Entry)
GU_MSE_FORWARD_STATE(EVT_WDF_DEVICE_D0_EXIT, GuMseExit, GuMseD0Exit)
GU_MSE_FORWARD(EVT_WDF_DEVICE_QUERY_STOP, GuMseStopQuery, GuMseQueryStop)
GU_MSE_FORWARD(EVT_WDF_DEVICE_QUERY_REMOVE, GuMseRemoveQuery, GuMseQueryRemove)
static NTSTATUS GuMsePrepareDevice(WDFDEVICE d, WDFCMRESLIST raw, WDFCMRESLIST translated)
{ return GuMseFilter(d)->enabled ? GuMsePrepare(d, raw, translated) : STATUS_SUCCESS; }
static NTSTATUS GuMseReleaseDevice(WDFDEVICE d, WDFCMRESLIST translated)
{ return GuMseFilter(d)->enabled ? GuMseRelease(d, translated) : STATUS_SUCCESS; }
static void GuMseSurpriseDevice(WDFDEVICE d)
{ if (GuMseFilter(d)->enabled) GuMseSurprise(d); }
static NTSTATUS GuMseAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
	WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFDEVICE device;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Driver);
	WdfFdoInitSetFilter(DeviceInit);
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
	callbacks.EvtDevicePrepareHardware = GuMsePrepareDevice;
	callbacks.EvtDeviceReleaseHardware = GuMseReleaseDevice;
	callbacks.EvtDeviceD0Entry = GuMseEntry;
	callbacks.EvtDeviceD0Exit = GuMseExit;
	callbacks.EvtDeviceSurpriseRemoval = GuMseSurpriseDevice;
	callbacks.EvtDeviceQueryStop = GuMseStopQuery;
	callbacks.EvtDeviceQueryRemove = GuMseRemoveQuery;
	WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_MSE_FILTER);
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	attributes.EvtCleanupCallback = GuMseFilterCleanup;
	status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
	if (!NT_SUCCESS(status)) return status;
	if (NT_SUCCESS(GuPnpDmaValidateTarget(device)))
		GuMseFilter(device)->enabled = NT_SUCCESS(GuMseInitialize(device));
	return STATUS_SUCCESS;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
	WDF_DRIVER_CONFIG config;
	WDFDRIVER driver = NULL;
	WDF_DRIVER_CONFIG_INIT(&config, GuMseAdd);
	return WdfDriverCreate(Driver, Registry, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
}
