/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Dedicated reset/restoration probe. No firmware or DMA buffers. */
#include "pnp_reset_probe.h"

typedef struct _GU_RESET_PROBE_FILTER { BOOLEAN enabled; } GU_RESET_PROBE_FILTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_RESET_PROBE_FILTER, GuResetProbeFilter);
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuResetProbeFilterCleanup;
static EVT_WDF_DEVICE_PREPARE_HARDWARE GuResetProbePrepareDevice;
static EVT_WDF_DEVICE_RELEASE_HARDWARE GuResetProbeReleaseDevice;
static EVT_WDF_DEVICE_SURPRISE_REMOVAL GuResetProbeSurpriseDevice;
static EVT_WDF_DRIVER_DEVICE_ADD GuResetProbeAdd;
static void GuResetProbeFilterCleanup(WDFOBJECT Object)
{
	if (GuResetProbeFilter(Object)->enabled) GuResetProbeCleanup((WDFDEVICE)Object);
}
#define GU_RESET_PROBE_FORWARD_STATE(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d, WDF_POWER_DEVICE_STATE state) \
{ return GuResetProbeFilter(d)->enabled ? Target(d, state) : STATUS_SUCCESS; }
#define GU_RESET_PROBE_FORWARD(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d) \
{ return GuResetProbeFilter(d)->enabled ? Target(d) : STATUS_SUCCESS; }
GU_RESET_PROBE_FORWARD_STATE(EVT_WDF_DEVICE_D0_ENTRY, GuResetProbeEntry, GuResetProbeD0Entry)
GU_RESET_PROBE_FORWARD_STATE(EVT_WDF_DEVICE_D0_EXIT, GuResetProbeExit, GuResetProbeD0Exit)
GU_RESET_PROBE_FORWARD(EVT_WDF_DEVICE_QUERY_STOP, GuResetProbeStopQuery, GuResetProbeQueryStop)
GU_RESET_PROBE_FORWARD(EVT_WDF_DEVICE_QUERY_REMOVE, GuResetProbeRemoveQuery, GuResetProbeQueryRemove)
static NTSTATUS GuResetProbePrepareDevice(WDFDEVICE d, WDFCMRESLIST raw, WDFCMRESLIST translated)
{ return GuResetProbeFilter(d)->enabled ? GuResetProbePrepare(d, raw, translated) : STATUS_SUCCESS; }
static NTSTATUS GuResetProbeReleaseDevice(WDFDEVICE d, WDFCMRESLIST translated)
{ return GuResetProbeFilter(d)->enabled ? GuResetProbeRelease(d, translated) : STATUS_SUCCESS; }
static void GuResetProbeSurpriseDevice(WDFDEVICE d)
{ if (GuResetProbeFilter(d)->enabled) GuResetProbeSurprise(d); }
static NTSTATUS GuResetProbeAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
	WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFDEVICE device;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Driver);
	WdfFdoInitSetFilter(DeviceInit);
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
	callbacks.EvtDevicePrepareHardware = GuResetProbePrepareDevice;
	callbacks.EvtDeviceReleaseHardware = GuResetProbeReleaseDevice;
	callbacks.EvtDeviceD0Entry = GuResetProbeEntry;
	callbacks.EvtDeviceD0Exit = GuResetProbeExit;
	callbacks.EvtDeviceSurpriseRemoval = GuResetProbeSurpriseDevice;
	callbacks.EvtDeviceQueryStop = GuResetProbeStopQuery;
	callbacks.EvtDeviceQueryRemove = GuResetProbeRemoveQuery;
	WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_RESET_PROBE_FILTER);
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	attributes.EvtCleanupCallback = GuResetProbeFilterCleanup;
	status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
	if (!NT_SUCCESS(status)) return status;
	if (NT_SUCCESS(GuPnpDmaValidateTarget(device)))
		GuResetProbeFilter(device)->enabled = NT_SUCCESS(GuResetProbeInitialize(device));
	return STATUS_SUCCESS;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
	WDF_DRIVER_CONFIG config;
	WDFDRIVER driver = NULL;
	WDF_DRIVER_CONFIG_INIT(&config, GuResetProbeAdd);
	return WdfDriverCreate(Driver, Registry, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
}
