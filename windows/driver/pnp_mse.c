/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Controlled PCI Command.MSE experiment. The only write transport below is
 * a 16-bit Command-word write through this device's acquired bus interface.
 * No BAR/capability, MMIO, firmware, DMA-buffer or reset write paths exist.
 * This header write is experimental, outside Microsoft's driver contract. */
#include "pnp_mse.h"
#include "pnp_chip.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"
typedef struct _GU_MSE {
	WDFDEVICE device;
	WDFWAITLOCK lock;
	WDFDMAENABLER adapter;
	struct gu_os_bus *bus;
	struct gu_os_bar0 *mapping;
	void *bar0;
	size_t bar0_bytes;
	ULONG cycle, epoch, mapped_bar;
	NTSTATUS bus_status, map_status, adapter_status, write_status;
	BOOLEAN prepared, powered, fill_seen;
	volatile LONG removed, cancelled;
	struct gu_mse_trace trace;
	struct gu_mse_record record;
} GU_MSE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_MSE, GuGetMse);
typedef struct _GU_MSE_LINK { WDFDEVICE device; } GU_MSE_LINK;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_MSE_LINK, GuMseLink);
static EVT_WDF_DMA_ENABLER_FILL GuMseFill;
static EVT_WDF_DMA_ENABLER_FLUSH GuMseFlush;
static void GuMseCapture(GU_MSE *o, ULONG event, ULONG state, BOOLEAN config);
static BOOLEAN GuMseConfigAllowed(GU_MSE *o)
{
	return o->bus && !InterlockedCompareExchange(&o->removed, 0, 0) &&
		!InterlockedCompareExchange(&o->cancelled, 0, 0);
}
static BOOLEAN GuMseLive(GU_MSE *o)
{ return o->prepared && o->powered && GuMseConfigAllowed(o); }
static void GuMseTime(u64 t, ULONG *lo, ULONG *hi)
{ *lo = (ULONG)t; *hi = (ULONG)(t >> 32); }
static void GuMseDropResources(GU_MSE *o)
{
	GuOsBar0Unmap(o->mapping); o->mapping = NULL; o->bar0 = NULL; o->bar0_bytes = 0;
	GuOsBusRelease(o->bus); o->bus = NULL;
	o->prepared = o->powered = FALSE;
}
NTSTATUS GuMseInitialize(WDFDEVICE Device)
{
	WDF_OBJECT_ATTRIBUTES a;
	GU_MSE *o;
	NTSTATUS status;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_MSE);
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
	o->record.Magic = GU_MSE_MAGIC;
	o->record.Version = GU_MSE_VERSION;
	o->record.SampleBytes = sizeof(struct gu_mse_sample);
	o->record.Capacity = GU_MSE_CAPACITY;
	GuMseTime(GuOsClockUs(), &o->record.LoadTimeLo, &o->record.LoadTimeHi);
	WDF_OBJECT_ATTRIBUTES_INIT(&a); a.ParentObject = Device;
	return WdfWaitLockCreate(&a, &o->lock);
}
void GuMseCleanup(WDFDEVICE Device)
{
	/* WDF has already cleaned up children, including the adapter and lock.
	 * No child method or callback-producing deletion is legal here. */
	GuMseDropResources(GuGetMse(Device));
}
void GuMseCancel(WDFDEVICE Device, BOOLEAN Removed)
{
	GU_MSE *o = GuGetMse(Device);
	/* Close admission BEFORE waiting for the transaction lock. The running
	 * Fill sees cancellation between each config/MMIO/write operation. */
	if (Removed) (void)InterlockedExchange(&o->removed, 1);
	(void)InterlockedExchange(&o->cancelled, 1);
}
static BOOLEAN GuMseRead(GU_MSE *o, struct gu_mse_sample *s,
	ULONG offset, void *buffer, ULONG bytes)
{
	RtlZeroMemory(buffer, bytes);
	if (GuMseConfigAllowed(o) && GuOsConfigRead(o->bus, offset, buffer, bytes) == bytes) return TRUE;
	RtlZeroMemory(buffer, bytes);
	if (s->ReadFailureOffset == ~0u) s->ReadFailureOffset = offset;
	return FALSE;
}
static void GuMseCaps(GU_MSE *o, struct gu_mse_sample *s)
{
	u8 offset;
	u16 header, pm;
	u32 caps;
	u64 seen = 0, bit;
	if (!(s->Valid & GU_MS_VALID_STATUS) || !(s->PciStatus & 0x10)) return;
	if (!GuMseRead(o, s, 0x34, &offset, sizeof(offset))) goto malformed;
	while (offset) {
		if (offset < 0x40 || offset > 0xfc || (offset & 3)) goto malformed;
		bit = 1ull << (offset / 4);
		if (seen & bit) goto malformed;
		seen |= bit;
		if (!GuMseRead(o, s, offset, &header, sizeof(header))) goto malformed;
		if ((header & 0xff) == 1) {
			if (offset > 0xf8 || s->PmOffset) goto malformed;
			s->PmOffset = offset;
			if (GuMseRead(o, s, offset + 4u, &pm, sizeof(pm))) {
				s->PmCsr = pm; s->Valid |= GU_MS_VALID_PMCSR;
			}
		}
		if ((header & 0xff) == 0x10) {
			if (offset > 0xf8 || s->PcieOffset) goto malformed;
			s->PcieOffset = offset;
			if (GuMseRead(o, s, offset + 4u, &caps, sizeof(caps))) {
				s->PcieDeviceCaps = caps; s->Valid |= GU_MS_VALID_PCIE;
			}
		}
		offset = (u8)(header >> 8);
	}
	return;
malformed:
	s->Flags |= GU_MS_BAD_CAP_LIST;
}
static void GuMseConfig(GU_MSE *o, struct gu_mse_sample *s)
{
	u16 word;
	unsigned i;
	BOOLEAN bars = TRUE;
	s->Valid &= ~0x3fu;
	s->Flags = (o->prepared ? GU_MS_PREPARED : 0) | (o->powered ? GU_MS_POWERED : 0) |
		(o->removed ? GU_MS_IS_REMOVED : 0) | (o->adapter ? GU_MS_ADAPTER_PRESENT : 0);
	s->Identity = s->Command = s->PciStatus = s->PmOffset = s->PmCsr = 0;
	s->PcieOffset = s->PcieDeviceCaps = 0;
	RtlZeroMemory(s->Bars, sizeof(s->Bars));
	if (!GuMseConfigAllowed(o)) return;
	if (GuMseRead(o, s, 0, &s->Identity, sizeof(s->Identity))) s->Valid |= GU_MS_VALID_ID;
	if (GuMseRead(o, s, 4, &word, sizeof(word))) { s->Command = word; s->Valid |= GU_MS_VALID_COMMAND; }
	if (GuMseRead(o, s, 6, &word, sizeof(word))) { s->PciStatus = word; s->Valid |= GU_MS_VALID_STATUS; }
	for (i = 0; i < 6; i++)
		if (!GuMseRead(o, s, 0x10u + 4u * i, &s->Bars[i], sizeof(s->Bars[i]))) bars = FALSE;
	if (bars) s->Valid |= GU_MS_VALID_BARS;
	GuMseCaps(o, s);
}
static void GuMseSnapshot(GU_MSE *o, struct gu_mse_sample *s, ULONG event, ULONG state, BOOLEAN config)
{
	RtlZeroMemory(s, sizeof(*s));
	s->Cycle = o->cycle; s->Event = event; s->PowerState = state;
	GuMseTime(GuOsClockUs(), &s->TimeLo, &s->TimeHi);
	s->ReadFailureOffset = ~0u; s->Chip = ~0u; s->GfwResult = (ULONG)-ENODEV;
	s->GfwPlm = s->GfwBoot = s->GfwCpuctl = s->FeaturePlm = s->Ss0 = s->Ss1 = s->Wpr2Hi = ~0u;
	s->BusStatus = (ULONG)o->bus_status; s->MapStatus = (ULONG)o->map_status;
	s->PreviousWriteStatus = (ULONG)o->write_status; s->AdapterStatus = (ULONG)o->adapter_status;
	s->D0Epoch = o->epoch; s->DmaProfile = (ULONG)WdfDmaProfilePacket;
	s->AddressWidth = 32; s->DmaVersion = 3; s->MaxLength = 16u * 1024u * 1024u;
	s->BarSkip = GU_MS_NOT_REQUESTED;
	if (config) GuMseConfig(o, s);
	else s->Flags = (o->prepared ? GU_MS_PREPARED : 0) | (o->powered ? GU_MS_POWERED : 0) |
		(o->removed ? GU_MS_IS_REMOVED : 0) | (o->adapter ? GU_MS_ADAPTER_PRESENT : 0);
}
static void GuMsePersist(GU_MSE *o, struct gu_mse_sample *s)
{
	DECLARE_CONST_UNICODE_STRING(valueName, L"Record");
	WDFKEY key = NULL;
	s->Sequence = ++o->record.Sequence;
	s->Trace = o->trace;
	GuMseTime(GuOsClockUs(), &s->EndLo, &s->EndHi);
	o->record.Latest = *s;
	if (o->record.Count < GU_MSE_CAPACITY) o->record.Samples[o->record.Count++] = *s;
	else if (o->record.Dropped != ~0u) o->record.Dropped++;
	o->write_status = GuOsDeviceSubkey(o->device, L"GpuUnlockMseProbe", &key);
	if (NT_SUCCESS(o->write_status)) {
		o->write_status = WdfRegistryAssignValue(key, &valueName, REG_BINARY, (ULONG)sizeof(o->record), &o->record);
		WdfRegistryClose(key);
	}
}
static void GuMseCapture(GU_MSE *o, ULONG event, ULONG state, BOOLEAN config)
{
	struct gu_mse_sample s;
	GuMseSnapshot(o, &s, event, state, config);
	GuMsePersist(o, &s);
}
static ULONG GuMseGate(GU_MSE *o, const struct gu_mse_sample *s, BOOLEAN require_mse)
{
	ULONG required = GU_MS_VALID_ID | GU_MS_VALID_COMMAND | GU_MS_VALID_STATUS | GU_MS_VALID_BARS;
	if (o->removed) return GU_MS_REMOVED;
	if (o->cancelled) return GU_MS_CANCELLED;
	if (!o->prepared || !o->powered) return GU_MS_NOT_D0;
	if (!o->adapter || !NT_SUCCESS(o->adapter_status)) return GU_MS_NO_ADAPTER;
	if ((s->Valid & required) != required || s->Identity != 0x249c10deu ||
	    s->Command == 0xffffu || s->PciStatus == 0xffffu || (s->Flags & GU_MS_BAD_CAP_LIST))
		return GU_MS_CONFIG_INVALID;
	if (!(s->Valid & GU_MS_VALID_PMCSR) || s->PmCsr == 0xffffu) return GU_MS_PM_UNKNOWN;
	if (s->PmCsr & 3) return GU_MS_PM_NOT_D0;
	if (!o->mapping || !o->bar0 || o->bar0_bytes < GU_FEAT_SS1_OFFSET + sizeof(u32)) return GU_MS_NO_MAPPING;
	if (s->Bars[0] != o->mapped_bar) return GU_MS_BAR_CHANGED;
	if (require_mse && !(s->Command & GU_PCI_COMMAND_MEMORY)) return GU_MS_DECODE_OFF;
	return GU_MS_READ;
}
static BOOLEAN GuMseSameBars(const struct gu_mse_sample *a, const struct gu_mse_sample *b)
{
	unsigned i;
	if (!(a->Valid & GU_MS_VALID_BARS) || !(b->Valid & GU_MS_VALID_BARS)) return FALSE;
	for (i = 0; i < 6; i++) if (a->Bars[i] != b->Bars[i]) return FALSE;
	return TRUE;
}
/* The single write site. No caller-supplied offset/length or generic write
 * IOCTL exists. Never span the adjacent PCI Status word (RW1C fields). */
static NTSTATUS GuMseWriteCommand(GU_MSE *o, u16 value, ULONG *bytes, BOOLEAN *attempted)
{
	*bytes = 0; *attempted = FALSE;
	if (!GuMseLive(o)) return STATUS_DEVICE_NOT_READY;
	if (!o->bus->interface.SetBusData) return STATUS_NOT_SUPPORTED;
	*attempted = TRUE;
	*bytes = o->bus->interface.SetBusData(o->bus->interface.Context,
		PCI_WHICHSPACE_CONFIG, &value, 0x04, sizeof(value));
	return *bytes == sizeof(value) ? STATUS_SUCCESS : STATUS_DATA_ERROR;
}
static BOOLEAN GuMseInaccessible(ULONG value)
{ return value == ~0u || (value & 0xffff0000u) == 0xbadf0000u; }
static BOOLEAN GuMseReg(GU_MSE *o, ULONG offset, ULONG *value)
{
	if (!GuMseLive(o)) return FALSE;
	*value = GuOsRegRead((const volatile u8 *)o->bar0 + offset);
	o->trace.MmioReads++;
	return TRUE;
}
static void GuMseEntry(GU_MSE *o, struct gu_mse_sample *s, const struct gu_mse_sample *before)
{
	struct gpu_unlock_gfw_sample gfw;
	u64 start, now, elapsed = 0;
	ULONG pause, gate;
	int result;
	s->BarSkip = GU_MS_READ;
	s->EntryAssessment = GU_MS_ENTRY_CANCELLED;
	if (!GuMseReg(o, 0, &s->Chip)) return;
	s->Valid |= GU_MS_CHIP_SAMPLED;
	s->EntryAssessment = GU_MS_INACCESSIBLE;
	if (!s->Chip || GuMseInaccessible(s->Chip)) return;
	s->Valid |= GU_MS_CHIP_READABLE;
	if (!GuPmcIsGa104(s->Chip)) { s->EntryAssessment = GU_MS_WRONG_CHIP; return; }
	start = GuOsClockUs();
	GuMseTime(start, &o->trace.WaitStartLo, &o->trace.WaitStartHi);
	for (;;) {
		now = GuOsClockUs();
		elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
		/* A poll-count ceiling also bounds work if a broken clock stalls. */
		if (elapsed >= GU_GFW_TIMEOUT_US || o->trace.PollCount >= 2051u) {
			s->EntryAssessment = GU_MS_GFW_TIMEOUT; break;
		}
		GuMseConfig(o, s);
		gate = GuMseGate(o, s, TRUE);
		if (!gate && !GuMseSameBars(before, s)) gate = GU_MS_BAR_CHANGED;
		if (gate) {
			s->BarSkip = o->trace.Gate = gate;
			s->EntryAssessment = o->cancelled || o->removed ? GU_MS_ENTRY_CANCELLED : GU_MS_CONFIG_CHANGED;
			break;
		}
		GuMseTime(GuOsClockUs(), &o->trace.LastPollLo, &o->trace.LastPollHi);
		now = GuOsClockUs();
		if (now < start || now - start >= GU_GFW_TIMEOUT_US) { s->EntryAssessment = GU_MS_GFW_TIMEOUT; break; }
		s->Valid &= ~(GU_MS_GFW_SAMPLED | GU_MS_GFW_READABLE | GU_MS_GFW_READY);
		s->GfwPlm = s->GfwBoot = s->GfwCpuctl = ~0u;
		if (!GuMseReg(o, GU_GFW_PLM_OFFSET, &s->GfwPlm) ||
		    !GuMseReg(o, GU_GFW_BOOT_OFFSET, &s->GfwBoot) ||
		    !GuMseReg(o, GU_GFW_CPUCTL_OFFSET, &s->GfwCpuctl)) {
			s->EntryAssessment = GU_MS_ENTRY_CANCELLED; break;
		}
		s->Valid |= GU_MS_GFW_SAMPLED;
		gfw.config_ok = true; gfw.plm = s->GfwPlm; gfw.boot = s->GfwBoot; gfw.cpuctl = s->GfwCpuctl;
		result = gpu_unlock_gfw_assess(&gfw); s->GfwResult = (ULONG)result;
		if (!o->trace.PollCount) {
			o->trace.FirstGfwPlm = s->GfwPlm; o->trace.FirstGfwBoot = s->GfwBoot;
			o->trace.FirstGfwCpuctl = s->GfwCpuctl; o->trace.FirstGfwResult = (ULONG)result;
		}
		o->trace.PollCount++;
		if (GuMseInaccessible(s->GfwPlm) || GuMseInaccessible(s->GfwBoot) || GuMseInaccessible(s->GfwCpuctl)) {
			s->EntryAssessment = GU_MS_INACCESSIBLE; break;
		}
		s->Valid |= GU_MS_GFW_READABLE;
		if (!result) { s->Valid |= GU_MS_GFW_READY; break; }
		if (result != -EAGAIN) { s->EntryAssessment = GU_MS_INACCESSIBLE; break; }
		now = GuOsClockUs(); elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
		if (elapsed >= GU_GFW_TIMEOUT_US) { s->EntryAssessment = GU_MS_GFW_TIMEOUT; break; }
		pause = (ULONG)(GU_GFW_TIMEOUT_US - elapsed);
		if (pause > 1000u) pause = 1000u;
		/* Autonomous GFW only; never release start to wait for NVIDIA. */
		if (!GuMseLive(o)) { s->EntryAssessment = GU_MS_ENTRY_CANCELLED; break; }
		GuOsDelayUs(pause);
	}
	now = GuOsClockUs(); elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
	GuMseTime(elapsed, &o->trace.WaitElapsedLo, &o->trace.WaitElapsedHi);
	if (!(s->Valid & GU_MS_GFW_READY)) return;
	s->EntryAssessment = GU_MS_ENTRY_CANCELLED;
	if (!GuMseReg(o, GU_FEAT_PLM_OFFSET, &s->FeaturePlm) ||
	    !GuMseReg(o, GU_FEAT_SS0_OFFSET, &s->Ss0) ||
	    !GuMseReg(o, GU_FEAT_SS1_OFFSET, &s->Ss1) ||
	    !GuMseReg(o, 0x001fa828u, &s->Wpr2Hi)) return;
	s->Valid |= GU_MS_FEATURE_SAMPLED;
	s->EntryAssessment = GU_MS_INACCESSIBLE;
	/* An all-ones feature PLM can mean already open, as the engine records;
	 * do not call that a passing cold entry or infer the whole BAR is dead. */
	if ((s->FeaturePlm & 0xffff0000u) == 0xbadf0000u || GuMseInaccessible(s->Ss0) ||
	    GuMseInaccessible(s->Ss1) || GuMseInaccessible(s->Wpr2Hi)) return;
	s->Valid |= GU_MS_FEATURE_READABLE;
	if (s->FeaturePlm == ~0u) s->Valid |= GU_MS_PLM_OPEN;
	if (!(s->Wpr2Hi >> 4)) s->Valid |= GU_MS_WPR2_DOWN;
	if (s->Ss0 == 0x88888888u && s->Ss1 == 8) s->Valid |= GU_MS_SELECTORS_UNLOCKED;
	if (s->FeaturePlm == ~0u || (s->Valid & GU_MS_SELECTORS_UNLOCKED)) s->EntryAssessment = GU_MS_ALREADY_UNLOCKED;
	else if (s->Wpr2Hi >> 4) s->EntryAssessment = GU_MS_WPR2_UP;
	else if (!(s->Valid & GU_MS_VALID_PCIE) || !(s->PcieDeviceCaps & (1u << 28))) s->EntryAssessment = GU_MS_FLR_UNCONFIRMED;
	else s->EntryAssessment = GU_MS_CANDIDATE;
}
static void GuMseRestore(GU_MSE *o, const struct gu_mse_sample *before)
{
	struct gu_mse_sample s;
	ULONG requested = ~0u;
	BOOLEAN attempted = FALSE, exact = TRUE;
	GuMseSnapshot(o, &s, GU_MS_AFTER_RESTORE, 0, TRUE);
	if (!(o->trace.Flags & GU_MS_ENABLE_ATTEMPTED)) {
		/* The probe does not own an MSE bit that was already set on entry. */
		o->trace.RestoreStatus = (ULONG)STATUS_SUCCESS;
		GuMsePersist(o, &s); return;
	}
	o->trace.RestoreStatus = (ULONG)STATUS_DEVICE_NOT_READY;
	if (GuMseGate(o, &s, FALSE) || !GuMseSameBars(before, &s)) goto done;
	o->trace.RestoreBeforeCommand = s.Command;
	if ((s.Command & ~GU_PCI_COMMAND_MEMORY) != (o->trace.OriginalCommand & ~GU_PCI_COMMAND_MEMORY))
		o->trace.Flags |= GU_MS_COMMAND_CHANGED;
	requested = (s.Command & ~GU_PCI_COMMAND_MEMORY) | (o->trace.OriginalCommand & GU_PCI_COMMAND_MEMORY);
	o->trace.RestoreRequestedCommand = requested;
	if (requested != s.Command) {
		o->trace.RestoreStatus = (ULONG)GuMseWriteCommand(o, (u16)requested, &o->trace.RestoreBytes, &attempted);
		if (attempted) o->trace.Flags |= GU_MS_RESTORE_ATTEMPTED;
		exact = attempted && o->trace.RestoreBytes == sizeof(u16);
	} else o->trace.RestoreStatus = (ULONG)STATUS_SUCCESS;
	/* Read back even a reported short write; it may have changed MSE. */
	GuMseConfig(o, &s);
	if (!GuMseGate(o, &s, FALSE) && GuMseSameBars(before, &s)) {
		o->trace.RestoreCommand = s.Command;
		if (exact && s.Command == requested) o->trace.Flags |= GU_MS_RESTORE_VERIFIED;
		else o->trace.RestoreStatus = (ULONG)STATUS_DATA_ERROR;
	}
done:
	if (!(o->trace.Flags & GU_MS_RESTORE_VERIFIED)) o->trace.Outcome = GU_MS_RESTORE_UNVERIFIED;
	else if (o->trace.Flags & GU_MS_COMMAND_CHANGED) o->trace.Outcome = GU_MS_STATE_CHANGED;
	GuMsePersist(o, &s);
}
static void GuMseRun(GU_MSE *o)
{
	struct gu_mse_sample before, enabled, entry;
	BOOLEAN attempted = FALSE;
	ULONG gate;
	GuMseSnapshot(o, &before, GU_MS_FILL_BEFORE, 0, TRUE);
	gate = GuMseGate(o, &before, FALSE);
	if (o->cycle != 1) gate = GU_MS_NOT_FIRST_PREPARE;
	before.BarSkip = o->trace.Gate = gate;
	o->trace.Flags |= GU_MS_RUN_STARTED;
	o->trace.Outcome = GU_MS_SKIPPED;
	/* Best-effort journal before any PCI mutation. One value per event. */
	GuMsePersist(o, &before);
	if (gate) goto finish;
	if (!NT_SUCCESS(o->write_status)) { o->trace.Gate = GU_MS_JOURNAL_FAILED; goto finish; }
	o->trace.Flags |= GU_MS_ORIGINAL_VALID;
	o->trace.Outcome = GU_MS_PENDING;
	o->trace.OriginalCommand = before.Command;
	o->trace.RequestedCommand = before.Command | GU_PCI_COMMAND_MEMORY;
	if (!(before.Command & GU_PCI_COMMAND_MEMORY)) {
		o->trace.EnableStatus = (ULONG)GuMseWriteCommand(o, (u16)o->trace.RequestedCommand,
			&o->trace.EnableBytes, &attempted);
		if (attempted) o->trace.Flags |= GU_MS_ENABLE_ATTEMPTED;
		if (attempted && o->trace.EnableBytes == sizeof(u16)) o->trace.Flags |= GU_MS_ENABLE_EXACT;
	} else o->trace.EnableStatus = (ULONG)STATUS_SUCCESS;
	GuMseSnapshot(o, &enabled, GU_MS_AFTER_ENABLE, 0, TRUE);
	gate = GuMseGate(o, &enabled, TRUE);
	if (!gate && !GuMseSameBars(&before, &enabled)) gate = GU_MS_BAR_CHANGED;
	if (enabled.Valid & GU_MS_VALID_COMMAND) {
		o->trace.EnabledCommand = enabled.Command;
		if ((enabled.Command & ~GU_PCI_COMMAND_MEMORY) != (before.Command & ~GU_PCI_COMMAND_MEMORY))
			o->trace.Flags |= GU_MS_COMMAND_CHANGED;
	}
	if (!gate && enabled.Command != o->trace.RequestedCommand) gate = GU_MS_CONFIG_INVALID;
	o->trace.Gate = enabled.BarSkip = gate;
	if (!gate && o->trace.EnableStatus == (ULONG)STATUS_SUCCESS) o->trace.Flags |= GU_MS_ENABLE_VERIFIED;
	GuMsePersist(o, &enabled);
	o->trace.Outcome = GU_MS_ENABLE_FAILED;
	if (o->trace.Flags & GU_MS_ENABLE_VERIFIED) {
		GuMseSnapshot(o, &entry, GU_MS_ENTRY, 0, TRUE);
		gate = GuMseGate(o, &entry, TRUE);
		if (!gate && !GuMseSameBars(&before, &entry)) gate = GU_MS_BAR_CHANGED;
		entry.BarSkip = o->trace.Gate = gate;
		if (!gate) GuMseEntry(o, &entry, &before);
		else entry.EntryAssessment = o->cancelled || o->removed ? GU_MS_ENTRY_CANCELLED : GU_MS_CONFIG_CHANGED;
		o->trace.Outcome = entry.EntryAssessment == GU_MS_CANDIDATE ? GU_MS_ENTRY_CANDIDATE : GU_MS_ENTRY_BLOCKED;
		if (o->cancelled || o->removed) {
			o->trace.Outcome = GU_MS_RUN_CANCELLED;
			entry.BarSkip = o->trace.Gate = o->removed ? GU_MS_REMOVED : GU_MS_CANCELLED;
		}
		GuMsePersist(o, &entry);
	}
	GuMseRestore(o, &before);
finish:
	o->trace.Flags |= GU_MS_RUN_FINISHED;
	GuMseCapture(o, GU_MS_FINISH, 0, FALSE);
}
NTSTATUS GuMsePrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	GU_MSE *o = GuGetMse(Device);
	WDF_DMA_ENABLER_CONFIG c;
	WDF_OBJECT_ATTRIBUTES a;
	WdfWaitLockAcquire(o->lock, NULL);
	/* ReleaseHardware normally deleted the previous adapter. This fallback
	 * also prevents leaks on a repeated prepare in the offline fault model. */
	if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
	GuMseDropResources(o);
	o->cycle++;
	if (!o->removed) (void)InterlockedExchange(&o->cancelled, 0);
	o->bus_status = o->map_status = o->adapter_status = STATUS_DEVICE_NOT_READY;
	if (!o->removed) {
		o->bus_status = GuOsBusAcquire(Device, &o->bus);
		if (NT_SUCCESS(o->bus_status) && GuMseConfigAllowed(o) &&
		    GuOsConfigRead(o->bus, 0x10, &o->mapped_bar, sizeof(o->mapped_bar)) == sizeof(o->mapped_bar))
			o->map_status = GuOsBar0Map(Device, Raw, Translated, o->mapped_bar, &o->mapping, &o->bar0, &o->bar0_bytes);
		o->prepared = TRUE;
	}
	GuMseCapture(o, GU_MS_PRE_ADAPTER, 0, TRUE);
	if (!o->removed && !o->cancelled) {
		WdfDeviceSetAlignmentRequirement(Device, PAGE_SIZE - 1);
		WDF_DMA_ENABLER_CONFIG_INIT(&c, WdfDmaProfilePacket, 16u * 1024u * 1024u);
		c.AddressWidthOverride = 32; c.WdmDmaVersionOverride = 3;
		c.EvtDmaEnablerFill = GuMseFill; c.EvtDmaEnablerFlush = GuMseFlush;
		WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_MSE_LINK);
		o->adapter_status = WdfDmaEnablerCreate(Device, &c, &a, &o->adapter);
		if (NT_SUCCESS(o->adapter_status)) GuMseLink(o->adapter)->device = Device;
	}
	GuMseCapture(o, GU_MS_POST_ADAPTER, 0, TRUE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuMseFill(WDFDMAENABLER Adapter)
{
	GU_MSE *o = GuGetMse(GuMseLink(Adapter)->device);
	WdfWaitLockAcquire(o->lock, NULL);
	if (!o->fill_seen) {
		o->fill_seen = TRUE;
		GuMseRun(o);
	} else GuMseCapture(o, GU_MS_FILL_LATER, 0, TRUE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuMseEvent(WDFDEVICE Device, ULONG event, ULONG state)
{
	GU_MSE *o = GuGetMse(Device);
	if (event == GU_MS_D0_EXIT || event == GU_MS_FLUSH || event == GU_MS_RELEASE ||
	    event == GU_MS_SURPRISE || event == GU_MS_QUERY_STOP || event == GU_MS_QUERY_REMOVE)
		GuMseCancel(Device, event == GU_MS_SURPRISE);
	WdfWaitLockAcquire(o->lock, NULL);
	if (event == GU_MS_D0_ENTRY && !o->removed) {
		o->powered = TRUE; o->epoch++;
		(void)InterlockedExchange(&o->cancelled, 0);
	}
	if (event == GU_MS_D0_EXIT || event == GU_MS_SURPRISE || event == GU_MS_FLUSH) o->powered = FALSE;
	if (event == GU_MS_RELEASE) {
		if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
		GuMseDropResources(o);
	}
	GuMseCapture(o, event, state, event == GU_MS_D0_ENTRY);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuMseFlush(WDFDMAENABLER Adapter)
{ return GuMseEvent(GuMseLink(Adapter)->device, GU_MS_FLUSH, 0); }
NTSTATUS GuMseD0Entry(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuMseEvent(d, GU_MS_D0_ENTRY, (ULONG)s); }
NTSTATUS GuMseD0Exit(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuMseEvent(d, GU_MS_D0_EXIT, (ULONG)s); }
NTSTATUS GuMseRelease(WDFDEVICE d, WDFCMRESLIST translated)
{ UNREFERENCED_PARAMETER(translated); return GuMseEvent(d, GU_MS_RELEASE, 0); }
void GuMseSurprise(WDFDEVICE d)
{ (void)GuMseEvent(d, GU_MS_SURPRISE, 0); }
NTSTATUS GuMseQueryStop(WDFDEVICE d)
{ return GuMseEvent(d, GU_MS_QUERY_STOP, 0); }
NTSTATUS GuMseQueryRemove(WDFDEVICE d)
{ return GuMseEvent(d, GU_MS_QUERY_REMOVE, 0); }
