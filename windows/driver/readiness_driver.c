/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Separate reset-free adapter readiness image. No transaction engine. */
#include "pnp_readiness.h"

typedef struct _GU_READINESS_FILTER { BOOLEAN enabled; } GU_READINESS_FILTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_READINESS_FILTER, GuReadinessFilter);
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuReadinessFilterCleanup;
static EVT_WDF_DEVICE_PREPARE_HARDWARE GuReadinessPrepareDevice;
static EVT_WDF_DEVICE_RELEASE_HARDWARE GuReadinessReleaseDevice;
static EVT_WDF_DEVICE_SURPRISE_REMOVAL GuReadinessSurpriseDevice;
static EVT_WDF_DRIVER_DEVICE_ADD GuReadinessAdd;
static void GuReadinessFilterCleanup(WDFOBJECT Object)
{
	if (GuReadinessFilter(Object)->enabled) GuReadinessCleanup((WDFDEVICE)Object);
}
#define GU_READINESS_FORWARD_STATE(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d, WDF_POWER_DEVICE_STATE state) \
{ return GuReadinessFilter(d)->enabled ? Target(d, state) : STATUS_SUCCESS; }
#define GU_READINESS_FORWARD(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d) \
{ return GuReadinessFilter(d)->enabled ? Target(d) : STATUS_SUCCESS; }
GU_READINESS_FORWARD_STATE(EVT_WDF_DEVICE_D0_ENTRY, GuReadinessEntry, GuReadinessD0Entry)
GU_READINESS_FORWARD_STATE(EVT_WDF_DEVICE_D0_EXIT, GuReadinessExit, GuReadinessD0Exit)
GU_READINESS_FORWARD(EVT_WDF_DEVICE_QUERY_STOP, GuReadinessStopQuery, GuReadinessQueryStop)
GU_READINESS_FORWARD(EVT_WDF_DEVICE_QUERY_REMOVE, GuReadinessRemoveQuery, GuReadinessQueryRemove)
static NTSTATUS GuReadinessPrepareDevice(WDFDEVICE d, WDFCMRESLIST raw, WDFCMRESLIST translated)
{ return GuReadinessFilter(d)->enabled ? GuReadinessPrepare(d, raw, translated) : STATUS_SUCCESS; }
static NTSTATUS GuReadinessReleaseDevice(WDFDEVICE d, WDFCMRESLIST translated)
{ return GuReadinessFilter(d)->enabled ? GuReadinessRelease(d, translated) : STATUS_SUCCESS; }
static void GuReadinessSurpriseDevice(WDFDEVICE d)
{ if (GuReadinessFilter(d)->enabled) GuReadinessSurprise(d); }
static NTSTATUS GuReadinessAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
	WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFDEVICE device;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Driver);
	WdfFdoInitSetFilter(DeviceInit);
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
	callbacks.EvtDevicePrepareHardware = GuReadinessPrepareDevice;
	callbacks.EvtDeviceReleaseHardware = GuReadinessReleaseDevice;
	callbacks.EvtDeviceD0Entry = GuReadinessEntry;
	callbacks.EvtDeviceD0Exit = GuReadinessExit;
	callbacks.EvtDeviceSurpriseRemoval = GuReadinessSurpriseDevice;
	callbacks.EvtDeviceQueryStop = GuReadinessStopQuery;
	callbacks.EvtDeviceQueryRemove = GuReadinessRemoveQuery;
	WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_READINESS_FILTER);
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	attributes.EvtCleanupCallback = GuReadinessFilterCleanup;
	status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
	if (!NT_SUCCESS(status)) return status;
	if (NT_SUCCESS(GuPnpDmaValidateTarget(device)))
		GuReadinessFilter(device)->enabled = NT_SUCCESS(GuReadinessInitialize(device));
	return STATUS_SUCCESS;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
	WDF_DRIVER_CONFIG config;
	WDFDRIVER driver = NULL;
	WDF_DRIVER_CONFIG_INIT(&config, GuReadinessAdd);
	return WdfDriverCreate(Driver, Registry, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
}
