/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* One-shot reset/state probe, derived from the frozen MSE probe. Only MSE
 * writes and the OS function-level reset interface can mutate the device.
 * No BAR replay, MMIO writes, firmware or DMA buffer allocation. */
#include "pnp_reset_probe.h"
#include "pnp_chip.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"
typedef struct _GU_RESET_PROBE {
	WDFDEVICE device;
	WDFWAITLOCK lock;
	WDFDMAENABLER adapter;
	DEVICE_RESET_INTERFACE_STANDARD reset;
	FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS reset_parameters;
	KEVENT reset_event;
	volatile LONG completion_count;
	NTSTATUS completion_status;
	u64 completion_time;
	BOOLEAN reset_acquired;
	struct gu_os_bus *bus;
	struct gu_os_bar0 *mapping;
	void *bar0;
	size_t bar0_bytes;
	ULONG cycle, epoch, mapped_bar;
	NTSTATUS bus_status, map_status, adapter_status, write_status;
	BOOLEAN prepared, powered, fill_seen;
	volatile LONG removed, cancelled;
	struct gu_reset_probe_trace trace;
	struct gu_reset_probe_record record;
} GU_RESET_PROBE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_RESET_PROBE, GuGetMse);
typedef struct _GU_RESET_PROBE_LINK { WDFDEVICE device; } GU_RESET_PROBE_LINK;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_RESET_PROBE_LINK, GuResetProbeLink);
static EVT_WDF_DMA_ENABLER_FILL GuResetProbeFill;
static EVT_WDF_DMA_ENABLER_FLUSH GuResetProbeFlush;
static void GuResetProbeCapture(GU_RESET_PROBE *o, ULONG event, ULONG state, BOOLEAN config);
static BOOLEAN GuResetProbeConfigAllowed(GU_RESET_PROBE *o)
{
	return o->bus && !InterlockedCompareExchange(&o->removed, 0, 0) &&
		!InterlockedCompareExchange(&o->cancelled, 0, 0);
}
static BOOLEAN GuResetProbeLive(GU_RESET_PROBE *o)
{ return o->prepared && o->powered && GuResetProbeConfigAllowed(o); }
static void GuResetProbeTime(u64 t, ULONG *lo, ULONG *hi)
{ *lo = (ULONG)t; *hi = (ULONG)(t >> 32); }
static void GuResetProbeDropResources(GU_RESET_PROBE *o)
{
	if (o->reset_acquired) {
		o->reset.InterfaceDereference(o->reset.Context);
		o->reset_acquired = FALSE;
	}
	GuOsBar0Unmap(o->mapping); o->mapping = NULL; o->bar0 = NULL; o->bar0_bytes = 0;
	GuOsBusRelease(o->bus); o->bus = NULL;
	o->prepared = o->powered = FALSE;
}
NTSTATUS GuResetProbeInitialize(WDFDEVICE Device)
{
	WDF_OBJECT_ATTRIBUTES a;
	GU_RESET_PROBE *o;
	NTSTATUS status;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_RESET_PROBE);
	status = WdfObjectAllocateContext(Device, &a, (PVOID *)&o);
	if (status == STATUS_OBJECT_NAME_EXISTS) return STATUS_INVALID_DEVICE_STATE;
	if (!NT_SUCCESS(status)) return status;
	o->device = Device;
	o->bus_status = o->map_status = o->adapter_status = o->write_status = STATUS_DEVICE_NOT_READY;
	o->trace.OriginalCommand = o->trace.RequestedCommand = o->trace.EnabledCommand = ~0u;
	o->trace.RestoreBeforeCommand = o->trace.RestoreRequestedCommand = o->trace.RestoreCommand = ~0u;
	o->trace.EnableStatus = o->trace.RestoreStatus = (ULONG)STATUS_DEVICE_NOT_READY;
	o->trace.FirstGfwPlm = o->trace.FirstGfwBoot = o->trace.FirstGfwCpuctl = ~0u;
	o->trace.FirstGfwResult = (ULONG)-ENODEV;
	o->trace.ResetQueryStatus = o->trace.RequestStatus = o->trace.CompletionStatus =
		o->trace.WaitStatus = o->trace.ReenableStatus = (ULONG)STATUS_DEVICE_NOT_READY;
	o->trace.ReenableCommand = ~0u;
	KeInitializeEvent(&o->reset_event, NotificationEvent, FALSE);
	o->record.Magic = GU_RESET_PROBE_MAGIC;
	o->record.Version = GU_RESET_PROBE_VERSION;
	o->record.SampleBytes = sizeof(struct gu_reset_probe_sample);
	o->record.Capacity = GU_RESET_PROBE_CAPACITY;
	GuResetProbeTime(GuOsClockUs(), &o->record.LoadTimeLo, &o->record.LoadTimeHi);
	WDF_OBJECT_ATTRIBUTES_INIT(&a); a.ParentObject = Device;
	return WdfWaitLockCreate(&a, &o->lock);
}
void GuResetProbeCleanup(WDFDEVICE Device)
{
	/* WDF has already cleaned up children, including the adapter and lock.
	 * No child method or callback-producing deletion is legal here. */
	GuResetProbeDropResources(GuGetMse(Device));
}
void GuResetProbeCancel(WDFDEVICE Device, BOOLEAN Removed)
{
	GU_RESET_PROBE *o = GuGetMse(Device);
	/* Close admission BEFORE waiting for the transaction lock. The running
	 * Fill sees cancellation between each config/MMIO/write operation. */
	if (Removed) (void)InterlockedExchange(&o->removed, 1);
	(void)InterlockedExchange(&o->cancelled, 1);
}
static BOOLEAN GuResetProbeRead(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s,
	ULONG offset, void *buffer, ULONG bytes)
{
	RtlZeroMemory(buffer, bytes);
	if (GuResetProbeConfigAllowed(o) && GuOsConfigRead(o->bus, offset, buffer, bytes) == bytes) return TRUE;
	RtlZeroMemory(buffer, bytes);
	if (s->ReadFailureOffset == ~0u) s->ReadFailureOffset = offset;
	return FALSE;
}
static void GuResetProbeCaps(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s)
{
	u8 offset;
	u16 header, pm;
	u32 caps;
	u64 seen = 0, bit;
	if (!(s->Valid & GU_RP_VALID_STATUS) || !(s->PciStatus & 0x10)) return;
	if (!GuResetProbeRead(o, s, 0x34, &offset, sizeof(offset))) goto malformed;
	while (offset) {
		if (offset < 0x40 || offset > 0xfc || (offset & 3)) goto malformed;
		bit = 1ull << (offset / 4);
		if (seen & bit) goto malformed;
		seen |= bit;
		if (!GuResetProbeRead(o, s, offset, &header, sizeof(header))) goto malformed;
		if ((header & 0xff) == 1) {
			if (offset > 0xf8 || s->PmOffset) goto malformed;
			s->PmOffset = offset;
			if (GuResetProbeRead(o, s, offset + 4u, &pm, sizeof(pm))) {
				s->PmCsr = pm; s->Valid |= GU_RP_VALID_PMCSR;
			}
		}
		if ((header & 0xff) == 0x10) {
			if (offset > 0xf8 || s->PcieOffset) goto malformed;
			s->PcieOffset = offset;
			if (GuResetProbeRead(o, s, offset + 4u, &caps, sizeof(caps))) {
				s->PcieDeviceCaps = caps; s->Valid |= GU_RP_VALID_PCIE;
			}
		}
		offset = (u8)(header >> 8);
	}
	return;
malformed:
	s->Flags |= GU_RP_BAD_CAP_LIST;
}
static void GuResetProbeConfig(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s)
{
	u16 word;
	unsigned i;
	BOOLEAN bars = TRUE;
	s->Valid &= ~0x3fu;
	s->Flags = (o->prepared ? GU_RP_PREPARED : 0) | (o->powered ? GU_RP_POWERED : 0) |
		(o->removed ? GU_RP_IS_REMOVED : 0) | (o->adapter ? GU_RP_ADAPTER_PRESENT : 0);
	s->Identity = s->Command = s->PciStatus = s->PmOffset = s->PmCsr = 0;
	s->PcieOffset = s->PcieDeviceCaps = 0;
	RtlZeroMemory(s->Bars, sizeof(s->Bars));
	if (!GuResetProbeConfigAllowed(o)) return;
	if (GuResetProbeRead(o, s, 0, &s->Identity, sizeof(s->Identity))) s->Valid |= GU_RP_VALID_ID;
	if (GuResetProbeRead(o, s, 4, &word, sizeof(word))) { s->Command = word; s->Valid |= GU_RP_VALID_COMMAND; }
	if (GuResetProbeRead(o, s, 6, &word, sizeof(word))) { s->PciStatus = word; s->Valid |= GU_RP_VALID_STATUS; }
	for (i = 0; i < 6; i++)
		if (!GuResetProbeRead(o, s, 0x10u + 4u * i, &s->Bars[i], sizeof(s->Bars[i]))) bars = FALSE;
	if (bars) s->Valid |= GU_RP_VALID_BARS;
	GuResetProbeCaps(o, s);
}
static void GuResetProbeSnapshot(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s, ULONG event, ULONG state, BOOLEAN config)
{
	RtlZeroMemory(s, sizeof(*s));
	s->Cycle = o->cycle; s->Event = event; s->PowerState = state;
	GuResetProbeTime(GuOsClockUs(), &s->TimeLo, &s->TimeHi);
	s->ReadFailureOffset = ~0u; s->Chip = ~0u; s->GfwResult = (ULONG)-ENODEV;
	s->GfwPlm = s->GfwBoot = s->GfwCpuctl = s->FeaturePlm = s->Ss0 = s->Ss1 = s->Wpr2Hi = ~0u;
	s->BusStatus = (ULONG)o->bus_status; s->MapStatus = (ULONG)o->map_status;
	s->PreviousWriteStatus = (ULONG)o->write_status; s->AdapterStatus = (ULONG)o->adapter_status;
	s->D0Epoch = o->epoch; s->DmaProfile = (ULONG)WdfDmaProfilePacket;
	s->AddressWidth = 32; s->DmaVersion = 3; s->MaxLength = 16u * 1024u * 1024u;
	s->BarSkip = GU_RP_NOT_REQUESTED;
	if (config) GuResetProbeConfig(o, s);
	else s->Flags = (o->prepared ? GU_RP_PREPARED : 0) | (o->powered ? GU_RP_POWERED : 0) |
		(o->removed ? GU_RP_IS_REMOVED : 0) | (o->adapter ? GU_RP_ADAPTER_PRESENT : 0);
}
static void GuResetProbePersist(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s)
{
	DECLARE_CONST_UNICODE_STRING(valueName, L"Record");
	DECLARE_CONST_UNICODE_STRING(trialName, L"TrialRecord");
	WDFKEY key = NULL;
	s->Sequence = ++o->record.Sequence;
	s->Trace = o->trace;
	GuResetProbeTime(GuOsClockUs(), &s->EndLo, &s->EndHi);
	o->record.Latest = *s;
	if (o->record.Count < GU_RESET_PROBE_CAPACITY) o->record.Samples[o->record.Count++] = *s;
	else if (o->record.Dropped != ~0u) o->record.Dropped++;
	o->write_status = GuOsDeviceSubkey(o->device, L"GpuUnlockResetProbe", &key);
	if (NT_SUCCESS(o->write_status)) {
		o->write_status = WdfRegistryAssignValue(key, &valueName, REG_BINARY, (ULONG)sizeof(o->record), &o->record);
		/* Retain the attempted trial through later disarmed boot contexts.
		 * Ordinary lifecycle records in those contexts must not erase it. */
		if (NT_SUCCESS(o->write_status) && (o->trace.Flags & GU_RP_RESET_INTENT))
			o->write_status = WdfRegistryAssignValue(key, &trialName, REG_BINARY, (ULONG)sizeof(o->record), &o->record);
		WdfRegistryClose(key);
	}
}
static void GuResetProbeCapture(GU_RESET_PROBE *o, ULONG event, ULONG state, BOOLEAN config)
{
	struct gu_reset_probe_sample s;
	GuResetProbeSnapshot(o, &s, event, state, config);
	GuResetProbePersist(o, &s);
}
static ULONG GuResetProbeGate(GU_RESET_PROBE *o, const struct gu_reset_probe_sample *s, BOOLEAN require_mse)
{
	ULONG required = GU_RP_VALID_ID | GU_RP_VALID_COMMAND | GU_RP_VALID_STATUS | GU_RP_VALID_BARS;
	if (o->removed) return GU_RP_REMOVED;
	if (o->cancelled) return GU_RP_CANCELLED;
	if (!o->prepared || !o->powered) return GU_RP_NOT_D0;
	if (!o->adapter || !NT_SUCCESS(o->adapter_status)) return GU_RP_NO_ADAPTER;
	if ((s->Valid & required) != required || s->Identity != 0x249c10deu ||
	    s->Command == 0xffffu || s->PciStatus == 0xffffu || (s->Flags & GU_RP_BAD_CAP_LIST))
		return GU_RP_CONFIG_INVALID;
	if (!(s->Valid & GU_RP_VALID_PMCSR) || s->PmCsr == 0xffffu) return GU_RP_PM_UNKNOWN;
	if (s->PmCsr & 3) return GU_RP_PM_NOT_D0;
	if (!o->mapping || !o->bar0 || o->bar0_bytes < GU_FEAT_SS1_OFFSET + sizeof(u32)) return GU_RP_NO_MAPPING;
	if (s->Bars[0] != o->mapped_bar) return GU_RP_BAR_CHANGED;
	if (require_mse && !(s->Command & GU_PCI_COMMAND_MEMORY)) return GU_RP_DECODE_OFF;
	return GU_RP_READ;
}
static BOOLEAN GuResetProbeSameBars(const struct gu_reset_probe_sample *a, const struct gu_reset_probe_sample *b)
{
	unsigned i;
	if (!(a->Valid & GU_RP_VALID_BARS) || !(b->Valid & GU_RP_VALID_BARS)) return FALSE;
	for (i = 0; i < 6; i++) if (a->Bars[i] != b->Bars[i]) return FALSE;
	return TRUE;
}
/* The single write site. No caller-supplied offset/length or generic write
 * IOCTL exists. Never span the adjacent PCI Status word (RW1C fields). */
static NTSTATUS GuResetProbeWriteCommand(GU_RESET_PROBE *o, u16 value, ULONG *bytes, BOOLEAN *attempted)
{
	*bytes = 0; *attempted = FALSE;
	if (!GuResetProbeLive(o)) return STATUS_DEVICE_NOT_READY;
	if (!o->bus->interface.SetBusData) return STATUS_NOT_SUPPORTED;
	*attempted = TRUE;
	*bytes = o->bus->interface.SetBusData(o->bus->interface.Context,
		PCI_WHICHSPACE_CONFIG, &value, 0x04, sizeof(value));
	return *bytes == sizeof(value) ? STATUS_SUCCESS : STATUS_DATA_ERROR;
}
static BOOLEAN GuResetProbeInaccessible(ULONG value)
{ return value == ~0u || (value & 0xffff0000u) == 0xbadf0000u; }
static BOOLEAN GuResetProbeReg(GU_RESET_PROBE *o, ULONG offset, ULONG *value)
{
	if (!GuResetProbeLive(o)) return FALSE;
	*value = GuOsRegRead((const volatile u8 *)o->bar0 + offset);
	o->trace.MmioReads++;
	return TRUE;
}
static void GuResetProbeEntry(GU_RESET_PROBE *o, struct gu_reset_probe_sample *s, const struct gu_reset_probe_sample *before)
{
	struct gpu_unlock_gfw_sample gfw;
	u64 start, now, elapsed = 0;
	ULONG pause, gate;
	int result;
	s->BarSkip = GU_RP_READ;
	s->EntryAssessment = GU_RP_ENTRY_CANCELLED;
	if (!GuResetProbeReg(o, 0, &s->Chip)) return;
	s->Valid |= GU_RP_CHIP_SAMPLED;
	s->EntryAssessment = GU_RP_INACCESSIBLE;
	if (!s->Chip || GuResetProbeInaccessible(s->Chip)) return;
	s->Valid |= GU_RP_CHIP_READABLE;
	if (!GuPmcIsGa104(s->Chip)) { s->EntryAssessment = GU_RP_WRONG_CHIP; return; }
	start = GuOsClockUs();
	GuResetProbeTime(start, &o->trace.WaitStartLo, &o->trace.WaitStartHi);
	for (;;) {
		now = GuOsClockUs();
		elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
		/* A poll-count ceiling also bounds work if a broken clock stalls. */
		if (elapsed >= GU_GFW_TIMEOUT_US || o->trace.PollCount >= 2051u) {
			s->EntryAssessment = GU_RP_GFW_TIMEOUT; break;
		}
		GuResetProbeConfig(o, s);
		gate = GuResetProbeGate(o, s, TRUE);
		if (!gate && !GuResetProbeSameBars(before, s)) gate = GU_RP_BAR_CHANGED;
		if (gate) {
			s->BarSkip = o->trace.Gate = gate;
			s->EntryAssessment = o->cancelled || o->removed ? GU_RP_ENTRY_CANCELLED : GU_RP_CONFIG_CHANGED;
			break;
		}
		GuResetProbeTime(GuOsClockUs(), &o->trace.LastPollLo, &o->trace.LastPollHi);
		now = GuOsClockUs();
		if (now < start || now - start >= GU_GFW_TIMEOUT_US) { s->EntryAssessment = GU_RP_GFW_TIMEOUT; break; }
		s->Valid &= ~(GU_RP_GFW_SAMPLED | GU_RP_GFW_READABLE | GU_RP_GFW_READY);
		s->GfwPlm = s->GfwBoot = s->GfwCpuctl = ~0u;
		if (!GuResetProbeReg(o, GU_GFW_PLM_OFFSET, &s->GfwPlm) ||
		    !GuResetProbeReg(o, GU_GFW_BOOT_OFFSET, &s->GfwBoot) ||
		    !GuResetProbeReg(o, GU_GFW_CPUCTL_OFFSET, &s->GfwCpuctl)) {
			s->EntryAssessment = GU_RP_ENTRY_CANCELLED; break;
		}
		s->Valid |= GU_RP_GFW_SAMPLED;
		gfw.config_ok = true; gfw.plm = s->GfwPlm; gfw.boot = s->GfwBoot; gfw.cpuctl = s->GfwCpuctl;
		result = gpu_unlock_gfw_assess(&gfw); s->GfwResult = (ULONG)result;
		if (!o->trace.PollCount) {
			o->trace.FirstGfwPlm = s->GfwPlm; o->trace.FirstGfwBoot = s->GfwBoot;
			o->trace.FirstGfwCpuctl = s->GfwCpuctl; o->trace.FirstGfwResult = (ULONG)result;
		}
		o->trace.PollCount++;
		if (GuResetProbeInaccessible(s->GfwPlm) || GuResetProbeInaccessible(s->GfwBoot) || GuResetProbeInaccessible(s->GfwCpuctl)) {
			s->EntryAssessment = GU_RP_INACCESSIBLE; break;
		}
		s->Valid |= GU_RP_GFW_READABLE;
		if (!result) { s->Valid |= GU_RP_GFW_READY; break; }
		if (result != -EAGAIN) { s->EntryAssessment = GU_RP_INACCESSIBLE; break; }
		now = GuOsClockUs(); elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
		if (elapsed >= GU_GFW_TIMEOUT_US) { s->EntryAssessment = GU_RP_GFW_TIMEOUT; break; }
		pause = (ULONG)(GU_GFW_TIMEOUT_US - elapsed);
		if (pause > 1000u) pause = 1000u;
		/* Autonomous GFW only; never release start to wait for NVIDIA. */
		if (!GuResetProbeLive(o)) { s->EntryAssessment = GU_RP_ENTRY_CANCELLED; break; }
		GuOsDelayUs(pause);
	}
	now = GuOsClockUs(); elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
	GuResetProbeTime(elapsed, &o->trace.WaitElapsedLo, &o->trace.WaitElapsedHi);
	if (!(s->Valid & GU_RP_GFW_READY)) return;
	s->EntryAssessment = GU_RP_ENTRY_CANCELLED;
	if (!GuResetProbeReg(o, GU_FEAT_PLM_OFFSET, &s->FeaturePlm) ||
	    !GuResetProbeReg(o, GU_FEAT_SS0_OFFSET, &s->Ss0) ||
	    !GuResetProbeReg(o, GU_FEAT_SS1_OFFSET, &s->Ss1) ||
	    !GuResetProbeReg(o, 0x001fa828u, &s->Wpr2Hi)) return;
	s->Valid |= GU_RP_FEATURE_SAMPLED;
	s->EntryAssessment = GU_RP_INACCESSIBLE;
	/* An all-ones feature PLM can mean already open, as the engine records;
	 * do not call that a passing cold entry or infer the whole BAR is dead. */
	if ((s->FeaturePlm & 0xffff0000u) == 0xbadf0000u || GuResetProbeInaccessible(s->Ss0) ||
	    GuResetProbeInaccessible(s->Ss1) || GuResetProbeInaccessible(s->Wpr2Hi)) return;
	s->Valid |= GU_RP_FEATURE_READABLE;
	if (s->FeaturePlm == ~0u) s->Valid |= GU_RP_PLM_OPEN;
	if (!(s->Wpr2Hi >> 4)) s->Valid |= GU_RP_WPR2_DOWN;
	if (s->Ss0 == 0x88888888u && s->Ss1 == 8) s->Valid |= GU_RP_SELECTORS_UNLOCKED;
	if (s->FeaturePlm == ~0u || (s->Valid & GU_RP_SELECTORS_UNLOCKED)) s->EntryAssessment = GU_RP_ALREADY_UNLOCKED;
	else if (s->Wpr2Hi >> 4) s->EntryAssessment = GU_RP_WPR2_UP;
	else if (!(s->Valid & GU_RP_VALID_PCIE) || !(s->PcieDeviceCaps & (1u << 28))) s->EntryAssessment = GU_RP_FLR_UNCONFIRMED;
	else s->EntryAssessment = GU_RP_CANDIDATE;
}
/* Explicit Install creates ResetConsumed=0. Consume and flush the persistent
 * token before issuing a reset, so a bugcheck/reboot cannot repeat the trial.
 * Absence, read/write failure and unknown values are all disarmed. */
static NTSTATUS GuResetProbeToken(GU_RESET_PROBE *o, BOOLEAN consume)
{
	DECLARE_CONST_UNICODE_STRING(name, L"GpuUnlockResetProbe");
	DECLARE_CONST_UNICODE_STRING(value, L"ResetConsumed");
	WDFKEY scope = NULL, key = NULL;
	ULONG token = ~0u;
	NTSTATUS status;
	if (!GuResetProbeConfigAllowed(o)) return STATUS_DEVICE_NOT_READY;
	status = WdfDeviceOpenRegistryKey(o->device, PLUGPLAY_REGKEY_DEVICE,
		KEY_CREATE_SUB_KEY, WDF_NO_OBJECT_ATTRIBUTES, &scope);
	if (!NT_SUCCESS(status)) return status;
	status = WdfRegistryCreateKey(scope, &name, KEY_QUERY_VALUE | KEY_SET_VALUE,
		REG_OPTION_NON_VOLATILE, NULL, WDF_NO_OBJECT_ATTRIBUTES, &key);
	WdfRegistryClose(scope);
	if (!NT_SUCCESS(status)) return status;
	status = WdfRegistryQueryULong(key, &value, &token);
	if (status == STATUS_SUCCESS && token != 0) status = STATUS_INVALID_DEVICE_STATE;
	if (status == STATUS_SUCCESS && consume) {
		status = WdfRegistryAssignULong(key, &value, 1);
		if (status == STATUS_SUCCESS) status = ZwFlushKey(WdfRegistryWdmGetHandle(key));
		if (status == STATUS_SUCCESS) {
			status = WdfRegistryQueryULong(key, &value, &token);
			if (status == STATUS_SUCCESS && token != 1) status = STATUS_DATA_ERROR;
		}
	}
	WdfRegistryClose(key);
	return status;
}
static VOID GuResetProbeCompletion(NTSTATUS Status, PVOID Context)
{
	GU_RESET_PROBE *o = Context;
	if (InterlockedIncrement(&o->completion_count) == 1) {
		o->completion_status = Status;
		o->completion_time = GuOsClockUs();
	} else o->completion_status = STATUS_DATA_ERROR;
	KeMemoryBarrier();
	KeSetEvent(&o->reset_event, IO_NO_INCREMENT, FALSE);
}
static DECLSPEC_NORETURN void GuResetProbeFatal(GU_RESET_PROBE *o)
{
	/* An accepted request has no cancellation API. The context, callback
	 * code and reset must not escape into NVIDIA start or driver unload. */
	GuResetProbeCapture(o, GU_RP_AFTER_RESET, 0, FALSE);
#ifdef _MSC_VER
#pragma warning(suppress: 28159)
#endif
	KeBugCheckEx(0xE2475501u, 5, (ULONG_PTR)o->device,
		(ULONG_PTR)o->trace.WaitStatus, (ULONG_PTR)o->trace.CompletionCount);
}
static void GuResetProbeAttempt(GU_RESET_PROBE *o, const struct gu_reset_probe_sample *before,
	const struct gu_reset_probe_sample *entry)
{
	struct gu_reset_probe_sample pre, post, ready;
	LARGE_INTEGER timeout;
	NTSTATUS status;
	BOOLEAN attempted;
	ULONG bytes = 0, gate;
	o->trace.Outcome = GU_RP_RESET_STATE_FAILED;
	if (!o->reset_acquired) { o->trace.Outcome = GU_RP_RESET_UNAVAILABLE; return; }
	GuResetProbeSnapshot(o, &pre, GU_RP_BEFORE_RESET, 0, TRUE);
	gate = GuResetProbeGate(o, &pre, TRUE);
	if (!gate && (!GuResetProbeSameBars(before, &pre) ||
	    pre.Command != (before->Command | GU_PCI_COMMAND_MEMORY))) gate = GU_RP_CONFIG_INVALID;
	pre.BarSkip = o->trace.Gate = gate;
	if (gate) { o->trace.Outcome = GU_RP_RESET_STATE_FAILED; GuResetProbePersist(o, &pre); return; }
	o->trace.Flags |= GU_RP_RESET_INTENT;
	GuResetProbePersist(o, &pre);
	if (!NT_SUCCESS(o->write_status)) { o->trace.Gate = GU_RP_JOURNAL_FAILED; return; }
	if (GuResetProbeToken(o, TRUE) != STATUS_SUCCESS) {
		o->trace.Gate = GU_RP_NOT_ARMED; o->trace.Outcome = GU_RP_RESET_DISARMED; return;
	}
	o->trace.Flags |= GU_RP_RESET_CONSUMED;
	/* Persistence is outside the capture interval. Refresh admission after it
	 * so the recorded snapshot is never represented as an atomic reset read. */
	GuResetProbeConfig(o, &pre);
	gate = GuResetProbeGate(o, &pre, TRUE);
	if (!gate && (!GuResetProbeSameBars(before, &pre) ||
	    pre.Command != (before->Command | GU_PCI_COMMAND_MEMORY))) gate = GU_RP_CONFIG_INVALID;
	if (gate || !GuResetProbeLive(o)) { o->trace.Gate = gate; o->trace.Outcome = GU_RP_RESET_STATE_FAILED; return; }
	KeClearEvent(&o->reset_event);
	o->completion_count = 0; o->completion_status = STATUS_PENDING; o->completion_time = 0;
	o->reset_parameters.Size = sizeof(o->reset_parameters);
	o->reset_parameters.DeviceResetCompletion = GuResetProbeCompletion;
	o->reset_parameters.CompletionContext = o;
	o->trace.Flags |= GU_RP_RESET_ISSUED;
	GuResetProbeTime(GuOsClockUs(), &o->trace.RequestLo, &o->trace.RequestHi);
	status = o->reset.DeviceReset(o->reset.Context, FunctionLevelDeviceReset, 0, &o->reset_parameters);
	o->trace.RequestStatus = (ULONG)status;
	GuResetProbeTime(GuOsClockUs(), &o->trace.ReturnLo, &o->trace.ReturnHi);
	o->trace.Outcome = GU_RP_RESET_FAILED;
	if (status == STATUS_SUCCESS || status == STATUS_PENDING) {
		timeout.QuadPart = -50000000LL;
		o->trace.WaitStatus = (ULONG)KeWaitForSingleObject(&o->reset_event, Executive, KernelMode, FALSE, &timeout);
		KeMemoryBarrier();
		o->trace.CompletionCount = (ULONG)InterlockedCompareExchange(&o->completion_count, 0, 0);
		o->trace.CompletionStatus = (ULONG)o->completion_status;
		GuResetProbeTime(o->completion_time, &o->trace.CompletionLo, &o->trace.CompletionHi);
		if (o->trace.WaitStatus != (ULONG)STATUS_SUCCESS || o->trace.CompletionCount != 1)
			GuResetProbeFatal(o);
		o->trace.Flags |= GU_RP_RESET_COMPLETED;
	} else if (InterlockedCompareExchange(&o->completion_count, 0, 0)) {
		/* A refusal accompanied by callbacks violates the request contract. */
		o->trace.CompletionCount = (ULONG)o->completion_count;
		GuResetProbeFatal(o);
	}
	GuResetProbeSnapshot(o, &post, GU_RP_AFTER_RESET, 0, TRUE);
	GuResetProbePersist(o, &post);
	if (!(o->trace.Flags & GU_RP_RESET_COMPLETED) || o->completion_status != STATUS_SUCCESS) return;
	o->trace.Outcome = GU_RP_RESET_STATE_FAILED;
	gate = GuResetProbeGate(o, &post, FALSE);
	post.BarSkip = o->trace.Gate = gate;
	if (gate || !GuResetProbeSameBars(before, &post) ||
	    (post.Command & ~GU_PCI_COMMAND_MEMORY) != (before->Command & ~GU_PCI_COMMAND_MEMORY)) return;
	/* The OS reset provider owns BARs and the PCI header. If it dropped only
	 * MSE, reuse the already tested MSE write transport, never replay BAR/BME. */
	if (!(post.Command & GU_PCI_COMMAND_MEMORY)) {
		o->trace.ReenableStatus = (ULONG)GuResetProbeWriteCommand(o,
			(u16)(post.Command | GU_PCI_COMMAND_MEMORY), &bytes, &attempted);
		o->trace.ReenableBytes = bytes;
		if (!attempted || bytes != sizeof(u16) || o->trace.ReenableStatus != (ULONG)STATUS_SUCCESS) return;
	} else o->trace.ReenableStatus = (ULONG)STATUS_SUCCESS;
	GuResetProbeSnapshot(o, &ready, GU_RP_RESET_ENTRY, 0, TRUE);
	gate = GuResetProbeGate(o, &ready, TRUE);
	if (!gate && (!GuResetProbeSameBars(before, &ready) ||
	    ready.Command != (before->Command | GU_PCI_COMMAND_MEMORY))) gate = GU_RP_CONFIG_INVALID;
	ready.BarSkip = o->trace.Gate = gate;
	o->trace.ReenableCommand = ready.Command;
	if (!gate) {
		/* Give post-reset autonomous GFW a separate bounded observation budget. */
		o->trace.PollCount = 0;
		GuResetProbeEntry(o, &ready, before);
		if (ready.Chip == entry->Chip) o->trace.StateVerify |= GU_RP_VERIFY_CHIP;
		if ((ready.Valid & GU_RP_FEATURE_READABLE) && ready.Ss0 == entry->Ss0 &&
		    ready.Ss1 == entry->Ss1 && ready.FeaturePlm == entry->FeaturePlm && ready.Wpr2Hi == entry->Wpr2Hi)
			o->trace.StateVerify |= GU_RP_VERIFY_SELECTORS;
		if (ready.EntryAssessment == GU_RP_CANDIDATE) o->trace.StateVerify |= GU_RP_VERIFY_ENTRY;
	}
	GuResetProbePersist(o, &ready);
}
static void GuResetProbeRestore(GU_RESET_PROBE *o, const struct gu_reset_probe_sample *before)
{
	struct gu_reset_probe_sample s;
	ULONG requested = ~0u;
	BOOLEAN attempted = FALSE, exact = TRUE;
	GuResetProbeSnapshot(o, &s, GU_RP_AFTER_RESTORE, 0, TRUE);
	if (!(o->trace.Flags & (GU_RP_ENABLE_ATTEMPTED | GU_RP_RESET_ISSUED))) {
		/* The probe does not own an MSE bit that was already set on entry. */
		o->trace.RestoreStatus = (ULONG)STATUS_SUCCESS;
		GuResetProbePersist(o, &s); return;
	}
	o->trace.RestoreStatus = (ULONG)STATUS_DEVICE_NOT_READY;
	if (GuResetProbeGate(o, &s, FALSE) || !GuResetProbeSameBars(before, &s)) goto done;
	o->trace.RestoreBeforeCommand = s.Command;
	if ((s.Command & ~GU_PCI_COMMAND_MEMORY) != (o->trace.OriginalCommand & ~GU_PCI_COMMAND_MEMORY))
		o->trace.Flags |= GU_RP_COMMAND_CHANGED;
	requested = (s.Command & ~GU_PCI_COMMAND_MEMORY) | (o->trace.OriginalCommand & GU_PCI_COMMAND_MEMORY);
	o->trace.RestoreRequestedCommand = requested;
	if (requested != s.Command) {
		o->trace.RestoreStatus = (ULONG)GuResetProbeWriteCommand(o, (u16)requested, &o->trace.RestoreBytes, &attempted);
		if (attempted) o->trace.Flags |= GU_RP_RESTORE_ATTEMPTED;
		exact = attempted && o->trace.RestoreBytes == sizeof(u16);
	} else o->trace.RestoreStatus = (ULONG)STATUS_SUCCESS;
	/* Read back even a reported short write; it may have changed MSE. */
	GuResetProbeConfig(o, &s);
	if (!GuResetProbeGate(o, &s, FALSE) && GuResetProbeSameBars(before, &s)) {
		o->trace.RestoreCommand = s.Command;
		if (exact && s.Command == requested) o->trace.Flags |= GU_RP_RESTORE_VERIFIED;
		else o->trace.RestoreStatus = (ULONG)STATUS_DATA_ERROR;
	}
done:
	if (!(o->trace.Flags & GU_RP_RESTORE_VERIFIED)) o->trace.Outcome = GU_RP_RESTORE_UNVERIFIED;
	else if (o->trace.Flags & GU_RP_COMMAND_CHANGED) o->trace.Outcome = GU_RP_STATE_CHANGED;
	else if ((o->trace.Flags & GU_RP_RESET_COMPLETED) && o->trace.CompletionStatus == (ULONG)STATUS_SUCCESS) {
		if ((s.Valid & GU_RP_VALID_ID) && s.Identity == before->Identity) o->trace.StateVerify |= GU_RP_VERIFY_ID;
		if (GuResetProbeSameBars(before, &s)) o->trace.StateVerify |= GU_RP_VERIFY_BARS;
		if ((s.Valid & GU_RP_VALID_COMMAND) && s.Command == before->Command) o->trace.StateVerify |= GU_RP_VERIFY_COMMAND;
		if ((s.Valid & GU_RP_VALID_PMCSR) && !(s.PmCsr & 3)) o->trace.StateVerify |= GU_RP_VERIFY_PM;
		if (o->trace.StateVerify == GU_RP_VERIFY_ALL && !o->cancelled && !o->removed) {
			o->trace.Flags |= GU_RP_STATE_VERIFIED;
			o->trace.Outcome = GU_RP_RESET_COMPLETE;
		}
	}
	GuResetProbePersist(o, &s);
}
static void GuResetProbeRun(GU_RESET_PROBE *o)
{
	struct gu_reset_probe_sample before, enabled, entry;
	BOOLEAN attempted = FALSE;
	ULONG gate;
	GuResetProbeSnapshot(o, &before, GU_RP_FILL_BEFORE, 0, TRUE);
	gate = GuResetProbeGate(o, &before, FALSE);
	if (o->cycle != 1) gate = GU_RP_NOT_FIRST_PREPARE;
	if (!gate && GuResetProbeToken(o, FALSE) != STATUS_SUCCESS) gate = GU_RP_NOT_ARMED;
	before.BarSkip = o->trace.Gate = gate;
	o->trace.Flags |= GU_RP_RUN_STARTED;
	o->trace.Outcome = GU_RP_SKIPPED;
	if (gate == GU_RP_NOT_ARMED) o->trace.Outcome = GU_RP_RESET_DISARMED;
	/* Best-effort journal before any PCI mutation. One value per event. */
	GuResetProbePersist(o, &before);
	if (gate) goto finish;
	if (!NT_SUCCESS(o->write_status)) { o->trace.Gate = GU_RP_JOURNAL_FAILED; goto finish; }
	o->trace.Flags |= GU_RP_ORIGINAL_VALID;
	o->trace.Outcome = GU_RP_PENDING;
	o->trace.OriginalCommand = before.Command;
	o->trace.RequestedCommand = before.Command | GU_PCI_COMMAND_MEMORY;
	if (!(before.Command & GU_PCI_COMMAND_MEMORY)) {
		o->trace.EnableStatus = (ULONG)GuResetProbeWriteCommand(o, (u16)o->trace.RequestedCommand,
			&o->trace.EnableBytes, &attempted);
		if (attempted) o->trace.Flags |= GU_RP_ENABLE_ATTEMPTED;
		if (attempted && o->trace.EnableBytes == sizeof(u16)) o->trace.Flags |= GU_RP_ENABLE_EXACT;
	} else o->trace.EnableStatus = (ULONG)STATUS_SUCCESS;
	GuResetProbeSnapshot(o, &enabled, GU_RP_AFTER_ENABLE, 0, TRUE);
	gate = GuResetProbeGate(o, &enabled, TRUE);
	if (!gate && !GuResetProbeSameBars(&before, &enabled)) gate = GU_RP_BAR_CHANGED;
	if (enabled.Valid & GU_RP_VALID_COMMAND) {
		o->trace.EnabledCommand = enabled.Command;
		if ((enabled.Command & ~GU_PCI_COMMAND_MEMORY) != (before.Command & ~GU_PCI_COMMAND_MEMORY))
			o->trace.Flags |= GU_RP_COMMAND_CHANGED;
	}
	if (!gate && enabled.Command != o->trace.RequestedCommand) gate = GU_RP_CONFIG_INVALID;
	o->trace.Gate = enabled.BarSkip = gate;
	if (!gate && o->trace.EnableStatus == (ULONG)STATUS_SUCCESS) o->trace.Flags |= GU_RP_ENABLE_VERIFIED;
	GuResetProbePersist(o, &enabled);
	o->trace.Outcome = GU_RP_ENABLE_FAILED;
	if (o->trace.Flags & GU_RP_ENABLE_VERIFIED) {
		GuResetProbeSnapshot(o, &entry, GU_RP_ENTRY, 0, TRUE);
		gate = GuResetProbeGate(o, &entry, TRUE);
		if (!gate && !GuResetProbeSameBars(&before, &entry)) gate = GU_RP_BAR_CHANGED;
		entry.BarSkip = o->trace.Gate = gate;
		if (!gate) GuResetProbeEntry(o, &entry, &before);
		else entry.EntryAssessment = o->cancelled || o->removed ? GU_RP_ENTRY_CANCELLED : GU_RP_CONFIG_CHANGED;
		o->trace.Outcome = entry.EntryAssessment == GU_RP_CANDIDATE ? GU_RP_ENTRY_CANDIDATE : GU_RP_ENTRY_BLOCKED;
		if (o->cancelled || o->removed) {
			o->trace.Outcome = GU_RP_RUN_CANCELLED;
			entry.BarSkip = o->trace.Gate = o->removed ? GU_RP_REMOVED : GU_RP_CANCELLED;
		}
		GuResetProbePersist(o, &entry);
		if (entry.EntryAssessment == GU_RP_CANDIDATE) GuResetProbeAttempt(o, &before, &entry);
	}
	GuResetProbeRestore(o, &before);
finish:
	o->trace.Flags |= GU_RP_RUN_FINISHED;
	GuResetProbeCapture(o, GU_RP_FINISH, 0, FALSE);
}
NTSTATUS GuResetProbePrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	GU_RESET_PROBE *o = GuGetMse(Device);
	WDF_DMA_ENABLER_CONFIG c;
	WDF_OBJECT_ATTRIBUTES a;
	WdfWaitLockAcquire(o->lock, NULL);
	/* ReleaseHardware normally deleted the previous adapter. This fallback
	 * also prevents leaks on a repeated prepare in the offline fault model. */
	if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
	GuResetProbeDropResources(o);
	o->cycle++;
	if (!o->removed) (void)InterlockedExchange(&o->cancelled, 0);
	o->bus_status = o->map_status = o->adapter_status = STATUS_DEVICE_NOT_READY;
	if (!o->removed) {
		o->bus_status = GuOsBusAcquire(Device, &o->bus);
		if (NT_SUCCESS(o->bus_status) && GuResetProbeConfigAllowed(o) &&
		    GuOsConfigRead(o->bus, 0x10, &o->mapped_bar, sizeof(o->mapped_bar)) == sizeof(o->mapped_bar))
			o->map_status = GuOsBar0Map(Device, Raw, Translated, o->mapped_bar, &o->mapping, &o->bar0, &o->bar0_bytes);
		o->prepared = TRUE;
		if (o->cycle == 1) {
			static const GUID guid = {0x649fdf26, 0x3bc0, 0x4813,
				{0xad,0x24,0x7e,0x0c,0x1e,0xda,0x3f,0xa3}};
			RtlZeroMemory(&o->reset, sizeof(o->reset));
			o->trace.ResetQueryStatus = (ULONG)WdfFdoQueryForInterface(Device, &guid,
				(PINTERFACE)&o->reset, sizeof(o->reset), DEVICE_RESET_INTERFACE_VERSION_1, NULL);
			if (NT_SUCCESS((NTSTATUS)o->trace.ResetQueryStatus)) {
				o->trace.ResetInterfaceSize = o->reset.Size;
				o->trace.ResetInterfaceVersion = o->reset.Version;
				o->trace.SupportedResetTypes = o->reset.SupportedResetTypes;
				o->reset_acquired = o->reset.Size >= FIELD_OFFSET(DEVICE_RESET_INTERFACE_STANDARD, Reserved) + sizeof(PVOID) &&
					o->reset.Version == DEVICE_RESET_INTERFACE_VERSION_1 && o->reset.DeviceReset &&
					o->reset.InterfaceDereference && (o->reset.SupportedResetTypes & (1u << FunctionLevelDeviceReset));
				if (!o->reset_acquired && o->reset.InterfaceDereference) o->reset.InterfaceDereference(o->reset.Context);
			}
		}
	}
	GuResetProbeCapture(o, GU_RP_PRE_ADAPTER, 0, TRUE);
	if (!o->removed && !o->cancelled) {
		WdfDeviceSetAlignmentRequirement(Device, PAGE_SIZE - 1);
		WDF_DMA_ENABLER_CONFIG_INIT(&c, WdfDmaProfilePacket, 16u * 1024u * 1024u);
		c.AddressWidthOverride = 32; c.WdmDmaVersionOverride = 3;
		c.EvtDmaEnablerFill = GuResetProbeFill; c.EvtDmaEnablerFlush = GuResetProbeFlush;
		WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_RESET_PROBE_LINK);
		o->adapter_status = WdfDmaEnablerCreate(Device, &c, &a, &o->adapter);
		if (NT_SUCCESS(o->adapter_status)) GuResetProbeLink(o->adapter)->device = Device;
	}
	GuResetProbeCapture(o, GU_RP_POST_ADAPTER, 0, TRUE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuResetProbeFill(WDFDMAENABLER Adapter)
{
	GU_RESET_PROBE *o = GuGetMse(GuResetProbeLink(Adapter)->device);
	WdfWaitLockAcquire(o->lock, NULL);
	if (!o->fill_seen) {
		o->fill_seen = TRUE;
		GuResetProbeRun(o);
	} else GuResetProbeCapture(o, GU_RP_FILL_LATER, 0, TRUE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuResetProbeEvent(WDFDEVICE Device, ULONG event, ULONG state)
{
	GU_RESET_PROBE *o = GuGetMse(Device);
	if (event == GU_RP_D0_EXIT || event == GU_RP_FLUSH || event == GU_RP_RELEASE ||
	    event == GU_RP_SURPRISE || event == GU_RP_QUERY_STOP || event == GU_RP_QUERY_REMOVE)
		GuResetProbeCancel(Device, event == GU_RP_SURPRISE);
	WdfWaitLockAcquire(o->lock, NULL);
	if (event == GU_RP_D0_ENTRY && !o->removed) {
		o->powered = TRUE; o->epoch++;
		(void)InterlockedExchange(&o->cancelled, 0);
	}
	if (event == GU_RP_D0_EXIT || event == GU_RP_SURPRISE || event == GU_RP_FLUSH) o->powered = FALSE;
	if (event == GU_RP_RELEASE) {
		if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
		GuResetProbeDropResources(o);
	}
	GuResetProbeCapture(o, event, state, event == GU_RP_D0_ENTRY);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuResetProbeFlush(WDFDMAENABLER Adapter)
{ return GuResetProbeEvent(GuResetProbeLink(Adapter)->device, GU_RP_FLUSH, 0); }
NTSTATUS GuResetProbeD0Entry(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuResetProbeEvent(d, GU_RP_D0_ENTRY, (ULONG)s); }
NTSTATUS GuResetProbeD0Exit(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuResetProbeEvent(d, GU_RP_D0_EXIT, (ULONG)s); }
NTSTATUS GuResetProbeRelease(WDFDEVICE d, WDFCMRESLIST translated)
{ UNREFERENCED_PARAMETER(translated); return GuResetProbeEvent(d, GU_RP_RELEASE, 0); }
void GuResetProbeSurprise(WDFDEVICE d)
{ (void)GuResetProbeEvent(d, GU_RP_SURPRISE, 0); }
NTSTATUS GuResetProbeQueryStop(WDFDEVICE d)
{ return GuResetProbeEvent(d, GU_RP_QUERY_STOP, 0); }
NTSTATUS GuResetProbeQueryRemove(WDFDEVICE d)
{ return GuResetProbeEvent(d, GU_RP_QUERY_REMOVE, 0); }
