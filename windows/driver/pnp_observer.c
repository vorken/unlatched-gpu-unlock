/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Read-only observation. Deferred samples use supported config reads ONLY:
 * this filter is not the power-policy owner and cannot hold NVIDIA in D0.
 * No reset query, DMA adapter, firmware, config write or MMIO write. */
#include "pnp_observer.h"

typedef struct _GU_OBSERVER {
	struct gu_os_bus *bus;
	struct gu_os_bar0 *mapping;
	void *bar0;
	size_t bar0_bytes;
	WDFWAITLOCK lock, control;
	WDFTIMER timers[3];
	WDFDEVICE device;
	ULONG cycle, mapped_bar, d0_epoch, delayed_pending;
	u64 delayed_start;
	NTSTATUS bus_status, map_status, write_status, timer_status;
	BOOLEAN prepared, powered, removed, delayed_active;
	struct gu_observer_record record;
} GU_OBSERVER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_OBSERVER, GuGetObserver);
typedef struct _GU_OBSERVER_TIMER_LINK { WDFDEVICE device; ULONG index; } GU_OBSERVER_TIMER_LINK;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_OBSERVER_TIMER_LINK, GuObserverTimerLink);
static EVT_WDF_TIMER GuObserverTimer;
static const ULONG GuObserverDelaysMs[] = {100, 1000, 5000};

/* control serializes start/stop operations, not the timer. The timer only
 * takes lock. Never hold lock while synchronously draining the callback. */
static void GuObserverCancel(GU_OBSERVER *o)
{
	unsigned i;
	WdfWaitLockAcquire(o->lock, NULL);
	o->delayed_active = FALSE;
	WdfWaitLockRelease(o->lock);
	for (i = 0; i < RTL_NUMBER_OF(o->timers); i++)
		if (o->timers[i]) (void)WdfTimerStop(o->timers[i], TRUE);
}

static void GuObserverTime(u64 Time, ULONG *Low, ULONG *High)
{
	*Low = (ULONG)Time;
	*High = (ULONG)(Time >> 32);
}
static void GuObserverDropResources(GU_OBSERVER *o)
{
	GuOsBar0Unmap(o->mapping);
	o->mapping = NULL;
	o->bar0 = NULL;
	o->bar0_bytes = 0;
	GuOsBusRelease(o->bus);
	o->bus = NULL;
	o->prepared = o->powered = FALSE;
}
NTSTATUS GuObserverInitialize(WDFDEVICE Device)
{
	WDF_OBJECT_ATTRIBUTES attributes;
	WDF_TIMER_CONFIG config;
	GU_OBSERVER *o;
	NTSTATUS status;
	unsigned i;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_OBSERVER);
	status = WdfObjectAllocateContext(Device, &attributes, (PVOID *)&o);
	if (status == STATUS_OBJECT_NAME_EXISTS) return STATUS_INVALID_DEVICE_STATE;
	if (!NT_SUCCESS(status)) return status;
	o->device = Device;
	o->bus_status = o->map_status = STATUS_DEVICE_NOT_READY;
	o->write_status = STATUS_DEVICE_NOT_READY;
	o->timer_status = STATUS_DEVICE_NOT_READY;
	o->record.Version = GU_OBSERVER_VERSION;
	o->record.SampleBytes = sizeof(struct gu_observer_sample);
	o->record.Capacity = GU_OBSERVER_CAPACITY;
	GuObserverTime(GuOsClockUs(), &o->record.LoadTimeLo, &o->record.LoadTimeHi);
	WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
	attributes.ParentObject = Device;
	status = WdfWaitLockCreate(&attributes, &o->lock);
	if (!NT_SUCCESS(status)) return status;
	status = WdfWaitLockCreate(&attributes, &o->control);
	if (!NT_SUCCESS(status)) return status;
	WDF_TIMER_CONFIG_INIT(&config, GuObserverTimer);
	config.AutomaticSerialization = FALSE;
	config.TolerableDelay = 10;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, GU_OBSERVER_TIMER_LINK);
	/* A timer is drained before its cleanup; its parent lock must outlive
	 * that drain. Making the timer a CHILD of lock enforces this ordering. */
	attributes.ParentObject = o->lock;
	attributes.ExecutionLevel = WdfExecutionLevelPassive;
	for (i = 0; i < RTL_NUMBER_OF(o->timers); i++) {
		o->timer_status = WdfTimerCreate(&config, &attributes, &o->timers[i]);
		if (!NT_SUCCESS(o->timer_status)) break;
		GuObserverTimerLink(o->timers[i])->device = Device;
		GuObserverTimerLink(o->timers[i])->index = i;
	}
	/* A failed timer leaves synchronous telemetry available and never vetoes
	 * device start. AsyncStatus records why the delayed samples are absent. */
	return STATUS_SUCCESS;
}
void GuObserverCleanup(WDFDEVICE Device)
{
	/* WDF cleans up children first. The child timer has already been drained
	 * and deleted before its parent lock, and before this device cleanup.
	 * Do not call methods on those already-cleaned-up child objects here. */
	GuObserverDropResources(GuGetObserver(Device));
}
static BOOLEAN GuObserverRead(GU_OBSERVER *o, struct gu_observer_sample *s,
	ULONG Offset, void *Buffer, ULONG Bytes)
{
	RtlZeroMemory(Buffer, Bytes);
	if (GuOsConfigRead(o->bus, Offset, Buffer, Bytes) == Bytes) return TRUE;
	RtlZeroMemory(Buffer, Bytes);
	if (s->ReadFailureOffset == ~0u) s->ReadFailureOffset = Offset;
	return FALSE;
}
static void GuObserverCaps(GU_OBSERVER *o, struct gu_observer_sample *s)
{
	u8 offset;
	u16 header, pmcsr;
	u32 caps;
	u64 seen = 0, bit;
	if (!(s->Valid & GU_OBS_VALID_STATUS) || !(s->PciStatus & 0x10u)) return;
	if (!GuObserverRead(o, s, 0x34, &offset, sizeof(offset))) goto malformed;
	while (offset) {
		if (offset < 0x40 || offset > 0xfc || (offset & 3)) goto malformed;
		bit = 1ull << (offset / 4);
		if (seen & bit) goto malformed;
		seen |= bit;
		if (!GuObserverRead(o, s, offset, &header, sizeof(header))) goto malformed;
		if ((header & 0xffu) == 1) {
			if (offset > 0xf8 || s->PmOffset) goto malformed;
			s->PmOffset = offset;
			if (GuObserverRead(o, s, offset + 4u, &pmcsr, sizeof(pmcsr))) {
				s->PmCsr = pmcsr;
				s->Valid |= GU_OBS_VALID_PMCSR;
			}
		}
		if ((header & 0xffu) == 0x10) {
			if (offset > 0xf8 || s->PcieOffset) goto malformed;
			s->PcieOffset = offset;
			if (GuObserverRead(o, s, offset + 4u, &caps, sizeof(caps))) {
				s->PcieDeviceCaps = caps;
				s->Valid |= GU_OBS_VALID_PCIE_CAPS;
			}
		}
		offset = (u8)(header >> 8);
	}
	return;
malformed:
	s->Flags |= GU_OBS_BAD_CAP_LIST;
}
static ULONG GuObserverBarSkip(GU_OBSERVER *o, const struct gu_observer_sample *s,
	BOOLEAN ReadBar)
{
	ULONG required = GU_OBS_VALID_ID | GU_OBS_VALID_COMMAND | GU_OBS_VALID_BARS;
	if (o->removed) return GU_OBS_REMOVED;
	if (!ReadBar) return GU_OBS_NOT_REQUESTED;
	if (!o->prepared || !o->powered) return GU_OBS_NOT_D0;
	if ((s->Valid & required) != required || s->Identity != 0x249c10deu ||
	    (s->Flags & GU_OBS_BAD_CAP_LIST)) return GU_OBS_CONFIG_INVALID;
	if (!(s->Command & 2)) return GU_OBS_DECODE_OFF;
	if (!(s->Valid & GU_OBS_VALID_PMCSR)) return GU_OBS_PM_UNKNOWN;
	if (s->PmCsr & 3) return GU_OBS_PM_NOT_D0;
	if (!o->mapping || !o->bar0 || o->bar0_bytes < sizeof(u32)) return GU_OBS_NO_MAPPING;
	if (s->Bars[0] != o->mapped_bar) return GU_OBS_BAR_CHANGED;
	return GU_OBS_READ;
}
static void GuObserverCapture(GU_OBSERVER *o, ULONG Event, ULONG PowerState,
	BOOLEAN ReadConfig, BOOLEAN ReadBar, ULONG DueMs)
{
	DECLARE_CONST_UNICODE_STRING(valueName, L"Record");
	struct gu_observer_sample s;
	WDFKEY key = NULL;
	u16 word;
	unsigned i;
	BOOLEAN all_bars = TRUE;
	RtlZeroMemory(&s, sizeof(s));
	s.Sequence = ++o->record.Sequence;
	s.Cycle = o->cycle;
	s.Event = Event;
	s.PowerState = PowerState;
	GuObserverTime(GuOsClockUs(), &s.TimeLo, &s.TimeHi);
	s.ReadFailureOffset = ~0u;
	s.Chip = ~0u;
	s.BusStatus = (ULONG)o->bus_status;
	s.MapStatus = (ULONG)o->map_status;
	s.PreviousWriteStatus = (ULONG)o->write_status;
	s.D0Epoch = o->d0_epoch;
	s.AsyncDueMs = DueMs;
	s.AsyncStatus = (ULONG)o->timer_status;
	if (DueMs) {
		u64 now = ((u64)s.TimeHi << 32) | s.TimeLo;
		GuObserverTime(now >= o->delayed_start ? now - o->delayed_start : 0,
			&s.AsyncElapsedLo, &s.AsyncElapsedHi);
	}
	s.Flags = (o->prepared ? GU_OBS_PREPARED : 0) |
		(o->powered ? GU_OBS_POWERED : 0) | (o->removed ? GU_OBS_IS_REMOVED : 0);
	if (ReadConfig && o->bus && !o->removed) {
		if (GuObserverRead(o, &s, 0, &s.Identity, sizeof(s.Identity))) s.Valid |= GU_OBS_VALID_ID;
		if (GuObserverRead(o, &s, 4, &word, sizeof(word))) {
			s.Command = word;
			s.Valid |= GU_OBS_VALID_COMMAND;
		}
		if (GuObserverRead(o, &s, 6, &word, sizeof(word))) {
			s.PciStatus = word;
			s.Valid |= GU_OBS_VALID_STATUS;
		}
		for (i = 0; i < 6; i++)
			if (!GuObserverRead(o, &s, 0x10u + i * 4u, &s.Bars[i], sizeof(s.Bars[i])))
				all_bars = FALSE;
		if (all_bars) s.Valid |= GU_OBS_VALID_BARS;
		GuObserverCaps(o, &s);
	}
	s.BarSkip = DueMs ? GU_OBS_ASYNC_CONFIG_ONLY : GuObserverBarSkip(o, &s, ReadBar);
	if (s.BarSkip == GU_OBS_READ) {
		/* One read, with no polling. Readiness observations are snapshots,
		 * not a promise that higher drivers have initialized the device. */
		s.Chip = GuOsRegRead(o->bar0);
		s.Valid |= GU_OBS_CHIP_SAMPLED;
		if (s.Chip && s.Chip != ~0u && (s.Chip & 0xffff0000u) != 0xbadf0000u)
			s.Valid |= GU_OBS_CHIP_READABLE;
	}
	GuObserverTime(GuOsClockUs(), &s.EndLo, &s.EndHi);
	o->record.Latest = s;
	/* Preserve startup history even during repeated sleep/resume cycles;
	 * Latest continues updating after the bounded history fills. */
	if (o->record.Count < GU_OBSERVER_CAPACITY)
		o->record.Samples[o->record.Count++] = s;
	else if (o->record.Dropped != ~0u)
		o->record.Dropped++;
	o->write_status = GuOsDeviceSubkey(o->device, L"GpuUnlockObserver", &key);
	if (NT_SUCCESS(o->write_status)) {
		/* One value is authoritative: readers never join half-updated scalar
		 * fields from two callbacks. Failures do not veto device start. */
		o->write_status = WdfRegistryAssignValue(key, &valueName, REG_BINARY,
			(ULONG)sizeof(o->record), &o->record);
		WdfRegistryClose(key);
	}
}
static void GuObserverTimer(WDFTIMER Timer)
{
	GU_OBSERVER *o = GuGetObserver(GuObserverTimerLink(Timer)->device);
	ULONG index = GuObserverTimerLink(Timer)->index;
	WdfWaitLockAcquire(o->lock, NULL);
	if (!o->delayed_active || !o->prepared || !o->powered || o->removed) goto done;
	if (index >= RTL_NUMBER_OF(GuObserverDelaysMs) || !(o->delayed_pending & (1u << index))) goto done;
	/* No async MMIO, even when Command and PMCSR look ready: the function
	 * driver can begin a power transition before this lower filter hears it.
	 * GetBusData is the supported OS config path; failures remain telemetry. */
	GuObserverCapture(o, GU_OBS_DELAY_100MS + index, 0, TRUE, FALSE, GuObserverDelaysMs[index]);
	o->delayed_pending &= ~(1u << index);
	if (!o->delayed_pending) o->delayed_active = FALSE;
	/* Never start/rearm a timer from its callback. Besides bounding work,
	 * this avoids Start racing the framework's automatic timer rundown. */
done:
	WdfWaitLockRelease(o->lock);
}
NTSTATUS GuObserverPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	GU_OBSERVER *o = GuGetObserver(Device);
	WdfWaitLockAcquire(o->control, NULL);
	GuObserverCancel(o);
	WdfWaitLockAcquire(o->lock, NULL);
	GuObserverDropResources(o);
	o->cycle++;
	o->bus_status = o->map_status = STATUS_DEVICE_NOT_READY;
	if (!o->removed) {
		o->bus_status = GuOsBusAcquire(Device, &o->bus);
		if (NT_SUCCESS(o->bus_status) &&
		    GuOsConfigRead(o->bus, 0x10, &o->mapped_bar, sizeof(o->mapped_bar)) == sizeof(o->mapped_bar))
			o->map_status = GuOsBar0Map(Device, Raw, Translated, o->mapped_bar,
				&o->mapping, &o->bar0, &o->bar0_bytes);
		o->prepared = TRUE;
	}
	/* PrepareHardware may precede decoding or D0: never read BAR0 here. */
	GuObserverCapture(o, GU_OBS_PREPARE, 0, TRUE, FALSE, 0);
	WdfWaitLockRelease(o->lock);
	WdfWaitLockRelease(o->control);
	return STATUS_SUCCESS;
}
static NTSTATUS GuObserverEvent(WDFDEVICE Device, ULONG Event, ULONG State,
	BOOLEAN ReadConfig, BOOLEAN ReadBar)
{
	GU_OBSERVER *o = GuGetObserver(Device);
	unsigned i;
	BOOLEAN cancel = Event == GU_OBS_D0_ENTRY || Event == GU_OBS_D0_EXIT ||
		Event == GU_OBS_SURPRISE || Event == GU_OBS_RELEASE ||
		Event == GU_OBS_SELF_MANAGED_SUSPEND || Event == GU_OBS_SELF_MANAGED_FLUSH ||
		Event == GU_OBS_SELF_MANAGED_CLEANUP || Event == GU_OBS_SELF_MANAGED_INIT ||
		Event == GU_OBS_SELF_MANAGED_RESTART;
	WdfWaitLockAcquire(o->control, NULL);
	if (cancel) GuObserverCancel(o);
	WdfWaitLockAcquire(o->lock, NULL);
	if (Event == GU_OBS_D0_ENTRY && !o->removed) {
		o->powered = TRUE;
		o->d0_epoch++;
	}
	if (Event == GU_OBS_SURPRISE) o->removed = TRUE;
	if (Event == GU_OBS_D0_EXIT || Event == GU_OBS_SURPRISE) o->powered = FALSE;
	if (Event == GU_OBS_RELEASE) GuObserverDropResources(o);
	GuObserverCapture(o, Event, State, ReadConfig, ReadBar, 0);
	if ((Event == GU_OBS_SELF_MANAGED_INIT || Event == GU_OBS_SELF_MANAGED_RESTART) &&
	    NT_SUCCESS(o->timer_status) && o->prepared && o->powered && !o->removed) {
		o->delayed_pending = (1u << RTL_NUMBER_OF(o->timers)) - 1u;
		o->delayed_start = GuOsClockUs();
		o->delayed_active = TRUE;
		for (i = 0; i < RTL_NUMBER_OF(o->timers); i++)
			(void)WdfTimerStart(o->timers[i], -(LONGLONG)GuObserverDelaysMs[i] * 10000);
	}
	WdfWaitLockRelease(o->lock);
	WdfWaitLockRelease(o->control);
	return STATUS_SUCCESS;
}
NTSTATUS GuObserverD0Entry(WDFDEVICE d, WDF_POWER_DEVICE_STATE state)
{ return GuObserverEvent(d, GU_OBS_D0_ENTRY, (ULONG)state, TRUE, TRUE); }
NTSTATUS GuObserverPostInterrupts(WDFDEVICE d, WDF_POWER_DEVICE_STATE state)
{ return GuObserverEvent(d, GU_OBS_D0_POST_INTERRUPTS, (ULONG)state, TRUE, TRUE); }
NTSTATUS GuObserverSelfManagedInit(WDFDEVICE d)
{ return GuObserverEvent(d, GU_OBS_SELF_MANAGED_INIT, 0, TRUE, TRUE); }
NTSTATUS GuObserverSelfManagedRestart(WDFDEVICE d)
{ return GuObserverEvent(d, GU_OBS_SELF_MANAGED_RESTART, 0, TRUE, TRUE); }
NTSTATUS GuObserverD0Exit(WDFDEVICE d, WDF_POWER_DEVICE_STATE state)
{ return GuObserverEvent(d, GU_OBS_D0_EXIT, (ULONG)state, FALSE, FALSE); }
NTSTATUS GuObserverSelfManagedSuspend(WDFDEVICE d)
{ return GuObserverEvent(d, GU_OBS_SELF_MANAGED_SUSPEND, 0, FALSE, FALSE); }
void GuObserverSelfManagedFlush(WDFDEVICE d)
{ (void)GuObserverEvent(d, GU_OBS_SELF_MANAGED_FLUSH, 0, FALSE, FALSE); }
void GuObserverSelfManagedCleanup(WDFDEVICE d)
{ (void)GuObserverEvent(d, GU_OBS_SELF_MANAGED_CLEANUP, 0, FALSE, FALSE); }
void GuObserverSurprise(WDFDEVICE d)
{ (void)GuObserverEvent(d, GU_OBS_SURPRISE, 0, FALSE, FALSE); }
NTSTATUS GuObserverRelease(WDFDEVICE d, WDFCMRESLIST translated)
{ UNREFERENCED_PARAMETER(translated); return GuObserverEvent(d, GU_OBS_RELEASE, 0, FALSE, FALSE); }
NTSTATUS GuObserverQueryStop(WDFDEVICE d)
{ return GuObserverEvent(d, GU_OBS_QUERY_STOP, 0, FALSE, FALSE); }
NTSTATUS GuObserverQueryRemove(WDFDEVICE d)
{ return GuObserverEvent(d, GU_OBS_QUERY_REMOVE, 0, FALSE, FALSE); }
