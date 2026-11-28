/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Dedicated observer image. There is no mode that can select reset/unlock;
 * the DMA owner, transaction provider and engine are not linked into it. */
#include "pnp_observer.h"

typedef struct _GU_OBSERVER_FILTER { BOOLEAN enabled; } GU_OBSERVER_FILTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_OBSERVER_FILTER, GuObserverFilter);
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuObserverFilterCleanup;
static EVT_WDF_DEVICE_PREPARE_HARDWARE GuObserverPrepareDevice;
static EVT_WDF_DEVICE_RELEASE_HARDWARE GuObserverReleaseDevice;
static EVT_WDF_DEVICE_SURPRISE_REMOVAL GuObserverSurpriseDevice;
static EVT_WDF_DEVICE_SELF_MANAGED_IO_FLUSH GuObserverFlushIo;
static EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP GuObserverCleanupIo;
static EVT_WDF_DRIVER_DEVICE_ADD GuObserverAdd;
static void GuObserverFilterCleanup(WDFOBJECT Object)
{
	if (GuObserverFilter(Object)->enabled) GuObserverCleanup((WDFDEVICE)Object);
}
#define GU_OBSERVER_FORWARD_STATE(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d, WDF_POWER_DEVICE_STATE state) \
{ return GuObserverFilter(d)->enabled ? Target(d, state) : STATUS_SUCCESS; }
#define GU_OBSERVER_FORWARD(Type, Name, Target) \
static Type Name; \
static NTSTATUS Name(WDFDEVICE d) \
{ return GuObserverFilter(d)->enabled ? Target(d) : STATUS_SUCCESS; }
GU_OBSERVER_FORWARD_STATE(EVT_WDF_DEVICE_D0_ENTRY, GuObserverEntry, GuObserverD0Entry)
GU_OBSERVER_FORWARD_STATE(EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED, GuObserverPost, GuObserverPostInterrupts)
GU_OBSERVER_FORWARD_STATE(EVT_WDF_DEVICE_D0_EXIT, GuObserverExit, GuObserverD0Exit)
GU_OBSERVER_FORWARD(EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT, GuObserverInitIo, GuObserverSelfManagedInit)
GU_OBSERVER_FORWARD(EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART, GuObserverRestartIo, GuObserverSelfManagedRestart)
GU_OBSERVER_FORWARD(EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND, GuObserverSuspendIo, GuObserverSelfManagedSuspend)
GU_OBSERVER_FORWARD(EVT_WDF_DEVICE_QUERY_STOP, GuObserverStopQuery, GuObserverQueryStop)
GU_OBSERVER_FORWARD(EVT_WDF_DEVICE_QUERY_REMOVE, GuObserverRemoveQuery, GuObserverQueryRemove)
static NTSTATUS GuObserverPrepareDevice(WDFDEVICE d, WDFCMRESLIST raw, WDFCMRESLIST translated)
{ return GuObserverFilter(d)->enabled ? GuObserverPrepare(d, raw, translated) : STATUS_SUCCESS; }
static NTSTATUS GuObserverReleaseDevice(WDFDEVICE d, WDFCMRESLIST translated)
{ return GuObserverFilter(d)->enabled ? GuObserverRelease(d, translated) : STATUS_SUCCESS; }
static void GuObserverSurpriseDevice(WDFDEVICE d)
{ if (GuObserverFilter(d)->enabled) GuObserverSurprise(d); }
static void GuObserverFlushIo(WDFDEVICE d)
{ if (GuObserverFilter(d)->enabled) GuObserverSelfManagedFlush(d); }
static void GuObserverCleanupIo(WDFDEVICE d)
{ if (GuObserverFilter(d)->enabled) GuObserverSelfManagedCleanup(d); }
static NTSTATUS GuObserverAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
	WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFDEVICE device;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Driver);
	WdfFdoInitSetFilter(DeviceInit);
	WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
	callbacks.EvtDevicePrepareHardware = GuObserverPrepareDevice;
	callbacks.EvtDeviceReleaseHardware = GuObserverReleaseDevice;
	callbacks.EvtDeviceD0Entry = GuObserverEntry;
	callbacks.EvtDeviceD0EntryPostInterruptsEnabled = GuObserverPost;
	callbacks.EvtDeviceSelfManagedIoInit = GuObserverInitIo;
	callbacks.EvtDeviceSelfManagedIoRestart = GuObserverRestartIo;
	callbacks.EvtDeviceSelfManagedIoSuspend = GuObserverSuspendIo;
	callbacks.EvtDeviceSelfManagedIoFlush = GuObserverFlushIo;
	callbacks.EvtDeviceSelfManagedIoCleanup = GuObserverCleanupIo;
	callbacks.EvtDeviceD0Exit = GuObserverExit;
	callbacks.EvtDeviceSurpriseRemoval = GuObserverSurpriseDevice;
	callbacks.EvtDeviceQueryStop = GuObserverStopQuery;
	callbacks.EvtDeviceQueryRemove = GuObserverRemoveQuery;
	WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_OBSERVER_FILTER);
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	attributes.EvtCleanupCallback = GuObserverFilterCleanup;
	status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
	if (!NT_SUCCESS(status)) return status;
	if (NT_SUCCESS(GuPnpDmaValidateTarget(device)))
		GuObserverFilter(device)->enabled = NT_SUCCESS(GuObserverInitialize(device));
	return STATUS_SUCCESS;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
	WDF_DRIVER_CONFIG config;
	WDFDRIVER driver = NULL;
	WDF_DRIVER_CONFIG_INIT(&config, GuObserverAdd);
	return WdfDriverCreate(Driver, Registry, WDF_NO_OBJECT_ATTRIBUTES, &config, &driver);
}
