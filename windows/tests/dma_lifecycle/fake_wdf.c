/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "wdf.h"
#include <stdlib.h>
#include <stdio.h>

enum { DEVICE, LOCK, MEMORY, ADAPTER, BUFFER, TIMER, WORKITEM };
struct fake_object {
    int kind, held;
    struct fake_object *parent, *child, *next;
    struct { const char *name; void *value; } contexts[4];
    EVT_WDF_OBJECT_CONTEXT_CLEANUP *cleanup;
    void *raw, *aligned;
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    int reset_refs;
	size_t bytes;
	uint64_t logical;
	unsigned bus, address, alignment, enablers;
	const WCHAR *ids;
	WDFDRIVER driver;
	WDF_DMA_ENABLER_CONFIG dma;
	WDF_TIMER_CONFIG timer;
	uint64_t due_us;
	int armed, queued, running;
	EVT_WDF_WORKITEM *work;
};
static int driver_object, *driver_handle=&driver_object;
int fake_fail_adapter, fake_fail_buffer, fake_live_buffers, fake_live_adapters;
NTSTATUS fake_common_buffer_status;
/* The answers a test gives to the driver's common-buffer requests. */
NTSTATUS (*fake_common_buffer_hook)(WDFDMAENABLER,size_t,WDF_COMMON_BUFFER_CONFIG *,uint64_t *);
unsigned fake_buffer_calls;
int fake_fail_enabler_after;
int fake_kmdf_bounds;
#ifdef GU_READINESS_ONLY
void (*fake_after_adapter_create)(void);
#endif
uint64_t fake_next_logical=0x12000000;
uint64_t fake_logical_stride=0x1000000;
int fake_peak_buffers;
int fake_fail_device_create, fake_fail_lock, fake_fail_memory, fake_property_fail=-1;
int fake_trace_write_fail, fake_token_flush_fail;
const char *fake_context_fail_name;
void (*fake_trace_on_write)(void);

static WDFOBJECT make(int kind,WDFOBJECT parent) {
	WDFOBJECT o=calloc(1,sizeof(*o)); assert(o);
	o->kind=kind; o->parent=parent;
	if(parent) { o->next=parent->child; parent->child=o; }
	return o;
}
static WDFOBJECT device_of(WDFOBJECT o) {
	while(o->kind!=DEVICE) { o=o->parent; assert(o); } return o;
}
static WDFOBJECT lock_of(WDFOBJECT o) {
	WDFOBJECT l=device_of(o)->child;
	while(l && l->kind!=LOCK) l=l->next;
	assert(l); return l;
}
void *FakeTypedContext(WDFOBJECT o,const char *name) {
    unsigned i; assert(o);
    for(i=0;i<4;i++) if(o->contexts[i].name && !strcmp(name,o->contexts[i].name)) return o->contexts[i].value;
    assert(!"missing typed context"); return NULL;
}
WDFDEVICE FakeDevice(unsigned bus,unsigned address,const WCHAR *ids) {
	WDFDEVICE d=make(DEVICE,NULL); d->bus=bus; d->address=address; d->ids=ids; d->driver=driver_handle; return d;
}
NTSTATUS WdfObjectAllocateContext(WDFOBJECT o,WDF_OBJECT_ATTRIBUTES *a,PVOID *p) {
    unsigned i;
    if(fake_context_fail_name && !strcmp(a->ContextName,fake_context_fail_name)) return STATUS_INSUFFICIENT_RESOURCES;
    for(i=0;i<4;i++) if(o->contexts[i].name && !strcmp(a->ContextName,o->contexts[i].name)) return STATUS_OBJECT_NAME_EXISTS;
    for(i=0;i<4 && o->contexts[i].name;i++) {} assert(i<4);
    o->contexts[i].name=a->ContextName;
    o->contexts[i].value=calloc(1,a->ContextSize); assert(o->contexts[i].value);
    if(p) *p=o->contexts[i].value;
    if(a->EvtCleanupCallback) o->cleanup=a->EvtCleanupCallback;
    return 0;
}
NTSTATUS WdfWaitLockCreate(WDF_OBJECT_ATTRIBUTES *a,WDFWAITLOCK *p) { if(fake_fail_lock)return STATUS_INSUFFICIENT_RESOURCES;*p=make(LOCK,a->ParentObject); return 0; }
NTSTATUS WdfMemoryCreate(WDF_OBJECT_ATTRIBUTES *a,int pool,ULONG tag,size_t n,WDFMEMORY *p,PVOID *v) {
	(void)pool; (void)tag;if(fake_fail_memory)return STATUS_INSUFFICIENT_RESOURCES; *p=make(MEMORY,a->ParentObject); (*p)->raw=calloc(1,n); assert((*p)->raw); *v=(*p)->raw; return 0;
}
NTSTATUS WdfWaitLockAcquire(WDFWAITLOCK o,void *timeout) { assert(!timeout && o->kind==LOCK && !o->held); o->held=1; return 0; }
void WdfWaitLockRelease(WDFWAITLOCK o) { assert(o->kind==LOCK && o->held); o->held=0; }
NTSTATUS WdfDeviceQueryProperty(WDFDEVICE d,DEVICE_REGISTRY_PROPERTY p,ULONG n,PVOID v,ULONG *got) {
	const void *src;
	size_t bytes;
	assert(d->kind==DEVICE);
	if((int)p==fake_property_fail){*got=0;return STATUS_NOT_SUPPORTED;}
	if(p==DevicePropertyHardwareID) { src=d->ids; bytes=(wcslen(d->ids)+2)*sizeof(WCHAR); }
	else if(p==DevicePropertyBusNumber) { src=&d->bus; bytes=sizeof(d->bus); }
	else { src=&d->address; bytes=sizeof(d->address); }
	*got=(ULONG)bytes;
	if(n<bytes) return STATUS_INSUFFICIENT_RESOURCES;
	if(p==DevicePropertyHardwareID) { memset(v,0,bytes); memcpy(v,src,bytes-sizeof(WCHAR)); }
	else memcpy(v,src,bytes);
	return 0;
}
void WdfDeviceSetAlignmentRequirement(WDFDEVICE d,ULONG a) { assert(a==4095); d->alignment=a; }
NTSTATUS WdfDmaEnablerCreate(WDFDEVICE d,WDF_DMA_ENABLER_CONFIG *c,WDF_OBJECT_ATTRIBUTES *a,WDFDMAENABLER *p) {
#ifdef GU_OBSERVER_ONLY
	assert(!"observer must never create a DMA enabler");
#endif
	assert(lock_of(d)->held && d->alignment==4095);
	/* Three kinds are made: the device's own enabler, packet, 32-bit, version 3,
	 * with the callbacks; and the two a device has only to be asked for
	 * buffers, scatter-gather with the same addressing, and the reference
	 * port's plain defaults, neither with callbacks. */
	if(c->EvtDmaEnablerFill)
		assert(c->Profile==WdfDmaProfilePacket && c->AddressWidthOverride==32 && c->WdmDmaVersionOverride==3 && c->EvtDmaEnablerFlush);
	else if(c->Profile==WdfDmaProfileScatterGather)
		assert(c->AddressWidthOverride==32 && c->WdmDmaVersionOverride==3 && !c->EvtDmaEnablerFlush);
	else
		assert(c->Profile==WdfDmaProfilePacket && !c->AddressWidthOverride && !c->WdmDmaVersionOverride && !c->EvtDmaEnablerFlush);
	*p=NULL;
	if(fake_fail_adapter) return STATUS_NOT_SUPPORTED;
	/* A test may allow only the first N enablers of a device. */
	if(fake_fail_enabler_after && d->enablers>=(unsigned)fake_fail_enabler_after) return STATUS_INSUFFICIENT_RESOURCES;
	d->enablers++;
	*p=make(ADAPTER,d); (*p)->dma=*c;
	assert(WdfObjectAllocateContext(*p,a,NULL)==0);
	++fake_live_adapters;
#ifdef GU_READINESS_ONLY
	if(fake_after_adapter_create) fake_after_adapter_create();
#endif
	return 0;
}
WDFDMAENABLER FakeEnabler(WDFDEVICE d) {
	/* The device's own enabler, the one with the callbacks; the two a device
	 * has only to be asked for buffers come later in the list and have none. */
	WDFOBJECT o=d ? d->child : NULL;
	while(o && !(o->kind==ADAPTER && o->dma.EvtDmaEnablerFill)) o=o->next; return o;
}
NTSTATUS FakeFill(WDFDEVICE d) { WDFOBJECT e=FakeEnabler(d); assert(e); return e->dma.EvtDmaEnablerFill(e); }
NTSTATUS FakeFlush(WDFDEVICE d) { WDFOBJECT e=FakeEnabler(d); assert(e); return e->dma.EvtDmaEnablerFlush(e); }
int FakeEnablerKind(WDFDMAENABLER e) {
	assert(e && e->kind==ADAPTER);
	if(e->dma.Profile==WdfDmaProfileScatterGather) return 1;
	return e->dma.AddressWidthOverride ? 0 : 2;
}
/* What "the framework" answers one request: by enabler kind and by range
 * (0 the range 0x1000 to 0xffffffff, 1 below 4 GiB from nowhere in
 * particular, 2 no range). A cell a test set is that answer: a status, or
 * STATUS_SUCCESS with an address. Cells a test left at zero let the plain
 * model decide: fake_common_buffer_status, fake_fail_buffer, then the next
 * address. */
static NTSTATUS fake_answer[3][3];
static uint64_t fake_place[3][3];
static int FakeRange(WDF_COMMON_BUFFER_CONFIG *c) {
	return c->MaximumAddress.QuadPart ? (c->MinimumAddress.QuadPart ? 0 : 1) : 2;
}
static NTSTATUS table_answer(WDFDMAENABLER e,WDF_COMMON_BUFFER_CONFIG *c,uint64_t *logical,int *plain) {
	int k=FakeEnablerKind(e), r=FakeRange(c);
	*plain=0;
	if(fake_answer[k][r]) return fake_answer[k][r];
	if(fake_place[k][r]) { *logical=fake_place[k][r]; return 0; }
	*plain=1;
	if (!NT_SUCCESS(fake_common_buffer_status)) return fake_common_buffer_status;
	if(fake_fail_buffer) return STATUS_INSUFFICIENT_RESOURCES;
	*logical=fake_next_logical;
	return 0;
}
void FakeAnswer(int enabler,int range,NTSTATUS status,uint64_t address) {
	assert(enabler>=0 && enabler<3 && range>=0 && range<3);
	fake_answer[enabler][range]=status; fake_place[enabler][range]=address;
}
NTSTATUS WdfCommonBufferCreateWithConfig(WDFDMAENABLER e,size_t n,WDF_COMMON_BUFFER_CONFIG *c,WDF_OBJECT_ATTRIBUTES *a,WDFCOMMONBUFFER *p) {
	WDFOBJECT b;
	uint64_t where=fake_next_logical;
	NTSTATUS status=0;
	int plain=0;
#ifdef GU_READINESS_ONLY
	assert(!"readiness probe must never allocate a DMA buffer");
#endif
	assert(e->kind==ADAPTER && lock_of(e)->held && a && a->EvtCleanupCallback);
	/* Page alignment, and a range of 0x1000 to 0xffffffff, or none: the
	 * requests of pnp_dma.c. */
	assert(c->AlignmentRequirement==4095);
	assert(c->MinimumAddress.QuadPart==0 || c->MinimumAddress.QuadPart==4096);
	assert(c->MaximumAddress.QuadPart==0 || c->MaximumAddress.QuadPart==0xffffffffLL);
	assert(c->MaximumAddress.QuadPart || !c->MinimumAddress.QuadPart);
	assert(n && !(n&4095));
	++fake_buffer_calls;
	/* The framework's gate for a range on a common buffer, as on the laptop:
	 * off, it refuses the request itself and no bus driver is asked. */
	if(!fake_kmdf_bounds && c->MaximumAddress.QuadPart) return STATUS_INFO_LENGTH_MISMATCH;
	/* A test's own hook decides; else the answer table, else the plain model. */
	status=fake_common_buffer_hook ? fake_common_buffer_hook(e,n,c,&where) : table_answer(e,c,&where,&plain);
	if(!NT_SUCCESS(status)) return status;
	b=make(BUFFER,e); assert(WdfObjectAllocateContext(b,a,NULL)==0); b->raw=malloc(n+4095); assert(b->raw);
	b->aligned=(void *)(((uintptr_t)b->raw+4095)&~(uintptr_t)4095);
	b->bytes=n; b->logical=where;
	if(plain) fake_next_logical+=fake_logical_stride ? fake_logical_stride : n;
	memset(b->aligned,0xa5,n); *p=b; ++fake_live_buffers;
	if(fake_live_buffers>fake_peak_buffers) fake_peak_buffers=fake_live_buffers;
	return 0;
}
/* The plain call: no configuration structure, so no gate; the alignment is
 * the requirement the device set before its first DMA enabler. */
NTSTATUS WdfCommonBufferCreate(WDFDMAENABLER e,size_t n,WDF_OBJECT_ATTRIBUTES *a,WDFCOMMONBUFFER *p) {
	WDF_COMMON_BUFFER_CONFIG c;
	assert(e->kind==ADAPTER && e->parent && e->parent->alignment==4095);
	memset(&c,0,sizeof(c)); c.AlignmentRequirement=e->parent->alignment;
	return WdfCommonBufferCreateWithConfig(e,n,&c,a,p);
}
PVOID WdfCommonBufferGetAlignedVirtualAddress(WDFCOMMONBUFFER b) { assert(b->kind==BUFFER); return b->aligned; }
PHYSICAL_ADDRESS WdfCommonBufferGetAlignedLogicalAddress(WDFCOMMONBUFFER b) { PHYSICAL_ADDRESS p={(int64_t)b->logical}; assert(b->kind==BUFFER); return p; }
void WdfObjectDelete(WDFOBJECT o) {
	WDFOBJECT *link;
    unsigned i;
#ifdef GU_OBSERVER_ONLY
	/* Match WDF's child-before-parent cleanup and timer rundown semantics.
	 * Timer parents are state locks, so the lock remains valid while drained. */
	if(o->kind==TIMER) { WdfTimerStop(o,TRUE); --fake_live_timers; }
	while(o->child) WdfObjectDelete(o->child);
#endif
#ifdef GU_READINESS_ONLY
	/* Real WDF cleans up children before the device context cleanup. */
	while(o->child) WdfObjectDelete(o->child);
#endif
    if(o->cleanup) o->cleanup(o);
	if(o->kind==BUFFER) { assert(lock_of(o)->held); --fake_live_buffers; }
	if(o->kind==ADAPTER) { assert(!o->child); --fake_live_adapters; assert(o->parent->enablers); o->parent->enablers--; }
	while(o->child) WdfObjectDelete(o->child);
	if(o->parent) { link=&o->parent->child; while(*link!=o) { assert(*link); link=&(*link)->next; } *link=o->next; }
	for(i=0;i<4;i++) free(o->contexts[i].value); free(o->raw); free(o);
}

#ifdef GU_OBSERVER_ONLY
extern uint64_t fake_clock_us;
int fake_fail_timer_after=-1, fake_live_timers, fake_timer_starts, fake_timer_callbacks;
NTSTATUS WdfTimerCreate(WDF_TIMER_CONFIG *c,WDF_OBJECT_ATTRIBUTES *a,WDFTIMER *out) {
	*out=NULL;
	assert(a->ParentObject->kind==LOCK && a->ExecutionLevel==WdfExecutionLevelPassive);
	assert(c->Period==0 && !c->AutomaticSerialization && c->EvtTimerFunc);
	if(fake_fail_timer_after==0) return STATUS_INSUFFICIENT_RESOURCES;
	if(fake_fail_timer_after>0) --fake_fail_timer_after;
	*out=make(TIMER,a->ParentObject); (*out)->timer=*c;
	assert(WdfObjectAllocateContext(*out,a,NULL)==0);
	++fake_live_timers; return STATUS_SUCCESS;
}
BOOLEAN WdfTimerStart(WDFTIMER t,LONGLONG due) {
	BOOLEAN previous=(BOOLEAN)t->armed;
	assert(t->kind==TIMER && due<0 && !t->running); /* no self-rearm */
	t->due_us=fake_clock_us+(uint64_t)(-due)/10;
	t->armed=1; ++fake_timer_starts; return previous;
}
static void timer_deliver(WDFTIMER t) {
	assert(t->kind==TIMER && !t->running && !t->parent->held);
	t->armed=t->queued=0; t->running=1; ++fake_timer_callbacks;
	t->timer.EvtTimerFunc(t);
	t->running=0;
}
BOOLEAN WdfTimerStop(WDFTIMER t,BOOLEAN wait) {
	BOOLEAN previous=(BOOLEAN)t->armed;
	assert(t->kind==TIMER && wait && !t->running && !t->parent->held);
	t->armed=0;
	/* A queued callback may still run during Stop(TRUE), which must drain it.
	 * Production has already closed admission before entering this call. */
	if(t->queued) timer_deliver(t);
	return previous;
}
int FakeFireTimers(WDFDEVICE d) {
	WDFOBJECT lock,t;
	int fired=0;
	for(lock=d->child;lock;lock=lock->next) if(lock->kind==LOCK)
		for(t=lock->child;t;t=t->next) if(t->kind==TIMER && t->armed && t->due_us<=fake_clock_us) {
			timer_deliver(t); ++fired;
		}
	return fired;
}
void FakeQueueTimers(WDFDEVICE d) {
	WDFOBJECT lock,t;
	for(lock=d->child;lock;lock=lock->next) if(lock->kind==LOCK)
		for(t=lock->child;t;t=t->next) if(t->kind==TIMER && t->armed) { t->armed=0; t->queued=1; }
}
int FakeArmedTimers(WDFDEVICE d) {
	WDFOBJECT lock,t;
	int armed=0;
	for(lock=d->child;lock;lock=lock->next) if(lock->kind==LOCK)
		for(t=lock->child;t;t=t->next) if(t->kind==TIMER && (t->armed||t->queued)) ++armed;
	return armed;
}
#endif

/* Pool behind the driver's tags. Successful teardown must leave no block. */
int fake_pool_live;
void *ExAllocatePool2(uint64_t flags,size_t bytes,ULONG tag) {
	void *p; (void)flags; assert(tag=='tGuP'); p=calloc(1,bytes); assert(p); ++fake_pool_live; return p;
}
void ExFreePoolWithTag(void *memory,ULONG tag) { (void)tag; assert(memory && fake_pool_live>0); --fake_pool_live; free(memory); }

/* Reset interface and driver entry model. These are fake OS callbacks, not GPU
 * emulation. Mode 0 unsupported; 1 immediate success; 2 pending completion;
 * 3 request failure; 4 completion failure; 5 timeout; 6 duplicate completion;
 * 7 STATUS_SUCCESS without callback; 8 STATUS_TIMEOUT returned as request status.
 * A successful completion first runs fake_on_reset_success, so a test can apply
 * the device model's reset effects before the waiter looks at the device. */
int fake_reset_mode, fake_reset_calls, fake_interface_refs;
int fake_fatal_reason, fake_fatal_armed_buffers;
int fake_bus_available=1, fake_registry_mode=2, fake_config_writes, fake_mode_reads;
int fake_mode_open_fail, fake_mode_write_fail, fake_mode_readback_bad, fake_mode_writes;
int fake_cold_budget=1, fake_budget_write_fail, fake_budget_readback_bad, fake_budget_writes;
ULONG fake_trial_lo=77, fake_trial_hi=88;
ULONG fake_attempt_lo, fake_attempt_hi, fake_arm_lo, fake_arm_hi, fake_attempt_policy, fake_auto_enabled;
int fake_attempt_missing, fake_unlock_writes, fake_unlock_write_fail, fake_attempt_policy_missing;
int fake_registry_fail;
unsigned char fake_config[0x1000];
ULONG fake_config_space=0x1000;
struct fake_config_write fake_config_log[FAKE_CONFIG_LOG];
ULONG fake_config_log_count;
void (*fake_on_config_write)(ULONG,ULONG,ULONG);
ULONG fake_config_write_fail_mask;
int fake_config_return_override_offset = -1;
ULONG fake_config_return_override_length;
int fake_fail_work_item;
void (*fake_on_reset_success)(void);
jmp_buf fake_fatal_jump;
/* Mode 2 completes inside the wait; mode 5 stays pending there and is
 * kept so a test can deliver its completion late. */
static FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS *pending_reset, *late_reset;
static WDF_DRIVER_CONFIG driver_config;
static void reset_ref(PVOID v) { WDFDEVICE d=v; ++d->reset_refs; ++fake_interface_refs; }
static void reset_deref(PVOID v) { WDFDEVICE d=v; assert(d->reset_refs); --d->reset_refs; --fake_interface_refs; }
static ULONG bus_get(PVOID context,ULONG which,PVOID buffer,ULONG offset,ULONG length) {
	(void)context; assert(which==PCI_WHICHSPACE_CONFIG);
	if(offset>0x1000 || length>0x1000-offset || !buffer) return 0;
	/* A bus without extended configuration access answers a longer request
	 * with what it has, as the owner of a 256-byte device does. */
	if(length>fake_config_space-offset) length=fake_config_space-offset;
	memcpy(buffer,fake_config+offset,length); return length;
}
#ifdef GU_UNLOCK_TESTS
/* The device accepts every configuration write of 2 or 4 bytes and records
 * it. Bit (offset/2) of fake_config_write_fail_mask makes one a lost write:
 * accepted, but the register keeps its value. */
static ULONG config_bus_set(PVOID context,ULONG which,PVOID buffer,ULONG offset,ULONG length) {
	ULONG value=0; unsigned char *bytes=buffer; ULONG i;
	(void)context;
	if(!(which==PCI_WHICHSPACE_CONFIG && buffer && (length==2 || length==4) && !(offset&(length-1)) &&
	     offset<=fake_config_space && length<=fake_config_space-offset)) {
		extern const char *fake_unlock_case(void);
		fprintf(stderr,"configuration write at %#x (%lu bytes) refused by the bus model (%#x bytes); case '%s'\n",
			(unsigned)offset,(unsigned long)length,(unsigned)fake_config_space,fake_unlock_case());
	}
	assert(which==PCI_WHICHSPACE_CONFIG && buffer && (length==2 || length==4) && !(offset&(length-1)));
	assert(offset<=fake_config_space && length<=fake_config_space-offset);
	memcpy(&value,buffer,length);
	++fake_config_writes;
	if(fake_config_log_count<FAKE_CONFIG_LOG) {
		fake_config_log[fake_config_log_count].Offset=offset;
		fake_config_log[fake_config_log_count].Length=length;
		fake_config_log[fake_config_log_count].Value=value;
	}
	++fake_config_log_count;
	if(!(offset<0x40 && (fake_config_write_fail_mask & (1u<<(offset/2)))))
		for(i=0;i<length;i++) fake_config[offset+i]=bytes[i];
	if(fake_on_config_write) fake_on_config_write(offset,length,value);
	if((int)offset==fake_config_return_override_offset) return fake_config_return_override_length;
	return length;
}
#endif
static ULONG bus_set(PVOID context,ULONG which,PVOID buffer,ULONG offset,ULONG length) {
	#ifdef GU_MSE_ONLY
	extern ULONG FakeMseBusSet(PVOID,ULONG,PVOID,ULONG,ULONG);
	return FakeMseBusSet(context,which,buffer,offset,length);
	#elif defined(GU_UNLOCK_TESTS)
	return config_bus_set(context,which,buffer,offset,length);
	#else
	(void)context; (void)which; (void)buffer; (void)offset; (void)length;
	/* Production code has no configuration write path at all. */
	++fake_config_writes; assert(!"configuration space write attempted"); return 0;
	#endif
}
static void reset_complete(FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS *p,NTSTATUS status) {
	if(status==STATUS_SUCCESS && fake_on_reset_success) fake_on_reset_success();
	p->DeviceResetCompletion(status,p->CompletionContext);
}
static NTSTATUS reset_device(PVOID v,DEVICE_RESET_TYPE type,ULONG flags,PVOID params) {
    WDFDEVICE d=v;
    FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS *p=params;
    /* The outcome is fixed when the request is made: a test hook that runs
     * inside the completion may already aim the next request differently. */
    int mode=fake_reset_mode;
    assert(d->reset_refs && type==FunctionLevelDeviceReset && !flags);
    assert(p && p->Size==sizeof(*p) && p->DeviceResetCompletion);
    /* Entry reset precedes all allocations; shutdown reset retains them. */
    ++fake_reset_calls;
    if(mode==3) return STATUS_DEVICE_HUNG;
    if(mode==8) return STATUS_TIMEOUT;
    if(mode==5) { late_reset=p; return STATUS_PENDING; }
    if(mode==7) return STATUS_SUCCESS;
    if(mode==2) { pending_reset=p; return STATUS_PENDING; }
    reset_complete(p,mode==4 ? STATUS_DEVICE_HUNG : STATUS_SUCCESS);
    if(mode==6) p->DeviceResetCompletion(STATUS_SUCCESS,p->CompletionContext);
    return STATUS_SUCCESS;
}
int FakeCompletePendingReset(NTSTATUS status) {
	FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS *p=pending_reset ? pending_reset : late_reset;
	if(!p) return 0;
	if(p==pending_reset) pending_reset=NULL; else late_reset=NULL;
	reset_complete(p,status); return 1;
}
NTSTATUS WdfFdoQueryForInterface(WDFDEVICE d,const GUID *guid,PINTERFACE out,uint16_t size,uint16_t version,void *data) {
	assert(!data);
	if(guid->Data1==0x496b8280) {	/* GUID_BUS_INTERFACE_STANDARD */
		BUS_INTERFACE_STANDARD *b=(void *)out;
		assert(size==sizeof(*b) && version==1);
		if(!fake_bus_available) return STATUS_NOT_SUPPORTED;
		memset(b,0,sizeof(*b)); b->Size=sizeof(*b); b->Version=1; b->Context=d;
		b->InterfaceReference=reset_ref; b->InterfaceDereference=reset_deref;
		b->GetBusData=bus_get; b->SetBusData=bus_set;
		#ifdef GU_MSE_ONLY
		{ extern int fake_mse_no_set_bus; if(fake_mse_no_set_bus) b->SetBusData=NULL; }
		#endif
		reset_ref(d); return 0;
	}
	{
		DEVICE_RESET_INTERFACE_STANDARD *r=(void *)out;
#if defined(GU_OBSERVER_ONLY) || (defined(GU_READINESS_ONLY) && !defined(GU_RESET_PROBE_ONLY))
		assert(!"observer must never query a reset interface");
#endif
		assert(guid->Data1==0x649fdf26 && size==sizeof(*r) && version==1);
		if(!fake_reset_mode) return STATUS_NOT_SUPPORTED;
		memset(r,0,sizeof(*r)); r->Size=sizeof(*r); r->Version=1; r->Context=d;
		r->InterfaceReference=reset_ref; r->InterfaceDereference=reset_deref;
		r->SupportedResetTypes=1u<<FunctionLevelDeviceReset; r->DeviceReset=reset_device;
		reset_ref(d); return 0;
	}
}
NTSTATUS KeWaitForSingleObject(KEVENT *e,int reason,int mode,int alert,LARGE_INTEGER *timeout) {
    (void)reason;(void)mode; assert(!alert && timeout->QuadPart==-50000000LL);
    if(pending_reset) {
        FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS *p=pending_reset; pending_reset=NULL;
        reset_complete(p,STATUS_SUCCESS);
    }
	return e->signaled ? STATUS_SUCCESS : STATUS_TIMEOUT;
}
DECLSPEC_NORETURN void KeBugCheckEx(ULONG code,ULONG_PTR reason,ULONG_PTR device,ULONG_PTR status,ULONG_PTR count) {
    (void)status;(void)count; assert(code==0xE2475501u && device);
    fake_fatal_reason=(int)reason; fake_fatal_armed_buffers=fake_live_buffers;
    longjmp(fake_fatal_jump,1);
}
void WdfFdoInitSetFilter(PWDFDEVICE_INIT init) { init->filter=1; }
void WdfDeviceInitSetPnpPowerEventCallbacks(PWDFDEVICE_INIT init,WDF_PNPPOWER_EVENT_CALLBACKS *c) { init->callbacks=*c; }
NTSTATUS WdfDeviceCreate(PWDFDEVICE_INIT *init,WDF_OBJECT_ATTRIBUTES *a,WDFDEVICE *d) {
	assert((*init)->filter && a->ExecutionLevel==WdfExecutionLevelPassive);
	if(fake_fail_device_create)return STATUS_INSUFFICIENT_RESOURCES;
	*d=(*init)->Device; (*d)->pnp=(*init)->callbacks;
	assert(WdfObjectAllocateContext(*d,a,NULL)==0); *init=NULL; return 0;
}
NTSTATUS WdfDriverCreate(PDRIVER_OBJECT object,PUNICODE_STRING registry,WDF_OBJECT_ATTRIBUTES *a,WDF_DRIVER_CONFIG *c,void *handle) {
    (void)object;(void)registry; assert(!a && handle); driver_config=*c; *(WDFDRIVER *)handle=driver_handle; return 0;
}
WDFDRIVER WdfDeviceGetDriver(WDFDEVICE d) { assert(d->kind==DEVICE); return d->driver; }
NTSTATUS FakeAddDevice(WDFDEVICE d) { WDFDEVICE_INIT init={0}; init.Device=d; assert(driver_config.EvtDriverDeviceAdd); return driver_config.EvtDriverDeviceAdd(NULL,&init); }
WDF_PNPPOWER_EVENT_CALLBACKS *FakePnpCallbacks(WDFDEVICE d) { return &d->pnp; }

/* Work items, parented to a device and queued until the test runs them. A
 * callback may delete its own item; the queue is walked again after each. */
NTSTATUS WdfWorkItemCreate(WDF_WORKITEM_CONFIG *c,WDF_OBJECT_ATTRIBUTES *a,WDFWORKITEM *item) {
	WDFOBJECT o;
	assert(c->EvtWorkItemFunc && !c->AutomaticSerialization);
	/* The parent owns lifetime only. Tests can interleave PnP release with
	 * the unsynchronized work item; this model supplies no callback lock. */
	assert(a->ParentObject && a->ParentObject->kind==DEVICE && a->ContextSize==0);
	*item=NULL;
	if(fake_fail_work_item) return STATUS_INSUFFICIENT_RESOURCES;
	o=make(WORKITEM,a->ParentObject); o->work=c->EvtWorkItemFunc; *item=o; return 0;
}
void WdfWorkItemEnqueue(WDFWORKITEM item) { assert(item && item->kind==WORKITEM && !item->queued); item->queued=1; }
WDFOBJECT WdfWorkItemGetParentObject(WDFWORKITEM item) { assert(item && item->kind==WORKITEM); return item->parent; }
static WDFOBJECT queued_work(WDFDEVICE d) {
	WDFOBJECT o;
	for(o=d->child;o;o=o->next) if(o->kind==WORKITEM && o->queued) return o;
	return NULL;
}
int FakeQueuedWorkItems(WDFDEVICE d) {
	WDFOBJECT o; int n=0;
	for(o=d->child;o;o=o->next) if(o->kind==WORKITEM && o->queued) ++n;
	return n;
}
int FakeRunWorkItems(WDFDEVICE d) {
	WDFOBJECT o; int ran=0;
	while((o=queued_work(d))) {
		EVT_WDF_WORKITEM *work=o->work;
		o->queued=0; o->running=1; ++ran;
		fake_workitem_running=1;
		work(o);
		fake_workitem_running=0;
	}
	return ran;
}

/* Resources and registry, as the provider uses them. */
ULONG WdfCmResourceListGetCount(WDFCMRESLIST list) { return list->count; }
PCM_PARTIAL_RESOURCE_DESCRIPTOR WdfCmResourceListGetDescriptor(WDFCMRESLIST list,ULONG index) {
	assert(list && index<list->count); return &list->items[index];
}

#define FAKE_VALUE_MAX 256
void (*fake_before_handoff_write)(void);
unsigned fake_handoff_writes, fake_workitem_running;
unsigned fake_teardown_writes;
struct fake_value { const WCHAR *path, *name; ULONG type, number, length; unsigned char *bytes; };
static struct fake_value fake_values[FAKE_VALUE_MAX];
static int fake_value_count;
struct fake_key { int closed; WCHAR *path; ACCESS_MASK access; };
static WCHAR *dup_wstr(const WCHAR *text) {
	size_t bytes=(wcslen(text)+1)*sizeof(WCHAR); WCHAR *copy=malloc(bytes); assert(copy); memcpy(copy,text,bytes); return copy;
}
static WDFKEY key_open(const WCHAR *path,ACCESS_MASK access) {
	struct fake_key *k=calloc(1,sizeof(*k)); assert(k); k->path=dup_wstr(path); k->access=access; return k;
}
static void key_check(WDFKEY key) { assert(key && !key->closed); }
static struct fake_value *value_find(WDFKEY key,PCUNICODE_STRING name) {
	int i; key_check(key);
	for(i=0;i<fake_value_count;i++) if(!wcscmp(fake_values[i].path,key->path) && !wcscmp(fake_values[i].name,name->Buffer)) return &fake_values[i];
	return NULL;
}
static struct fake_value *value_put(WDFKEY key,PCUNICODE_STRING name) {
	struct fake_value *v=value_find(key,name);
	if(!v) { assert(fake_value_count<FAKE_VALUE_MAX); v=&fake_values[fake_value_count++]; v->path=dup_wstr(key->path); v->name=dup_wstr(name->Buffer); }
	free(v->bytes); v->bytes=NULL; return v;
}
NTSTATUS WdfDriverOpenParametersRegistryKey(WDFDRIVER driver,ACCESS_MASK access,WDF_OBJECT_ATTRIBUTES *a,WDFKEY *key) {
	assert(driver==driver_handle && (access==KEY_QUERY_VALUE || access==(KEY_QUERY_VALUE|KEY_SET_VALUE)) && !a);
	if(fake_mode_open_fail) return STATUS_ACCESS_DENIED;
	*key=key_open(FAKE_PARAMETERS_PATH,access); return 0;
}
NTSTATUS WdfDeviceOpenRegistryKey(WDFDEVICE d,ULONG type,ACCESS_MASK access,WDF_OBJECT_ATTRIBUTES *a,WDFKEY *key) {
	WCHAR path[512]; int n;
	assert(d->kind==DEVICE && !a);
	/* Observed Windows API scope: DEVICE returns Device Parameters. An
	 * explicit extra component in the writer must not be hidden by this fake. */
	if(fake_registry_fail) return STATUS_ACCESS_DENIED;
	if(type==PLUGPLAY_REGKEY_DEVICE)
		n=swprintf(path,512,L"Enum\\%ls\\Device Parameters",d->ids);
	else {
		assert(type==PLUGPLAY_REGKEY_DRIVER);
		n=swprintf(path,512,L"%ls",FAKE_SOFTWARE_PATH);
	}
	assert(n>0 && n<512);
	*key=key_open(path,access); return 0;
}
NTSTATUS WdfRegistryCreateKey(WDFKEY parent,PCUNICODE_STRING name,ACCESS_MASK access,ULONG options,PULONG disposition,WDF_OBJECT_ATTRIBUTES *a,WDFKEY *key) {
	WCHAR path[600]; int n;
	assert((access==KEY_SET_VALUE || access==KEY_CREATE_SUB_KEY || access==(KEY_SET_VALUE|KEY_QUERY_VALUE)) && options==REG_OPTION_NON_VOLATILE && !a);
	key_check(parent);
	if(!(parent->access & KEY_CREATE_SUB_KEY)) return STATUS_ACCESS_DENIED;
	n=swprintf(path,600,L"%ls\\%ls",parent->path,name->Buffer); assert(n>0 && n<600);
	*key=key_open(path,access); if(disposition) *disposition=0; return 0;
}
void WdfRegistryClose(WDFKEY key) { key_check(key); key->closed=1; }
int fake_registry_flush_fail, fake_registry_flush_calls;
NTSTATUS fake_registry_flush_status;
int fake_journal_write_fail, fake_journal_flush_fail, fake_journal_committed;
int fake_token_persisted_budget=-1, fake_token_persisted_mode=-1;
int fake_sequence_write_fail, fake_trial_missing;
ULONG fake_trace_fail_event;
static int fake_journal_pending;
PVOID WdfRegistryWdmGetHandle(WDFKEY key) { key_check(key); return key; }
NTSTATUS ZwFlushKey(PVOID handle) {
    WDFKEY key=handle; key_check(key); ++fake_registry_flush_calls;
    assert(key->access & KEY_SET_VALUE);
    assert(key->access & KEY_QUERY_VALUE);
    if(fake_registry_flush_status!=STATUS_SUCCESS)return fake_registry_flush_status;
    if(fake_token_flush_fail && fake_budget_writes && !wcscmp(key->path,FAKE_PARAMETERS_PATH))return STATUS_ACCESS_DENIED;
    if(fake_journal_flush_fail && !wcscmp(key->path,FAKE_STATUS_PATH))return STATUS_ACCESS_DENIED;
    if(fake_registry_flush_fail)return STATUS_ACCESS_DENIED;
    if(!wcscmp(key->path,FAKE_PARAMETERS_PATH) && fake_budget_writes) {
        fake_token_persisted_budget=fake_cold_budget;fake_token_persisted_mode=fake_registry_mode;
    }
    if(!wcscmp(key->path,FAKE_STATUS_PATH) && fake_journal_pending)fake_journal_committed=1;
    if(!wcscmp(key->path,FAKE_PARAMETERS_PATH) && fake_attempt_policy==4) {
        ULONG length=64;
        (void)FakeRegistryValue(FAKE_PARAMETERS_PATH,L"BootRetryJournal",NULL,(char *)fake_retry_committed,&length);
    }
    return STATUS_SUCCESS;
}
NTSTATUS WdfRegistryQueryULong(WDFKEY key,PCUNICODE_STRING name,PULONG value) {
	struct fake_value *v;
	key_check(key);
	if(!(key->access & KEY_QUERY_VALUE)) return STATUS_ACCESS_DENIED;
	/* The operator's Parameters\Mode comes from the test knob. */
	if(!wcscmp(key->path,FAKE_PARAMETERS_PATH) && !wcscmp(name->Buffer,L"Mode")) {
		++fake_mode_reads;
		if(fake_registry_mode<0 || (fake_mode_readback_bad==2 && fake_mode_writes)) return STATUS_OBJECT_NAME_NOT_FOUND;
		*value=(ULONG)(fake_mode_readback_bad && fake_mode_writes ? 3 : fake_registry_mode); return 0;
	}
	if(!wcscmp(key->path,FAKE_PARAMETERS_PATH)) {
		if(!wcscmp(name->Buffer,L"ColdLoadsRemaining")) {
			if(fake_cold_budget<0) return STATUS_OBJECT_NAME_NOT_FOUND;
			*value=(ULONG)(fake_budget_readback_bad && fake_budget_writes ? 2 : fake_cold_budget);return 0;
		}
		if(!wcscmp(name->Buffer,L"ColdTrialLo")) { if(fake_trial_missing==1)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_trial_lo;return 0; }
		if(!wcscmp(name->Buffer,L"ColdTrialHi")) { if(fake_trial_missing==2)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_trial_hi;return 0; }
		/* The operator's attempt identity and arming time come from knobs too. */
		if(!wcscmp(name->Buffer,L"AttemptLo")) { if(fake_attempt_missing&1)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_attempt_lo;return 0; }
		if(!wcscmp(name->Buffer,L"AttemptHi")) { if(fake_attempt_missing&2)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_attempt_hi;return 0; }
		if(!wcscmp(name->Buffer,L"ArmLo")) { if(fake_attempt_missing&4)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_arm_lo;return 0; }
		if(!wcscmp(name->Buffer,L"ArmHi")) { if(fake_attempt_missing&8)return STATUS_OBJECT_NAME_NOT_FOUND;*value=fake_arm_hi;return 0; }
		if(!wcscmp(name->Buffer,L"AutoBootEnabled")) { *value=fake_auto_enabled; return 0; }
		/* The policy the operator chose when arming; absent by default. */
		if(!wcscmp(name->Buffer,L"AttemptPolicy")) {
			if(fake_attempt_policy_missing)return STATUS_OBJECT_NAME_NOT_FOUND;
			*value=fake_attempt_policy;return 0;
		}
	}
	v=value_find(key,name);
	if(!v || v->type!=REG_DWORD) return STATUS_OBJECT_NAME_NOT_FOUND;
	*value=v->number; return 0;
}
NTSTATUS WdfRegistryAssignULong(WDFKEY key,PCUNICODE_STRING name,ULONG value) {
	struct fake_value *v;
	key_check(key); if(!(key->access & KEY_SET_VALUE)) return STATUS_ACCESS_DENIED;
    if(fake_sequence_write_fail && !wcscmp(name->Buffer,L"ColdTraceSequence"))return STATUS_ACCESS_DENIED;
	if(!wcscmp(key->path,FAKE_PARAMETERS_PATH) && !wcscmp(name->Buffer,L"ColdLoadsRemaining")) {
		++fake_budget_writes;if(fake_budget_write_fail) return STATUS_ACCESS_DENIED;
		fake_cold_budget=(int)value;
	}
	if(!wcscmp(key->path,FAKE_PARAMETERS_PATH) && !wcscmp(name->Buffer,L"Mode")) {
		++fake_mode_writes;
		if(fake_mode_write_fail) return STATUS_ACCESS_DENIED;
		fake_registry_mode=(int)value;
	}
	v=value_put(key,name);
	v->type=REG_DWORD; v->number=value; v->length=0; return 0;
}
int fake_retry_write_fail,fake_retry_read_bad;
unsigned char fake_retry_committed[64];
void FakeRegistrySetBytes(const WCHAR *path,const WCHAR *name,ULONG type,const void *data,ULONG length) {
    WDFKEY key=key_open(path,KEY_QUERY_VALUE|KEY_SET_VALUE);UNICODE_STRING n;
    RtlInitUnicodeString(&n,name);assert(WdfRegistryAssignValue(key,&n,type,length,(PVOID)data)==0);WdfRegistryClose(key);
}

NTSTATUS WdfRegistryQueryValue(WDFKEY key,PCUNICODE_STRING name,ULONG capacity,PVOID data,PULONG length,PULONG type) {
    struct fake_value *v;key_check(key);
    if(!(key->access&KEY_QUERY_VALUE))return STATUS_ACCESS_DENIED;
    v=value_find(key,name);if(!v)return STATUS_OBJECT_NAME_NOT_FOUND;
    if(length)*length=v->length;if(type)*type=v->type;
    if(capacity<v->length)return (NTSTATUS)0xc0000023;
    if(data && v->bytes)memcpy(data,v->bytes,v->length);
    if(fake_retry_read_bad && !wcscmp(name->Buffer,L"BootRetryJournal") && data && v->length)((unsigned char *)data)[0]^=1;
    return STATUS_SUCCESS;
}
NTSTATUS WdfRegistryAssignValue(WDFKEY key,PCUNICODE_STRING name,ULONG type,ULONG length,PVOID data) {
	struct fake_value *v;
    if(fake_retry_write_fail && !wcscmp(name->Buffer,L"BootRetryJournal"))return STATUS_ACCESS_DENIED;
	if(!wcscmp(key->path,FAKE_STATUS_PATH) && !wcscmp(name->Buffer,L"PciTeardownRecord")) ++fake_teardown_writes;
#ifdef GU_UNLOCK_TESTS
	if(!wcscmp(key->path,FAKE_STATUS_PATH) && !wcscmp(name->Buffer,L"PciHandoffRecord")) {
		extern int FakeOsRangeLive(const void *,size_t);
		++fake_handoff_writes;
		if(fake_before_handoff_write) fake_before_handoff_write();
		assert(FakeOsRangeLive(data,length) && "registry copy from released handoff allocation");
	}
#endif
    if(!wcscmp(key->path,FAKE_STATUS_PATH) &&
       (!wcscmp(name->Buffer,L"Trial1") || !wcscmp(name->Buffer,L"Trial2"))) {
        if(fake_journal_write_fail==1)return STATUS_ACCESS_DENIED;
        fake_journal_pending=1;
    }
    if(fake_journal_write_fail==2 && !wcscmp(key->path,FAKE_STATUS_PATH) && !wcscmp(name->Buffer,L"ColdRecord"))return STATUS_ACCESS_DENIED;
    if(!wcscmp(key->path,FAKE_STATUS_PATH) && !wcscmp(name->Buffer,L"UnlockRecord")) {
        ++fake_unlock_writes;
        if(fake_unlock_write_fail)return STATUS_ACCESS_DENIED;
    }
    /* GSTP v1 latest event begins at byte 2144; avoid linking model code to
     * the provider's ABI header in historical diagnostic suites. */
    if(fake_trace_fail_event && length==2176 && !wcscmp(key->path,FAKE_PARAMETERS_PATH) &&
       ((const ULONG *)data)[2144/4]==fake_trace_fail_event)return STATUS_ACCESS_DENIED;
	if(fake_trace_write_fail && !wcscmp(key->path,FAKE_PARAMETERS_PATH) && !wcsncmp(name->Buffer,L"Startup",7))return STATUS_ACCESS_DENIED;
	if(fake_trace_on_write && !wcscmp(key->path,FAKE_PARAMETERS_PATH) && !wcsncmp(name->Buffer,L"Startup",7)) {
		void (*hook)(void)=fake_trace_on_write;fake_trace_on_write=NULL;hook();
	}
	key_check(key); if(!(key->access & KEY_SET_VALUE)) return STATUS_ACCESS_DENIED;
	v=value_put(key,name);
	v->type=type; v->number=0; v->bytes=malloc(length); assert(v->bytes); v->length=length; memcpy(v->bytes,data,length); return 0;
}
int FakeRegistryValue(const WCHAR *path,const WCHAR *name,ULONG *number,char *bytes,ULONG *length) {
	int i;
	for(i=0;i<fake_value_count;i++) if(!wcscmp(fake_values[i].path,path) && !wcscmp(fake_values[i].name,name)) {
		if(number) *number=fake_values[i].number;
		if(bytes && fake_values[i].bytes) memcpy(bytes,fake_values[i].bytes,fake_values[i].length<=*length ? fake_values[i].length : *length);
		if(length) *length=fake_values[i].length;
		return 0;
	}
	return -1;
}
static void crash_discard(WDFOBJECT o) {
	unsigned i;
	while(o->child) { WDFOBJECT child=o->child; o->child=child->next; crash_discard(child); }
	if(o->kind==BUFFER) --fake_live_buffers;
	if(o->kind==ADAPTER) --fake_live_adapters;
	if(o->kind==DEVICE) fake_interface_refs-=o->reset_refs;
	for(i=0;i<4;i++) free(o->contexts[i].value);
	free(o->raw); free(o);
}
void FakeCrashDiscard(WDFDEVICE d) {
	/* Test harness only: discard the halted-machine model after confirming
	 * that production code released nothing. This is NOT a cleanup path. */
	pending_reset=NULL; late_reset=NULL; crash_discard(d);
}
const void *FakeBufferAt(WDFDEVICE d,uint64_t logical,size_t *remaining) {
	/* Buffers of every DMA enabler of the device. */
	WDFOBJECT e,b;
	for(e=d ? d->child : NULL; e; e=e->next) {
		if(e->kind!=ADAPTER) continue;
		for(b=e->child; b; b=b->next)
			if(b->kind==BUFFER && b->logical<=logical && logical-b->logical<b->bytes) {
				size_t offset=(size_t)(logical-b->logical);
				if(remaining) *remaining=b->bytes-offset;
				return (const unsigned char *)b->aligned+offset;
			}
	}
	return NULL;
}
void FakeDeleteFirstBuffer(WDFDEVICE d) {
	WDFOBJECT b=FakeEnabler(d)->child;
	assert(b && b->kind==BUFFER && b->cleanup);
	b->cleanup(b); /* Model automatic parent cleanup outside the owner lock. */
}
