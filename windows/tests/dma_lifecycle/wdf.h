/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Small, deliberately strict WDF model for the production callback tests. */
#ifndef GU_TEST_WDF_H
#define GU_TEST_WDF_H
#include "ntddk.h"
typedef struct fake_object *WDFOBJECT;
typedef WDFOBJECT WDFDEVICE;
typedef WDFOBJECT WDFDMAENABLER;
typedef WDFOBJECT WDFCOMMONBUFFER;
typedef WDFOBJECT WDFMEMORY;
typedef WDFOBJECT WDFWAITLOCK;
typedef WDFOBJECT WDFTIMER;
typedef void *WDFDRIVER;
typedef struct fake_key *WDFKEY;
/* The device's own resource lists, as PrepareHardware receives them. */
typedef struct { PCM_PARTIAL_RESOURCE_DESCRIPTOR items; ULONG count; } *WDFCMRESLIST;
typedef int WDF_POWER_DEVICE_STATE;
typedef NTSTATUS EVT_WDF_DEVICE_PREPARE_HARDWARE(WDFDEVICE,WDFCMRESLIST,WDFCMRESLIST);
typedef NTSTATUS EVT_WDF_DEVICE_RELEASE_HARDWARE(WDFDEVICE,WDFCMRESLIST);
typedef NTSTATUS EVT_WDF_DEVICE_D0_ENTRY(WDFDEVICE,WDF_POWER_DEVICE_STATE);
typedef NTSTATUS EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED(WDFDEVICE,WDF_POWER_DEVICE_STATE);
typedef NTSTATUS EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT(WDFDEVICE);
typedef NTSTATUS EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART(WDFDEVICE);
typedef NTSTATUS EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND(WDFDEVICE);
typedef void EVT_WDF_DEVICE_SELF_MANAGED_IO_FLUSH(WDFDEVICE);
typedef void EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP(WDFDEVICE);
typedef void EVT_WDF_TIMER(WDFTIMER);
typedef struct {
	EVT_WDF_TIMER *EvtTimerFunc; ULONG Period, TolerableDelay;
	BOOLEAN AutomaticSerialization;
} WDF_TIMER_CONFIG;
#define WDF_TIMER_CONFIG_INIT(c,f) do { memset(c,0,sizeof(*(c))); (c)->EvtTimerFunc=(f); } while(0)
typedef NTSTATUS EVT_WDF_DEVICE_D0_EXIT(WDFDEVICE,WDF_POWER_DEVICE_STATE);
typedef void EVT_WDF_DEVICE_SURPRISE_REMOVAL(WDFDEVICE);
typedef NTSTATUS EVT_WDF_DMA_ENABLER_FILL(WDFDMAENABLER);
typedef NTSTATUS EVT_WDF_DMA_ENABLER_FLUSH(WDFDMAENABLER);
typedef NTSTATUS EVT_WDF_DEVICE_QUERY_STOP(WDFDEVICE);
typedef NTSTATUS EVT_WDF_DEVICE_QUERY_REMOVE(WDFDEVICE);
typedef void EVT_WDF_OBJECT_CONTEXT_CLEANUP(WDFOBJECT);
/* Work items: created under a device, run later by the test's FakeRunWorkItems. */
typedef WDFOBJECT WDFWORKITEM;
typedef void EVT_WDF_WORKITEM(WDFWORKITEM);
typedef struct {
	EVT_WDF_WORKITEM *EvtWorkItemFunc;
	BOOLEAN AutomaticSerialization;
} WDF_WORKITEM_CONFIG;
#define WDF_WORKITEM_CONFIG_INIT(c,f) do { memset(c,0,sizeof(*(c))); (c)->EvtWorkItemFunc=(f); (c)->AutomaticSerialization=TRUE; } while(0)
int FakeRunWorkItems(WDFDEVICE);
int FakeQueuedWorkItems(WDFDEVICE);
extern int fake_fail_work_item;
typedef struct {
	size_t ContextSize; const char *ContextName; WDFOBJECT ParentObject;
	EVT_WDF_OBJECT_CONTEXT_CLEANUP *EvtCleanupCallback;
	int ExecutionLevel;
} WDF_OBJECT_ATTRIBUTES;
NTSTATUS WdfWorkItemCreate(WDF_WORKITEM_CONFIG *,WDF_OBJECT_ATTRIBUTES *,WDFWORKITEM *);
void WdfWorkItemEnqueue(WDFWORKITEM);
WDFOBJECT WdfWorkItemGetParentObject(WDFWORKITEM);
typedef struct {
	EVT_WDF_DEVICE_PREPARE_HARDWARE *EvtDevicePrepareHardware;
	EVT_WDF_DEVICE_RELEASE_HARDWARE *EvtDeviceReleaseHardware;
	EVT_WDF_DEVICE_D0_ENTRY *EvtDeviceD0Entry;
	EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED *EvtDeviceD0EntryPostInterruptsEnabled;
	EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT *EvtDeviceSelfManagedIoInit;
	EVT_WDF_DEVICE_SELF_MANAGED_IO_RESTART *EvtDeviceSelfManagedIoRestart;
	EVT_WDF_DEVICE_SELF_MANAGED_IO_SUSPEND *EvtDeviceSelfManagedIoSuspend;
	EVT_WDF_DEVICE_SELF_MANAGED_IO_FLUSH *EvtDeviceSelfManagedIoFlush;
	EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP *EvtDeviceSelfManagedIoCleanup;
	EVT_WDF_DEVICE_D0_EXIT *EvtDeviceD0Exit;
	EVT_WDF_DEVICE_SURPRISE_REMOVAL *EvtDeviceSurpriseRemoval;
	EVT_WDF_DEVICE_QUERY_STOP *EvtDeviceQueryStop;
	EVT_WDF_DEVICE_QUERY_REMOVE *EvtDeviceQueryRemove;
} WDF_PNPPOWER_EVENT_CALLBACKS;
typedef struct { WDFDEVICE Device; int filter; WDF_PNPPOWER_EVENT_CALLBACKS callbacks; } WDFDEVICE_INIT,*PWDFDEVICE_INIT;
typedef NTSTATUS EVT_WDF_DRIVER_DEVICE_ADD(WDFDRIVER,PWDFDEVICE_INIT);
typedef struct { EVT_WDF_DRIVER_DEVICE_ADD *EvtDriverDeviceAdd; } WDF_DRIVER_CONFIG;
typedef struct {
	int Profile;
	size_t MaximumLength;
	ULONG AddressWidthOverride, WdmDmaVersionOverride;
	EVT_WDF_DMA_ENABLER_FILL *EvtDmaEnablerFill;
	EVT_WDF_DMA_ENABLER_FLUSH *EvtDmaEnablerFlush;
} WDF_DMA_ENABLER_CONFIG;
typedef struct {
	ULONG AlignmentRequirement;
	PHYSICAL_ADDRESS MinimumAddress, MaximumAddress;
} WDF_COMMON_BUFFER_CONFIG;
#define WdfDmaProfilePacket 1
#define WdfDmaProfileScatterGather 2
#define WDF_NO_OBJECT_ATTRIBUTES NULL
#define WDF_OBJECT_ATTRIBUTES_INIT(a) memset(a,0,sizeof(*(a)))
#define WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(a,t) do { WDF_OBJECT_ATTRIBUTES_INIT(a); (a)->ContextSize=sizeof(t); (a)->ContextName=#t; } while(0)
#define WDF_DMA_ENABLER_CONFIG_INIT(c,p,n) do { memset(c,0,sizeof(*(c))); (c)->Profile=p; (c)->MaximumLength=n; } while(0)
#define WDF_COMMON_BUFFER_CONFIG_INIT(c,a) do { memset(c,0,sizeof(*(c))); (c)->AlignmentRequirement=a; } while(0)
void *FakeTypedContext(WDFOBJECT,const char *);
#define WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(t,f) static inline t *f(WDFOBJECT o) { return (t *)FakeTypedContext(o,#t); }
#define WdfExecutionLevelPassive 1
#define WDF_NO_HANDLE NULL
#define WDF_PNPPOWER_EVENT_CALLBACKS_INIT(c) memset(c,0,sizeof(*(c)))
#define WDF_DRIVER_CONFIG_INIT(c,f) ((c)->EvtDriverDeviceAdd=(f))
NTSTATUS WdfObjectAllocateContext(WDFOBJECT,WDF_OBJECT_ATTRIBUTES *,PVOID *);
NTSTATUS WdfWaitLockCreate(WDF_OBJECT_ATTRIBUTES *,WDFWAITLOCK *);
NTSTATUS WdfMemoryCreate(WDF_OBJECT_ATTRIBUTES *,int,ULONG,size_t,WDFMEMORY *,PVOID *);
NTSTATUS WdfWaitLockAcquire(WDFWAITLOCK,void *);
void WdfWaitLockRelease(WDFWAITLOCK);
NTSTATUS WdfTimerCreate(WDF_TIMER_CONFIG *,WDF_OBJECT_ATTRIBUTES *,WDFTIMER *);
BOOLEAN WdfTimerStart(WDFTIMER,LONGLONG);
BOOLEAN WdfTimerStop(WDFTIMER,BOOLEAN);
/* Observer-only timer model: explicit due delivery and queued-at-stop races. */
int FakeFireTimers(WDFDEVICE);
void FakeQueueTimers(WDFDEVICE);
int FakeArmedTimers(WDFDEVICE);
extern int fake_fail_timer_after, fake_live_timers, fake_timer_starts, fake_timer_callbacks;
NTSTATUS WdfDeviceQueryProperty(WDFDEVICE,DEVICE_REGISTRY_PROPERTY,ULONG,PVOID,ULONG *);
void WdfDeviceSetAlignmentRequirement(WDFDEVICE,ULONG);
NTSTATUS WdfDmaEnablerCreate(WDFDEVICE,WDF_DMA_ENABLER_CONFIG *,WDF_OBJECT_ATTRIBUTES *,WDFDMAENABLER *);
NTSTATUS WdfCommonBufferCreateWithConfig(WDFDMAENABLER,size_t,WDF_COMMON_BUFFER_CONFIG *,WDF_OBJECT_ATTRIBUTES *,WDFCOMMONBUFFER *);
PVOID WdfCommonBufferGetAlignedVirtualAddress(WDFCOMMONBUFFER);
PHYSICAL_ADDRESS WdfCommonBufferGetAlignedLogicalAddress(WDFCOMMONBUFFER);
void WdfObjectDelete(WDFOBJECT);
NTSTATUS WdfFdoQueryForInterface(WDFDEVICE,const GUID *,PINTERFACE,uint16_t,uint16_t,void *);
void WdfFdoInitSetFilter(PWDFDEVICE_INIT);
void WdfDeviceInitSetPnpPowerEventCallbacks(PWDFDEVICE_INIT,WDF_PNPPOWER_EVENT_CALLBACKS *);
NTSTATUS WdfDeviceCreate(PWDFDEVICE_INIT *,WDF_OBJECT_ATTRIBUTES *,WDFDEVICE *);
NTSTATUS WdfDriverCreate(PDRIVER_OBJECT,PUNICODE_STRING,WDF_OBJECT_ATTRIBUTES *,WDF_DRIVER_CONFIG *,void *);
WDFDRIVER WdfDeviceGetDriver(WDFDEVICE);
ULONG WdfCmResourceListGetCount(WDFCMRESLIST);
PCM_PARTIAL_RESOURCE_DESCRIPTOR WdfCmResourceListGetDescriptor(WDFCMRESLIST,ULONG);
NTSTATUS WdfDriverOpenParametersRegistryKey(WDFDRIVER,ACCESS_MASK,WDF_OBJECT_ATTRIBUTES *,WDFKEY *);
NTSTATUS WdfDeviceOpenRegistryKey(WDFDEVICE,ULONG,ACCESS_MASK,WDF_OBJECT_ATTRIBUTES *,WDFKEY *);
NTSTATUS WdfRegistryCreateKey(WDFKEY,PCUNICODE_STRING,ACCESS_MASK,ULONG,PULONG,WDF_OBJECT_ATTRIBUTES *,WDFKEY *);
PVOID WdfRegistryWdmGetHandle(WDFKEY);
NTSTATUS ZwFlushKey(PVOID);
extern int fake_registry_flush_fail, fake_registry_flush_calls;
extern int fake_mode_open_fail, fake_mode_write_fail, fake_mode_readback_bad, fake_mode_writes;
extern int fake_cold_budget, fake_budget_write_fail, fake_budget_readback_bad, fake_budget_writes;
extern ULONG fake_trial_lo, fake_trial_hi;
/* Mode 4: the operator's attempt identity and arming time (FILETIME halves). */
extern ULONG fake_attempt_lo, fake_attempt_hi, fake_arm_lo, fake_arm_hi;
extern int fake_attempt_missing;	/* bit 1..4: AttemptLo, AttemptHi, ArmLo, ArmHi absent */
/* The arm's policy: enum gu_unlock_policy, or the value absent. */
extern ULONG fake_attempt_policy, fake_auto_enabled;
extern int fake_attempt_policy_missing;
extern int fake_unlock_writes, fake_unlock_write_fail;
extern int fake_fail_device_create, fake_fail_lock, fake_fail_memory, fake_property_fail;
extern int fake_trace_write_fail, fake_token_flush_fail;
extern NTSTATUS fake_registry_flush_status;
extern int fake_journal_write_fail, fake_journal_flush_fail, fake_journal_committed;
extern int fake_token_persisted_budget, fake_token_persisted_mode;
extern int fake_sequence_write_fail, fake_trial_missing;
extern ULONG fake_trace_fail_event;
extern const char *fake_context_fail_name;
extern void (*fake_trace_on_write)(void);
extern void (*fake_before_handoff_write)(void);
extern unsigned fake_handoff_writes, fake_workitem_running;
extern unsigned fake_teardown_writes;
NTSTATUS WdfRegistryQueryULong(WDFKEY,PCUNICODE_STRING,PULONG);
NTSTATUS WdfRegistryAssignULong(WDFKEY,PCUNICODE_STRING,ULONG);
NTSTATUS WdfRegistryQueryValue(WDFKEY,PCUNICODE_STRING,ULONG,PVOID,PULONG,PULONG);
extern int fake_retry_write_fail,fake_retry_read_bad;
extern unsigned char fake_retry_committed[64];
void FakeRegistrySetBytes(const WCHAR *,const WCHAR *,ULONG,const void *,ULONG);
NTSTATUS WdfRegistryAssignValue(WDFKEY,PCUNICODE_STRING,ULONG,ULONG,PVOID);
void WdfRegistryClose(WDFKEY);
#define FAKE_PARAMETERS_PATH L"Services\\GpuUnlockPnp\\Parameters"
#define FAKE_SOFTWARE_PATH L"Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\0000"
#define FAKE_STATUS_PATH L"Enum\\PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\Device Parameters\\GpuUnlockStatus"
/* Last value written under path\name. 0 when found. */
int FakeRegistryValue(const WCHAR *path,const WCHAR *name,ULONG *number,char *bytes,ULONG *length);
NTSTATUS FakeAddDevice(WDFDEVICE);
WDF_PNPPOWER_EVENT_CALLBACKS *FakePnpCallbacks(WDFDEVICE);
void FakeCrashDiscard(WDFDEVICE);
void FakeDeleteFirstBuffer(WDFDEVICE);
/* The CPU memory behind a device-logical address, as a device with DMA
 * remapping would resolve it. NULL when no live owner buffer holds it. */
const void *FakeBufferAt(WDFDEVICE,uint64_t logical,size_t *remaining);
/* Complete a reset the fake left pending (mode 2 and 5). Returns 0 when one was. */
int FakeCompletePendingReset(NTSTATUS status);

WDFDEVICE FakeDevice(unsigned bus,unsigned address,const WCHAR *ids);
WDFDMAENABLER FakeEnabler(WDFDEVICE);
NTSTATUS FakeFill(WDFDEVICE);
NTSTATUS FakeFlush(WDFDEVICE);
extern int fake_fail_adapter, fake_fail_buffer, fake_live_buffers, fake_live_adapters;
extern NTSTATUS fake_common_buffer_status;
/* A test's own answer to one common-buffer request: the enabler asked, the
 * rounded length, the request (its range) and, in place, the address to
 * answer with. Nonzero is returned to the driver as the framework's status;
 * zero makes the buffer at *logical. NULL: fake_common_buffer_status, then
 * fake_next_logical, decide. fake_buffer_calls counts the requests made. */
typedef NTSTATUS (*FAKE_COMMON_BUFFER_HOOK)(WDFDMAENABLER,size_t,WDF_COMMON_BUFFER_CONFIG *,uint64_t *);
extern FAKE_COMMON_BUFFER_HOOK fake_common_buffer_hook;
extern unsigned fake_buffer_calls;
/* When nonzero, the creation of every DMA enabler of a device after the
 * first N fails. */
extern int fake_fail_enabler_after;
/* The framework's staged feature for an address range on a common buffer.
 * 0 (the laptop: the Windows feature store does not know the feature): a
 * request that carries a range is refused by the framework itself with
 * STATUS_INFO_LENGTH_MISMATCH, before any bus driver is asked. 1: accepted. */
extern int fake_kmdf_bounds;
NTSTATUS WdfCommonBufferCreate(WDFDMAENABLER,size_t,WDF_OBJECT_ATTRIBUTES *,WDFCOMMONBUFFER *);
/* Which kind of DMA enabler an object is: 0 packet/32-bit/version 3 (the
 * device's own), 1 scatter-gather/32-bit/version 3, 2 the reference port's
 * plain defaults. */
int FakeEnablerKind(WDFDMAENABLER);
/* The answer "the framework" gives one request of one kind of enabler with
 * one range: range 0 is 0x1000 to 0xffffffff, 1 below 4 GiB from nowhere in
 * particular, 2 no range (the plain call). A status is returned as is;
 * STATUS_SUCCESS with an address makes the buffer there. Zero for both lets
 * the plain model decide again. */
void FakeAnswer(int enabler,int range,NTSTATUS status,uint64_t address);
extern uint64_t fake_next_logical;
extern uint64_t fake_logical_stride;
extern int fake_peak_buffers, fake_mode_reads;
extern int fake_reset_mode, fake_reset_calls, fake_interface_refs;
extern int fake_fatal_reason, fake_fatal_armed_buffers;
/* OS model knobs for the provider tests. */
extern int fake_bus_available, fake_registry_mode, fake_pool_live, fake_config_writes;
extern int fake_registry_fail;
extern unsigned char fake_config[0x1000];
/* How much configuration space the bus answers with: 0x1000, or 0x100. */
extern ULONG fake_config_space;
extern void (*fake_on_reset_success)(void);
/* Every configuration write in the unlock suites: offset, length, value. */
#define FAKE_CONFIG_LOG 512
struct fake_config_write { ULONG Offset, Length, Value; };
extern struct fake_config_write fake_config_log[FAKE_CONFIG_LOG];
extern ULONG fake_config_log_count;
extern void (*fake_on_config_write)(ULONG Offset, ULONG Length, ULONG Value);
extern ULONG fake_config_write_fail_mask;
extern int fake_config_return_override_offset;
extern ULONG fake_config_return_override_length;
#include <setjmp.h>
extern jmp_buf fake_fatal_jump;
#endif
