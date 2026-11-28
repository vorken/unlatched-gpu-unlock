/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* PnP-owned mapping and shutdown. No raw BAR/PCI/reset-register writes. */
#include "pnp_dma.h"

#ifndef GU_DMA_OWNER_SLOTS
#define GU_DMA_OWNER_SLOTS 33000
#endif
typedef struct _GU_RESET_WAIT {
	KEVENT event;
	FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS parameters;
	volatile LONG completion_count;
	NTSTATUS completion_status;
} GU_RESET_WAIT, *PGU_RESET_WAIT;
typedef struct _GU_PNP_DMA {
	WDFDEVICE device;
	WDFDMAENABLER enabler;
	WDFWAITLOCK lock;
	struct gu_dma_owner owner;
	DEVICE_RESET_INTERFACE_STANDARD reset;
	/* Reused only after completion. An accepted reset that does not complete
	 * in time fail-stops before start, release or driver unload can proceed. */
	PGU_RESET_WAIT reset_wait;
	volatile LONG cancelled;
	BOOLEAN reset_acquired, start_pending, transaction_active;
	GU_START_TRANSACTION transaction;
	GU_END_TRANSACTION transaction_end;
	void *transaction_context;
	ULONG entry_policy;
	struct gu_pnp_status status;
	struct gu_pnp_allocation_detail allocation;
	/* Two more ways to ask for a common buffer, for when the first is
	 * refused, and the request that last produced a usable address. */
	WDFDMAENABLER scatter, plain;
	NTSTATUS scatter_status, plain_status;
	unsigned char request;
	BOOLEAN reported;
} GU_PNP_DMA, *PGU_PNP_DMA;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_PNP_DMA, GuGetPnpDma);
typedef struct _GU_DMA_LINK { PGU_PNP_DMA owner; } GU_DMA_LINK;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_DMA_LINK, GuGetDmaLink);
typedef struct _GU_BUFFER_GUARD {
	PGU_PNP_DMA owner;
	BOOLEAN exposed, release_authorized;
} GU_BUFFER_GUARD;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_BUFFER_GUARD, GuGetBufferGuard);

/* Vendor-defined stop: never let WDF reclaim pages potentially used by DMA.
 * Parameters: reason, device, reset result, callback count. Not a recovery
 * claim. The driver is offline/uninstalled and real CLI modes stay blocked. */
#define GU_UNSAFE_DMA_TEARDOWN 0xE2475501u
static DECLSPEC_NORETURN void GuUnsafeTeardown(PGU_PNP_DMA c, ULONG reason,
					       NTSTATUS status, ULONG count)
{
	/* Stop rather than reuse pages a launched device might still write, or
	 * let an outstanding reset escape into NVIDIA's start or driver unload. */
#ifdef _MSC_VER
#pragma warning(suppress: 28159) /* use error logging instead of KeBugCheckEx */
#endif
	KeBugCheckEx(GU_UNSAFE_DMA_TEARDOWN, reason, (ULONG_PTR)c->device,
		     (ULONG_PTR)(ULONG)status, (ULONG_PTR)count);
}
static EVT_WDF_OBJECT_CONTEXT_CLEANUP GuBufferCleanup;
static void GuBufferCleanup(WDFOBJECT Object)
{
	GU_BUFFER_GUARD *guard = GuGetBufferGuard(Object);
	PGU_PNP_DMA c = guard->owner;
	/* Runs even when WDF deletes a common buffer through its parent. */
	if (c && (guard->exposed || (c->transaction_active && !guard->release_authorized)))
		GuUnsafeTeardown(c, 1, STATUS_DEVICE_HUNG, 0);
}
static VOID GuResetCompletion(NTSTATUS Status, PVOID Context)
{
	PGU_RESET_WAIT w = Context;
	if (InterlockedIncrement(&w->completion_count) == 1)
		w->completion_status = Status;
	else
		w->completion_status = STATUS_DATA_ERROR;
	KeMemoryBarrier();
	KeSetEvent(&w->event, IO_NO_INCREMENT, FALSE);
}
static NTSTATUS GuResetDeviceLocked(PGU_PNP_DMA c, BOOLEAN after_exposure)
{
	LARGE_INTEGER timeout;
	PGU_RESET_WAIT w;
	NTSTATUS status, waited;
	size_t i;
	if (!c->reset_acquired || !c->reset.DeviceReset || c->owner.removed) {
		if (after_exposure) GuUnsafeTeardown(c, 2, STATUS_DEVICE_HUNG, 0);
		return STATUS_NOT_SUPPORTED;
	}
	w = c->reset_wait;
	if (!w) {
		w = (PGU_RESET_WAIT)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*w), 'tGuP');
		if (!w) {
			if (after_exposure) GuUnsafeTeardown(c, 3, STATUS_INSUFFICIENT_RESOURCES, 0);
			return STATUS_INSUFFICIENT_RESOURCES;
		}
		KeInitializeEvent(&w->event, NotificationEvent, FALSE);
		c->reset_wait = w;
	}
	KeClearEvent(&w->event);
	w->completion_count = 0;
	w->completion_status = STATUS_PENDING;
	w->parameters.Size = sizeof(w->parameters);
	w->parameters.DeviceResetCompletion = GuResetCompletion;
	w->parameters.CompletionContext = w;
	/* Pending is not completion. No unsupported PCI replay or platform reset. */
	status = c->reset.DeviceReset(c->reset.Context, FunctionLevelDeviceReset,
				      0, &w->parameters);
	if (status != STATUS_SUCCESS && status != STATUS_PENDING) {
		c->status.reset_failures++;
		if (after_exposure) GuUnsafeTeardown(c, 3, status, 0);
		return NT_SUCCESS(status) ? STATUS_DEVICE_HUNG : status;
	}
	timeout.QuadPart = -5LL * 1000 * 1000 * 10; /* 5 s completion budget. */
	waited = KeWaitForSingleObject(&w->event, Executive, KernelMode, FALSE, &timeout);
	if (waited != STATUS_SUCCESS || w->completion_count != 1) {
		/* There is no cancel operation. Even before our first launch an
		 * outstanding reset can later disrupt NVIDIA and call unloaded code.
		 * Do not hand off start, free this block, or unload with it pending. */
		c->status.reset_failures++;
		GuUnsafeTeardown(c, 4, waited, (ULONG)w->completion_count);
	}
	if (w->completion_status != STATUS_SUCCESS) {
		c->status.reset_failures++;
		if (after_exposure) GuUnsafeTeardown(c, 4, w->completion_status, 1);
		return NT_SUCCESS(w->completion_status) ? STATUS_DEVICE_HUNG : w->completion_status;
	}
	for (i = 0; i < c->owner.capacity; ++i)
		if (c->owner.slots[i].mapping.cookie)
			GuGetBufferGuard(c->owner.slots[i].mapping.cookie)->exposed = FALSE;
	gu_owner_reset_completed(&c->owner);
	c->status.resets++;
	return STATUS_SUCCESS;
}
static NTSTATUS GuShutdownLocked(PGU_PNP_DMA c)
{
	return c->owner.armed ? GuResetDeviceLocked(c, TRUE) : STATUS_SUCCESS;
}

/* The requests, in the order a device tries them until one answers. The
 * first three are the plain call of the reference Windows port of the
 * engine, made on its kind of DMA enabler (packet, no address width, no
 * interface version), on the device's own (packet, 32-bit, version 3) and on
 * a scatter-gather one with the same addressing. The last three ask for the
 * range 0x1000 to 0xffffffff, which the framework accepts only where its
 * staged feature for that is on in the supplied binary audit. Actual API
 * responses are retained; the driver does not infer a feature state. */
static const struct gu_dma_request {
	unsigned char enabler;			/* 0 the device's own, 1 scatter-gather, 2 the port's defaults */
	BOOLEAN limited;		/* ask for a logical address range */
	gu_dma_u64 minimum;		/* its lower bound */
	const char *name;
} GuDmaRequests[GU_DMA_REQUESTS] = {
	{ 2, FALSE, 0,      "default any address" },
	{ 0, FALSE, 0,      "packet32 any address" },
	{ 1, FALSE, 0,      "scatter32 any address" },
	{ 2, TRUE,  0x1000, "default 0x1000-0xffffffff" },
	{ 0, TRUE,  0x1000, "packet32 0x1000-0xffffffff" },
	{ 1, TRUE,  0x1000, "scatter32 0x1000-0xffffffff" },
};
const char *GuPnpDmaRequestName(unsigned char Request)
{
	return Request < GU_DMA_REQUESTS ? GuDmaRequests[Request].name : "none";
}
static WDFDMAENABLER GuDmaEnabler(PGU_PNP_DMA c, unsigned char which)
{
	return which == 0 ? c->enabler : which == 1 ? c->scatter : c->plain;
}
/* One request. Returns 1 and fills the mapping when the framework produced
 * a buffer at an address the engine can use: 4 KiB aligned, at or above the
 * first page and wholly below 4 GiB, as the owner requires as well. A
 * refusal, and a buffer above the range the engine addresses, both return 0
 * with the framework's status and, if there was one, the address; such a
 * buffer is deleted at once. Nothing is taken from a physical address. */
static int GuRequestMapping(PGU_PNP_DMA c, gu_dma_u32 length, unsigned char request, NTSTATUS *status,
			    gu_dma_u64 *logical, unsigned char *rejection, struct gu_owner_mapping *m)
{
	const struct gu_dma_request *r = &GuDmaRequests[request];
	WDFDMAENABLER enabler = GuDmaEnabler(c, r->enabler);
	WDFCOMMONBUFFER buffer;
	WDF_COMMON_BUFFER_CONFIG config;
	WDF_OBJECT_ATTRIBUTES attributes;
	gu_dma_u64 address;
	void *cpu;
	*status = STATUS_NOT_SUPPORTED;
	*logical = GU_DMA_UNUSABLE;
	*rejection = GU_DMA_ACCEPTED;
	if (!enabler) return 0;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_BUFFER_GUARD);
	attributes.EvtCleanupCallback = GuBufferCleanup;
	if (r->limited) {
		WDF_COMMON_BUFFER_CONFIG_INIT(&config, PAGE_SIZE - 1);
		config.MinimumAddress.QuadPart = (LONGLONG)r->minimum;
		config.MaximumAddress.QuadPart = 0xffffffffLL;
#ifdef _MSC_VER
#pragma warning(suppress: 28160) /* the framework's annotation cannot see the caller's check */
#endif
		*status = WdfCommonBufferCreateWithConfig(enabler, length, &config, &attributes, &buffer);
	} else {
		/* The plain call of the reference port. Page alignment comes from the
		 * requirement the device set before its first DMA enabler. */
#ifdef _MSC_VER
#pragma warning(suppress: 28160) /* the framework's annotation cannot see the caller's check */
#endif
		*status = WdfCommonBufferCreate(enabler, length, &attributes, &buffer);
	}
	if (!NT_SUCCESS(*status)) return 0;
	GuGetBufferGuard(buffer)->owner = c;
	address = (gu_dma_u64)WdfCommonBufferGetAlignedLogicalAddress(buffer).QuadPart;
	*logical = address;
	cpu = WdfCommonBufferGetAlignedVirtualAddress(buffer);
	if (address < PAGE_SIZE) *rejection = GU_DMA_BELOW_PAGE;
	else if (address & (PAGE_SIZE - 1)) *rejection = GU_DMA_UNALIGNED;
	else if (address > 0x100000000ULL - length) *rejection = GU_DMA_ABOVE_RANGE;
	else if (!cpu) *rejection = GU_DMA_NO_CPU_VIEW;
	if (*rejection != GU_DMA_ACCEPTED) {
		GuGetBufferGuard(buffer)->release_authorized = TRUE;
		WdfObjectDelete(buffer);
		return 0;
	}
	m->cookie = buffer;
	m->cpu = cpu;
	/* This is a device logical address. There is no CPU-physical fallback. */
	m->logical = address;
	m->length = length;
	return 1;
}

static int GuAllocateMapping(void *context, gu_dma_u32 length, struct gu_owner_mapping *m)
{
	PGU_PNP_DMA c = context;
	unsigned char first = c->request < GU_DMA_REQUESTS ? c->request : 0, i, request, rejection;
	NTSTATUS status;
	gu_dma_u64 logical;
	int got = 0;
	/* The owner never asks for an empty mapping; say so here as well. */
	if (!length) return 0;
	/* Start with the request that answered last time, then the others in
	 * order. A request whose enabler does not exist is not a try. */
	/* Order[] holds one entry per request; the callers clear the detail
	 * before each owner allocation, so Tries never exceeds it. Refuse rather
	 * than write past it if that ever stops holding. */
	for (i = 0; i <= GU_DMA_REQUESTS && !got && c->allocation.Tries < GU_DMA_REQUESTS; i++) {
		/* Preferred first; every other request retains the canonical order.
		 * Rotating the whole list would promote ranged calls over plain ones. */
		if (i == 0) request = first;
		else {
			request = (unsigned char)(i - 1);
			if (request == first) continue;
		}
		if (!GuDmaEnabler(c, GuDmaRequests[request].enabler)) continue;
		got = GuRequestMapping(c, length, request, &status, &logical, &rejection, m);
		c->allocation.Attempted = TRUE;
		c->allocation.Order[c->allocation.Tries] = request;
		c->allocation.Tries++;
		/* A buffer the framework made and the engine cannot address. */
		if (!got && status == STATUS_SUCCESS) c->allocation.Unusable++;
		c->allocation.Request = request;
		c->allocation.Status = status;
		c->allocation.Minimum = GuDmaRequests[request].limited ? GuDmaRequests[request].minimum : 0;
		c->allocation.Maximum = GuDmaRequests[request].limited ? 0xffffffffu : 0;
		c->allocation.Tried[request].Status = status;
		c->allocation.Tried[request].Logical = logical;
		c->allocation.Tried[request].Attempted = TRUE;
		c->allocation.Tried[request].Rejection = rejection;
		if (got) {
			c->allocation.Selected = request;
			c->request = request;
			c->reported = TRUE;
		}
	}
	c->allocation.Length = length;
	c->allocation.Alignment = PAGE_SIZE - 1;
	return got;
}
static void GuReleaseMapping(void *context, struct gu_owner_mapping *m)
{
	UNREFERENCED_PARAMETER(context);
	/* A never-published scratch buffer may be freed by its own transaction.
	 * Parent-triggered cleanup cannot assert this authorization. */
	GuGetBufferGuard(m->cookie)->release_authorized = TRUE;
	WdfObjectDelete((WDFCOMMONBUFFER)m->cookie);
}
static const struct gu_owner_ops GuMappingOps = { GuAllocateMapping, GuReleaseMapping };

/* The owner's allocation, under the device lock, after c->allocation was
 * cleared. If any API success produced an unusable candidate, preserve the
 * address-rejection distinction; the detailed trace still records mixed
 * address rejections and API failures individually. */
static int GuOwnerAllocateLocked(PGU_PNP_DMA c, gu_dma_u64 Size, struct gu_owner_token *Token,
				 gu_dma_u64 *Logical)
{
	int result = gu_owner_allocate(&c->owner, Size, Token, Logical);
	if (result == GU_OWNER_NOMEM && c->allocation.Unusable) result = GU_OWNER_ADDRESS;
	return result;
}

static void GuClearAllocation(PGU_PNP_DMA c, struct gu_pnp_allocation_detail *d)
{
	unsigned i;
	RtlZeroMemory(d, sizeof(*d));
	d->Status = STATUS_NOT_SUPPORTED;
	d->Selected = GU_DMA_REQUESTS;
	d->First = c ? !c->reported : FALSE;
	d->EnablerStatus[0] = c && c->enabler ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
	d->EnablerStatus[1] = c ? c->scatter_status : STATUS_NOT_SUPPORTED;
	d->EnablerStatus[2] = c ? c->plain_status : STATUS_NOT_SUPPORTED;
	for (i = 0; i < GU_DMA_REQUESTS; i++) {
		d->Tried[i].Status = GU_DMA_UNTRIED;
		d->Tried[i].Logical = GU_DMA_UNUSABLE;
		d->Order[i] = GU_DMA_REQUESTS;
	}
}

NTSTATUS GuPnpDmaInitialize(WDFDEVICE Device)
{ return GuPnpDmaInitializeEx(Device, NULL); }
NTSTATUS GuPnpDmaInitializeEx(WDFDEVICE Device, struct gu_pnp_init_detail *Detail)
{
	WDF_OBJECT_ATTRIBUTES attributes;
	WDFMEMORY memory;
	struct gu_owner_slot *slots;
	PGU_PNP_DMA c;
	NTSTATUS status;
	if (Detail) Detail->Context = Detail->Lock = Detail->Memory = STATUS_DEVICE_NOT_READY;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_PNP_DMA);
	status = WdfObjectAllocateContext(Device, &attributes, (PVOID *)&c);
	if (Detail) Detail->Context = status;
	/* Reinitialization would erase live allocations and generations. */
	if (status == STATUS_OBJECT_NAME_EXISTS) return STATUS_INVALID_DEVICE_STATE;
	if (!NT_SUCCESS(status)) return status;
	c->device = Device;
	WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
	attributes.ParentObject = Device;
	status = WdfWaitLockCreate(&attributes, &c->lock);
	if (Detail) Detail->Lock = status;
	if (!NT_SUCCESS(status)) return status;
	status = WdfMemoryCreate(&attributes, NonPagedPoolNx, 'dMuG',
				GU_DMA_OWNER_SLOTS * sizeof(*slots), &memory, (PVOID *)&slots);
	if (Detail) Detail->Memory = status;
	if (!NT_SUCCESS(status)) return status;
	gu_owner_init(&c->owner, &GuMappingOps, c, slots, GU_DMA_OWNER_SLOTS);
	return STATUS_SUCCESS;
}

NTSTATUS GuDmaPrepareHardware(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	WDF_DMA_ENABLER_CONFIG config;
	WDF_OBJECT_ATTRIBUTES attributes;
	NTSTATUS status;
	UNREFERENCED_PARAMETER(Raw);
	UNREFERENCED_PARAMETER(Translated);
	status = GuPnpDmaValidateTarget(Device);
	if (!NT_SUCCESS(status)) return status;
	WdfWaitLockAcquire(c->lock, NULL);
	if (c->enabler || c->owner.removed) {
		WdfWaitLockRelease(c->lock);
		return STATUS_INVALID_DEVICE_STATE;
	}
	if (c->transaction && c->entry_policy != GU_PNP_ENTRY_COLD_ONLY) {
		/* wdmguid.h GUID_DEVICE_RESET_INTERFACE_STANDARD, kept local so the
		 * static library has no external GUID-definition dependency. */
		static const GUID reset_guid = {0x649fdf26, 0x3bc0, 0x4813,
			{0xad,0x24,0x7e,0x0c,0x1e,0xda,0x3f,0xa3}};
		RtlZeroMemory(&c->reset, sizeof(c->reset));
		status = WdfFdoQueryForInterface(Device, &reset_guid, (PINTERFACE)&c->reset,
			sizeof(c->reset), DEVICE_RESET_INTERFACE_VERSION_1, NULL);
		if (NT_SUCCESS(status)) {
			c->reset_acquired = TRUE;
			if (c->reset.Size < FIELD_OFFSET(DEVICE_RESET_INTERFACE_STANDARD, Reserved) + sizeof(PVOID) ||
			    c->reset.Version != DEVICE_RESET_INTERFACE_VERSION_1 ||
			    !c->reset.DeviceReset || !c->reset.InterfaceDereference ||
			    !(c->reset.SupportedResetTypes & (1u << FunctionLevelDeviceReset))) {
				if (c->reset.InterfaceDereference) c->reset.InterfaceDereference(c->reset.Context);
				c->reset_acquired = FALSE;
				status = STATUS_NOT_SUPPORTED;
			}
		}
		/* Host-only mappings remain usable without reset, but Arm refuses.
		 * A transaction provider requires the real interface before start. */
		if (!c->reset_acquired && c->transaction) {
			WdfWaitLockRelease(c->lock);
			return STATUS_NOT_SUPPORTED;
		}
	}
	WdfDeviceSetAlignmentRequirement(Device, PAGE_SIZE - 1);
	WDF_DMA_ENABLER_CONFIG_INIT(&config, WdfDmaProfilePacket, 16 * 1024 * 1024);
	config.AddressWidthOverride = 32;
	config.WdmDmaVersionOverride = 3;
	config.EvtDmaEnablerFill = GuDmaFill;
	config.EvtDmaEnablerFlush = GuDmaFlush;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_DMA_LINK);
	status = WdfDmaEnablerCreate(Device, &config, &attributes, &c->enabler);
	if (NT_SUCCESS(status)) {
		GuGetDmaLink(c->enabler)->owner = c;
		if (gu_owner_prepare(&c->owner) != GU_OWNER_OK) {
			WdfObjectDelete(c->enabler);
			c->enabler = NULL;
			status = STATUS_INVALID_DEVICE_STATE;
		}
		else c->start_pending = TRUE;
	}
	c->request = 0;
	c->reported = FALSE;
	c->scatter_status = STATUS_NOT_SUPPORTED;
	c->plain_status = STATUS_NOT_SUPPORTED;
#ifdef GU_UNLOCK_BUILD
	/* Only the image that runs the engine asks for buffers through anything
	 * but its own enabler: two more to ask, in case the first is refused,
	 * one scatter-gather with the same addressing and one with the plain
	 * defaults of the reference Windows port of the engine. Neither has
	 * callbacks, so neither runs a transaction. Without one, its requests
	 * are simply not made. */
	if (NT_SUCCESS(status)) {
		WDF_DMA_ENABLER_CONFIG other;
		WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_DMA_LINK);
		WDF_DMA_ENABLER_CONFIG_INIT(&other, WdfDmaProfileScatterGather, 16 * 1024 * 1024);
		other.AddressWidthOverride = 32;
		other.WdmDmaVersionOverride = 3;
		c->scatter = NULL;
		c->scatter_status = WdfDmaEnablerCreate(Device, &other, &attributes, &c->scatter);
		if (!NT_SUCCESS(c->scatter_status)) c->scatter = NULL;
		WDF_DMA_ENABLER_CONFIG_INIT(&other, WdfDmaProfilePacket, 16 * 1024 * 1024);
		c->plain = NULL;
		c->plain_status = WdfDmaEnablerCreate(Device, &other, &attributes, &c->plain);
		if (!NT_SUCCESS(c->plain_status)) c->plain = NULL;
	}
#endif
	if (!NT_SUCCESS(status) && c->reset_acquired) {
		c->reset.InterfaceDereference(c->reset.Context);
		c->reset_acquired = FALSE;
	}
	WdfWaitLockRelease(c->lock);
	return status;
}
NTSTATUS GuDmaFill(WDFDMAENABLER Enabler)
{
	PGU_PNP_DMA c = GuGetDmaLink(Enabler)->owner;
	GU_START_TRANSACTION transaction = NULL;
	GU_END_TRANSACTION end = NULL;
	void *context = NULL;
#ifdef GU_RETIRED_TRANSACTION_TESTS
	NTSTATUS status = STATUS_SUCCESS;
#endif
	int result;
	WdfWaitLockAcquire(c->lock, NULL);
	/* DMA Fill follows D0Entry: the bus has powered the device, but this
	 * lower filter has not completed start to NVIDIA. With a cold policy the
	 * provider's checks gate the start; nothing is allocated or published
	 * before they pass. */
#if defined(GU_RETIRED_TRANSACTION_TESTS)
	if (c->enabler == Enabler && c->start_pending && c->transaction &&
	    c->entry_policy == GU_PNP_ENTRY_RESET_LEGACY) {
		status = GuResetDeviceLocked(c, FALSE);
		c->status.entry_reset = status;
		if (status != STATUS_SUCCESS) {
			/* Nothing was mapped or launched, and no reset is outstanding.
			 * Keep the refusal/completed failure and let NVIDIA start.
			 * Never replay the transaction on a later D0 entry. */
			c->status.entry = GU_PNP_ENTRY_SKIPPED;
			c->start_pending = FALSE;
			end = c->transaction_end;
			context = c->transaction_context;
			WdfWaitLockRelease(c->lock);
			if (end) end(c->device, context);
			return STATUS_SUCCESS;
		}
		c->status.entry = GU_PNP_ENTRY_OK;
	}
#endif
	if (c->enabler == Enabler && c->start_pending && c->transaction &&
	    c->entry_policy != GU_PNP_ENTRY_RESET_LEGACY) {
		c->status.entry = GU_PNP_ENTRY_COLD_PROVIDER;
		c->status.entry_reset = STATUS_NOT_SUPPORTED; /* explicitly NOT attempted */
	}
	result = c->enabler == Enabler ? gu_owner_enter_d0(&c->owner) : GU_OWNER_OFFLINE;
	if (result == GU_OWNER_OK && c->start_pending) {
		c->start_pending = FALSE;
		c->status.cancelled = FALSE;
		InterlockedExchange(&c->cancelled, 0);
		transaction = c->transaction;
		end = c->transaction_end;
		context = c->transaction_context;
		c->transaction_active = transaction != NULL;
	}
	WdfWaitLockRelease(c->lock);
	if (result != GU_OWNER_OK) return STATUS_INVALID_DEVICE_STATE;
	if (transaction) {
		/* Synchronous callback, no lock held across callbacks into Allocate.
		 * Every exit, including transaction failure, must reset before free
		 * or before allowing NVIDIA's start to proceed. The provider keeps
		 * its own result; once shutdown completes the device is safe. */
		(void)transaction(c->device, context);
		WdfWaitLockAcquire(c->lock, NULL);
		c->transaction_active = FALSE;
		GuShutdownLocked(c);
		if (gu_owner_leave_d0(&c->owner) != GU_OWNER_OK)
			GuUnsafeTeardown(c, 5, STATUS_DEVICE_HUNG, 0);
		WdfWaitLockRelease(c->lock);
	}
	if (end) end(c->device, context);
	return STATUS_SUCCESS;
}
NTSTATUS GuDmaFlush(WDFDMAENABLER Enabler)
{
	PGU_PNP_DMA c = GuGetDmaLink(Enabler)->owner;
	WdfWaitLockAcquire(c->lock, NULL);
	if (c->enabler == Enabler) {
		if (c->transaction_active) GuUnsafeTeardown(c, 11, STATUS_DEVICE_HUNG, 0);
		GuShutdownLocked(c);
		if (gu_owner_leave_d0(&c->owner) != GU_OWNER_OK)
			GuUnsafeTeardown(c, 6, STATUS_DEVICE_HUNG, 0);
	}
	WdfWaitLockRelease(c->lock);
	return STATUS_SUCCESS;
}
NTSTATUS GuDmaD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	UNREFERENCED_PARAMETER(Target);
	WdfWaitLockAcquire(c->lock, NULL);
	if (c->transaction_active) GuUnsafeTeardown(c, 12, STATUS_DEVICE_HUNG, 0);
	GuShutdownLocked(c);
	if (gu_owner_leave_d0(&c->owner) != GU_OWNER_OK)
		GuUnsafeTeardown(c, 7, STATUS_DEVICE_HUNG, 0);
	WdfWaitLockRelease(c->lock);
	return STATUS_SUCCESS;
}
void GuDmaSurpriseRemoval(WDFDEVICE Device)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	WdfWaitLockAcquire(c->lock, NULL);
	/* Surprise removal can be logical, not physical. Do not infer drain or
	 * issue more hardware requests after this notification. */
	if (c->owner.armed) GuUnsafeTeardown(c, 8, STATUS_DEVICE_HUNG, 0);
	c->status.cancelled = TRUE;
	InterlockedExchange(&c->cancelled, 1);
	if (c->transaction_active) {
		/* Close allocation, reset and arm admission atomically with the
		 * notification. The active CPU writer still owns the existing maps
		 * until it returns and must unwind at its next device access. Do not
		 * call gu_owner_remove and free its scratch buffers underneath it. */
		c->owner.removed = 1;
	} else if (gu_owner_remove(&c->owner) != GU_OWNER_OK)
		GuUnsafeTeardown(c, 9, STATUS_DEVICE_HUNG, 0);
	WdfWaitLockRelease(c->lock);
}
NTSTATUS GuDmaReleaseHardware(WDFDEVICE Device, WDFCMRESLIST Translated)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	WDFDMAENABLER enabler, scatter, plain;
	PGU_RESET_WAIT wait;
	UNREFERENCED_PARAMETER(Translated);
	WdfWaitLockAcquire(c->lock, NULL);
	if (c->transaction_active) GuUnsafeTeardown(c, 13, STATUS_DEVICE_HUNG, 0);
	GuShutdownLocked(c);
	if (gu_owner_release(&c->owner) != GU_OWNER_OK)
		GuUnsafeTeardown(c, 10, STATUS_DEVICE_HUNG, 0);
	enabler = c->enabler;
	c->enabler = NULL;
	scatter = c->scatter;
	c->scatter = NULL;
	plain = c->plain;
	c->plain = NULL;
	/* Every accepted request completed; an outstanding one cannot reach
	 * resource release. No callback can outlive the block or driver. */
	wait = c->reset_wait;
	c->reset_wait = NULL;
	WdfWaitLockRelease(c->lock);
	/* Buffers are deleted before their DMA enabler. No DMA object survives a
	 * PnP resource release. A later prepare creates a new adapter. */
	if (enabler) WdfObjectDelete(enabler);
	if (scatter) WdfObjectDelete(scatter);
	if (plain) WdfObjectDelete(plain);
	if (wait) ExFreePoolWithTag(wait, 'tGuP');
	if (c->reset_acquired) {
		c->reset.InterfaceDereference(c->reset.Context);
		c->reset_acquired = FALSE;
	}
	return STATUS_SUCCESS;
}
NTSTATUS GuPnpDmaSetTransaction(WDFDEVICE Device, const struct gu_pnp_transaction *Transaction)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
	WdfWaitLockAcquire(c->lock, NULL);
	if (!c->owner.prepared && !c->owner.removed) {
		if (Transaction) {
			if (!Transaction->Run || (Transaction->EntryPolicy != GU_PNP_ENTRY_COLD_ONLY &&
			    Transaction->EntryPolicy != GU_PNP_ENTRY_COLD_UNLOCK &&
			    Transaction->EntryPolicy != GU_PNP_ENTRY_RESET_LEGACY)) {
				WdfWaitLockRelease(c->lock);
				return STATUS_INVALID_PARAMETER;
			}
			/* Each non-admission policy is accepted only by the build that is
			 * allowed to run it: regressions for the legacy reset, the unlock
			 * build for the engine. Any other image stays admission-only. */
			if (Transaction->EntryPolicy == GU_PNP_ENTRY_RESET_LEGACY) {
#ifndef GU_RETIRED_TRANSACTION_TESTS
				WdfWaitLockRelease(c->lock);
				return STATUS_NOT_SUPPORTED;
#endif
			}
			if (Transaction->EntryPolicy == GU_PNP_ENTRY_COLD_UNLOCK) {
#ifndef GU_UNLOCK_BUILD
				WdfWaitLockRelease(c->lock);
				return STATUS_NOT_SUPPORTED;
#endif
			}
			c->transaction = Transaction->Run;
			c->transaction_end = Transaction->End;
			c->transaction_context = Transaction->Context;
			c->entry_policy = Transaction->EntryPolicy;
		} else {
			c->transaction = NULL;
			c->transaction_end = NULL;
			c->transaction_context = NULL;
			c->entry_policy = GU_PNP_ENTRY_RESET_LEGACY;
		}
		status = STATUS_SUCCESS;
	}
	WdfWaitLockRelease(c->lock);
	return status;
}
int GuPnpDmaArm(WDFDEVICE Device)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	int result = GU_OWNER_OFFLINE;
	size_t i;
	WdfWaitLockAcquire(c->lock, NULL);
	if (c->entry_policy != GU_PNP_ENTRY_COLD_ONLY && c->transaction_active &&
	    c->reset_acquired && !c->status.cancelled)
		result = gu_owner_arm(&c->owner);
	if (result == GU_OWNER_OK) {
		for (i = 0; i < c->owner.capacity; ++i)
			if (c->owner.slots[i].mapping.cookie)
				GuGetBufferGuard(c->owner.slots[i].mapping.cookie)->exposed = TRUE;
		c->status.exposed = TRUE;
		KeMemoryBarrier();
	}
	WdfWaitLockRelease(c->lock);
	return result;
}
NTSTATUS GuPnpDmaShutdown(WDFDEVICE Device)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	NTSTATUS status;
	WdfWaitLockAcquire(c->lock, NULL);
	/* Query-stop/remove may veto rather than race an executing CPU writer.
	 * Final stop is performed by Fill after the synchronous writer returns. */
	status = c->transaction_active ? STATUS_DEVICE_BUSY : GuShutdownLocked(c);
	WdfWaitLockRelease(c->lock);
	return status;
}
NTSTATUS GuPnpDmaReset(WDFDEVICE Device)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	NTSTATUS status;
	WdfWaitLockAcquire(c->lock, NULL);
	status = c->transaction_active && c->entry_policy != GU_PNP_ENTRY_COLD_ONLY ?
		GuResetDeviceLocked(c, FALSE) : STATUS_INVALID_DEVICE_STATE;
	WdfWaitLockRelease(c->lock);
	return status;
}
NTSTATUS GuDmaQueryStop(WDFDEVICE Device) { return GuPnpDmaShutdown(Device); }
NTSTATUS GuDmaQueryRemove(WDFDEVICE Device) { return GuPnpDmaShutdown(Device); }
int GuPnpDmaAllocate(WDFDEVICE Device, gu_dma_u64 Size,
		     struct gu_owner_token *Token, gu_dma_u64 *Logical)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	int result;
	WdfWaitLockAcquire(c->lock, NULL);
	GuClearAllocation(c, &c->allocation);
	if (c->entry_policy == GU_PNP_ENTRY_COLD_ONLY) {
		if (Token) RtlZeroMemory(Token, sizeof(*Token));
		if (Logical) *Logical = 0;
		result = GU_OWNER_OFFLINE;
	} else {
		result = GuOwnerAllocateLocked(c, Size, Token, Logical);
	}
	WdfWaitLockRelease(c->lock);
	return result;
}
int GuPnpDmaMap(WDFDEVICE Device, gu_dma_u64 Size, struct gu_owner_token *Token,
		struct gu_pnp_mapping *Mapping)
{
	return GuPnpDmaMapEx(Device, Size, Token, Mapping, NULL);
}
int GuPnpDmaMapEx(WDFDEVICE Device, gu_dma_u64 Size, struct gu_owner_token *Token,
		struct gu_pnp_mapping *Mapping, struct gu_pnp_allocation_detail *Detail)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	struct gu_owner_mapping m;
	int result;
	if (Detail) GuClearAllocation(NULL, Detail);
	if (!Mapping) return GU_OWNER_INVALID;
	RtlZeroMemory(Mapping, sizeof(*Mapping));
	WdfWaitLockAcquire(c->lock, NULL);
	GuClearAllocation(c, &c->allocation);
	if (c->entry_policy == GU_PNP_ENTRY_COLD_ONLY) {
		if (Token) RtlZeroMemory(Token, sizeof(*Token));
		result = GU_OWNER_OFFLINE;
	} else result = GuOwnerAllocateLocked(c, Size, Token, &Mapping->logical);
	if (result == GU_OWNER_OK) {
		/* Only the provider frees, and it is this caller: the token just
		 * issued is live until this function returns. */
		result = gu_owner_describe(&c->owner, *Token, &m);
		if (result == GU_OWNER_OK) {
			Mapping->cpu = m.cpu;
			Mapping->length = m.length;
		}
		else gu_owner_free(&c->owner, *Token);
	}
	if (Detail) *Detail = c->allocation;
	WdfWaitLockRelease(c->lock);
	return result;
}
int GuPnpDmaCopy(WDFDEVICE Device, struct gu_owner_token Token,
		gu_dma_u32 Offset, void *Data, gu_dma_u32 Length, int Write)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	int result;
	WdfWaitLockAcquire(c->lock, NULL);
	result = gu_owner_copy(&c->owner, Token, Offset, Data, Length, Write);
	KeMemoryBarrier();
	WdfWaitLockRelease(c->lock);
	return result;
}
int GuPnpDmaFree(WDFDEVICE Device, struct gu_owner_token Token)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	int result;
	WdfWaitLockAcquire(c->lock, NULL);
	result = gu_owner_free(&c->owner, Token);
	WdfWaitLockRelease(c->lock);
	return result;
}
int GuPnpDmaCancelled(WDFDEVICE Device)
{
	return InterlockedCompareExchange(&GuGetPnpDma(Device)->cancelled, 0, 0) ? 1 : 0;
}
void GuPnpDmaGetStatus(WDFDEVICE Device, struct gu_pnp_status *Status)
{
	PGU_PNP_DMA c = GuGetPnpDma(Device);
	if (!Status) return;
	WdfWaitLockAcquire(c->lock, NULL);
	*Status = c->status;
	WdfWaitLockRelease(c->lock);
}
