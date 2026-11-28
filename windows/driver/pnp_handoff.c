/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Experimental, narrowly scoped MSI handoff repair. This deliberately departs
 * from Microsoft's PCI capability ownership guidance. It is confined to mode
 * 4's unlock image, after the owner's completed reset/quiescence, and replays
 * only this attempt's validated MSI programming. No PCIe controls, BARs,
 * status/RW1C registers, MSI pending bits or MSI-X table are written. */
#include "pnp_pci_state.h"

#ifdef GU_UNLOCK_BUILD
#define GU_MSI_ENABLE 0x0001u
#define GU_MSI_WRITABLE 0x0071u /* Enable and Multiple Message Enable */
#define GU_MSI_64 0x0080u
#define GU_MSI_MASK 0x0100u

static u16 GuImage16(const u32 *image, ULONG at)
{ return (u16)(image[at / 4] >> ((at & 2u) * 8u)); }
static u32 GuImage32(const u32 *image, ULONG at) { return image[at / 4]; }

/* Validate the entire conventional chain before choosing an enabled MSI.
 * Unknown conventional layouts cannot establish non-overlap with that MSI.
 * Unknown extended capabilities are irrelevant to these conventional writes. */
static NTSTATUS GuMsiLayout(const u32 *image, ULONG *msi, ULONG *length, ULONG *pm)
{
	u64 seen = 0, occupied = 0;
	ULONG at, bytes, i, count = 0, unknown = 0;
	*msi = *length = *pm = 0;
	if (!(GuImage16(image, 6) & 0x10u)) return STATUS_SUCCESS;
	for (at = image[0x34 / 4] & 0xffu; at; at = (image[at / 4] >> 8) & 0xffu) {
		u16 control;
		u32 id;
		if (at < 0x40 || at > 0xfc || (at & 3u) || (seen & (1ull << (at / 4))))
			return STATUS_DEVICE_CONFIGURATION_ERROR;
		seen |= 1ull << (at / 4);
		id = image[at / 4] & 0xffu; control = GuImage16(image, at + 2);
		bytes = 4;
		switch (id) {
		case 1: bytes = 8; if (*pm) return STATUS_DEVICE_CONFIGURATION_ERROR; *pm = at; break;
		case 5:
			if (++count != 1) return STATUS_DEVICE_CONFIGURATION_ERROR;
			bytes = (control & GU_MSI_64) ? ((control & GU_MSI_MASK) ? 24u : 16u) :
				((control & GU_MSI_MASK) ? 20u : 12u);
			*msi = at; *length = bytes;
			break;
		case 0x11: bytes = 12; break;
		case 9:
			if ((control & 0xffu) < 3u) return STATUS_DEVICE_CONFIGURATION_ERROR;
			bytes = ((control & 0xffu) + 3u) & ~3u;
			break;
		case 0x10:
			if (!(control & 0xfu)) return STATUS_DEVICE_CONFIGURATION_ERROR;
			if ((control & 0xfu) > 2u) { unknown = 1; break; }
			if (((control >> 4) & 0xfu) <= 1u) bytes = (control & 0xfu) >= 2 ? 0x34u : 0x14u;
			else unknown = 1;
			break;
		default: if (!id || id == 0xffu) return STATUS_DEVICE_CONFIGURATION_ERROR; unknown = 1; break;
		}
		if (bytes > 0x100u - at) return STATUS_DEVICE_CONFIGURATION_ERROR;
		for (i = at; i < at + bytes; i += 4) {
			if (occupied & (1ull << (i / 4))) return STATUS_DEVICE_CONFIGURATION_ERROR;
			occupied |= 1ull << (i / 4);
		}
	}
	if (!*msi || !(GuImage16(image, *msi + 2) & GU_MSI_ENABLE)) {
		*msi = *length = 0; return STATUS_SUCCESS;
	}
	if (unknown) return STATUS_NOT_SUPPORTED;
	if (GuImage16(image, *msi + 2) & ~0x01ffu) return STATUS_NOT_SUPPORTED;
	if (((GuImage16(image, *msi + 2) >> 1) & 7u) > 5u) return STATUS_NOT_SUPPORTED;
	if (((GuImage16(image, *msi + 2) >> 4) & 7u) > ((GuImage16(image, *msi + 2) >> 1) & 7u) ||
	    !GuImage32(image, *msi + 4)) return STATUS_DEVICE_CONFIGURATION_ERROR;
	/* Simultaneously active MSI and MSI-X is not a supported input. */
	for (at = image[0x34 / 4] & 0xffu; at; at = (image[at / 4] >> 8) & 0xffu)
		if ((image[at / 4] & 0xffu) == 0x11u && (GuImage16(image, at + 2) & 0x8000u))
			return STATUS_NOT_SUPPORTED;
	return STATUS_SUCCESS;
}

NTSTATUS GuPciHandoffPrepare(struct gu_pci_state *s)
{
	const struct gu_attempt *attempt = GuOsAttempt();
	struct gu_handoff_record *r;
	ULONG pm = 0;
	NTSTATUS status;
	r = (struct gu_handoff_record *)GuOsAlloc(sizeof(*r));
	if (!r) return STATUS_INSUFFICIENT_RESOURCES;
	RtlZeroMemory(r, sizeof(*r)); s->handoff = r;
	r->Magic = GU_HANDOFF_MAGIC; r->Version = GU_HANDOFF_VERSION; r->Bytes = sizeof(*r);
	r->AttemptLo = attempt->IdLo; r->AttemptHi = attempt->IdHi;
	r->SnapshotBytes = s->bytes; r->ImageValid = GU_HANDOFF_BEFORE;
	r->ResetReadStatus = r->FinalReadStatus = (ULONG)STATUS_NOT_SUPPORTED;
	RtlCopyMemory(r->Before, s->before, GU_PCI_BYTES);
	status = GuMsiLayout(s->before, &r->Offset, &r->Length, &pm);
	r->AdmissionStatus = (ULONG)status;
	r->Outcome = status != STATUS_SUCCESS ? GU_MSI_FAILED : r->Offset ? GU_MSI_PENDING : GU_MSI_NOT_APPLICABLE;
	r->RestoreStatus = (ULONG)(status != STATUS_SUCCESS ? status : r->Offset ? STATUS_PENDING : STATUS_SUCCESS);
	if (r->Offset) r->ControlBefore = GuImage16(s->before, r->Offset + 2);
	return status;
}

void GuPciHandoffResetImage(struct gu_pci_state *s)
{
	struct gu_handoff_record *r = s->handoff;
	if (!r || (r->ImageValid & GU_HANDOFF_RESET)) return;
	r->ResetReadStatus = (ULONG)(s->final_differences == ~0u ? STATUS_DEVICE_CONFIGURATION_ERROR : STATUS_SUCCESS);
	if (r->ResetReadStatus != (ULONG)STATUS_SUCCESS) return;
	RtlCopyMemory(r->Reset, s->after, GU_PCI_BYTES);
	r->ImageValid |= GU_HANDOFF_RESET;
	if (r->Offset) r->ControlReset = GuImage16(s->after, r->Offset + 2);
}

/* Each write is exact-width and read back. A short write or unreadable/mismatched
 * readback stops the sequence; Enable is never restored after a payload error. */
static NTSTATUS GuMsiWrite(struct gu_pci_state *s, ULONG at, ULONG length, u32 value)
{
	struct gu_handoff_record *r = s->handoff;
	u32 actual = 0;
	ULONG written;
	NTSTATUS status = STATUS_DEVICE_CONFIGURATION_ERROR;
	r->LastWriteOffset = at; r->LastWriteLength = length;
	r->LastWriteExpected = value; r->LastWriteActual = ~0u;
	r->Writes++;
	written = s->bus->interface.SetBusData(s->bus->interface.Context,
		PCI_WHICHSPACE_CONFIG, &value, at, length);
	if (written == length && GuOsConfigRead(s->bus, at, &actual, length) == length) {
		r->LastWriteActual = actual;
		if (actual == value) status = STATUS_SUCCESS;
	}
	r->LastWriteStatus = (ULONG)status;
	return status;
}

NTSTATUS GuPciMsiRestore(struct gu_pci_state *s)
{
	struct gu_handoff_record *r = s->handoff;
	ULONG at, bytes, pm, before_pm, before_at, before_bytes, i, data, mask;
	u16 control, saved;
	NTSTATUS status;
	if (!r) return STATUS_INVALID_DEVICE_STATE;
	if (!s->valid) return STATUS_DEVICE_NOT_READY;
	r->Calls++;
	if (r->AdmissionStatus != (ULONG)STATUS_SUCCESS) return (NTSTATUS)r->AdmissionStatus;
	if (!r->Offset) return STATUS_SUCCESS;
	if (!s->bus || !s->bus->interface.SetBusData) { status = STATUS_NOT_SUPPORTED; goto fail; }
	if (GuPciObserve(s) == ~0u) { status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail; }
	GuPciHandoffResetImage(s);
	r->BeforeRestoreDifferences = s->final_differences;
	status = GuMsiLayout(s->before, &before_at, &before_bytes, &before_pm);
	if (status != STATUS_SUCCESS || before_at != r->Offset || before_bytes != r->Length) {
		status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
	}
	/* The current MSI may be disabled by reset; locate it by the same chain
 * headers, rather than treating a disabled current capability as absent. */
	if (!(GuImage16(s->after, 6) & 0x10u)) { status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail; }
	if ((s->after[0x34 / 4] & 0xffu) != (s->before[0x34 / 4] & 0xffu)) {
		status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
	}
	for (at = s->before[0x34 / 4] & 0xffu; at; at = (s->before[at / 4] >> 8) & 0xffu) {
		if ((s->before[at / 4] & 0xffffu) != (s->after[at / 4] & 0xffffu)) {
			status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
		}
		if ((s->after[at / 4] & 0xffu) == 0x11u && (GuImage16(s->after, at + 2) & 0x8000u)) {
			status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
		}
	}
	at = r->Offset; bytes = r->Length; pm = before_pm;
	control = GuImage16(s->after, at + 2); saved = GuImage16(s->before, at + 2);
	if ((control ^ saved) & ~GU_MSI_WRITABLE) { status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail; }
	if (s->after[0x0c / 4] & 0x007f0000u) { status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail; }
	if ((GuImage16(s->before, 4) ^ GuImage16(s->after, 4)) & ~2u) {
		status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
	}
	if (pm && ((GuImage16(s->before, pm + 4) | GuImage16(s->after, pm + 4)) & 3u)) {
		status = STATUS_DEVICE_NOT_READY; goto fail;
	}
	for (i = 0x10; i < 0x28; i += 4)
		if (s->before[i / 4] != s->after[i / 4]) { status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail; }
	data = (saved & GU_MSI_64) ? 12u : 8u;
	mask = (saved & GU_MSI_64) ? 16u : 12u;
	if (control == saved && GuImage32(s->before, at + 4) == GuImage32(s->after, at + 4) &&
	    (!(saved & GU_MSI_64) || GuImage32(s->before, at + 8) == GuImage32(s->after, at + 8)) &&
	    GuImage16(s->before, at + data) == GuImage16(s->after, at + data) &&
	    (!(saved & GU_MSI_MASK) || GuImage32(s->before, at + mask) == GuImage32(s->after, at + mask))) {
		r->Outcome = r->Writes ? GU_MSI_RESTORED : GU_MSI_UNCHANGED;
		r->RestoreStatus = (ULONG)STATUS_SUCCESS; return STATUS_SUCCESS;
	}
	if (control & GU_MSI_ENABLE) {
		status = GuMsiWrite(s, at + 2, 2, control & ~GU_MSI_ENABLE);
		if (status != STATUS_SUCCESS) goto fail;
	}
	for (i = 4; i < ((saved & GU_MSI_64) ? 12u : 8u); i += 4) {
		if (GuImage32(s->before, at + i) == GuImage32(s->after, at + i)) continue;
		status = GuMsiWrite(s, at + i, 4, GuImage32(s->before, at + i));
		if (status != STATUS_SUCCESS) goto fail;
	}
	if (GuImage16(s->before, at + data) != GuImage16(s->after, at + data)) {
		status = GuMsiWrite(s, at + data, 2, GuImage16(s->before, at + data));
		if (status != STATUS_SUCCESS) goto fail;
	}
	if ((saved & GU_MSI_MASK) && GuImage32(s->before, at + mask) != GuImage32(s->after, at + mask)) {
		status = GuMsiWrite(s, at + mask, 4, GuImage32(s->before, at + mask));
		if (status != STATUS_SUCCESS) goto fail;
	}
	/* Enable last, after every changed address/data/mask field was verified. */
	status = GuMsiWrite(s, at + 2, 2, saved);
	if (status != STATUS_SUCCESS) goto fail;
	if (GuPciObserve(s) == ~0u || memcmp((u8 *)s->before + at, (u8 *)s->after + at, bytes - ((saved & GU_MSI_MASK) ? 4u : 0u))) {
		status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
	}
	r->Outcome = GU_MSI_RESTORED; r->RestoreStatus = (ULONG)STATUS_SUCCESS;
	return STATUS_SUCCESS;
fail:
	r->Outcome = GU_MSI_FAILED; r->RestoreStatus = (ULONG)status;
	return status;
}

NTSTATUS GuPciHandoffWrite(WDFDEVICE device, const struct gu_pci_state *s)
{
	DECLARE_CONST_UNICODE_STRING(name, L"PciHandoffRecord");
	WDFKEY key = NULL;
	NTSTATUS status;
	if (!s->handoff) return STATUS_NOT_SUPPORTED;
	status = GuOsDeviceSubkey(device, L"GpuUnlockStatus", &key);
	if (status != STATUS_SUCCESS) return status;
	status = WdfRegistryAssignValue(key, &name, REG_BINARY, sizeof(*s->handoff), s->handoff);
	WdfRegistryClose(key);
	return status;
}

/* EvtDeviceReleaseHardware may query PCI configuration through the existing
 * PDO even in the powered-off state (Microsoft's callback contract). This
 * never uses BAR/MMIO, requests power, resets, retries or writes hardware.
 * A physically absent/powered-down device may return nothing or a different
 * identity; that is unavailable evidence, not a captured hardware state. */
void GuPciTeardownCapture(struct gu_teardown_record *r, struct gu_os_bus *bus,
	ULONG bytes, ULONG msi, ULONG flags)
{
	const struct gu_attempt *attempt = GuOsAttempt();
	u64 now, boot, clock;
	ULONG got;
	RtlZeroMemory(r, sizeof(*r));
	r->Magic = GU_TEARDOWN_MAGIC; r->Version = GU_TEARDOWN_VERSION; r->Bytes = sizeof(*r);
	r->AttemptLo = attempt->IdLo; r->AttemptHi = attempt->IdHi; r->Reason = 1; /* release */
	r->ExpectedIdentity = 0x249c10deu; r->ObservedIdentity = ~0u;
	r->Command = r->MsiControl = ~0u; r->MsiOffset = msi; r->Flags = flags;
	r->RequestedBytes = bytes;
	memset(r->Image, 0xff, sizeof(r->Image));
	GuOsTimeIdentity(&now, &boot); clock = GuOsClockUs();
	r->TimeLo = (ULONG)now; r->TimeHi = (ULONG)(now >> 32);
	r->BootLo = (ULONG)boot; r->BootHi = (ULONG)(boot >> 32);
	r->ClockLo = (ULONG)clock; r->ClockHi = (ULONG)(clock >> 32);
	r->ReadStatus = (ULONG)STATUS_DEVICE_NOT_READY;
	if (!bus) { r->Unavailable = GU_TD_NO_BUS; return; }
	if (bytes != 0x100 && bytes != GU_PCI_BYTES) {
		r->ReadStatus = (ULONG)STATUS_INVALID_PARAMETER; r->Unavailable = GU_TD_BAD_SIZE; return;
	}
	got = GuOsConfigSpace(bus, 0, r->Image, bytes); r->ReadBytes = got;
	if (got >= 4) r->ObservedIdentity = r->Image[0];
	if (got != bytes) { r->Unavailable = GU_TD_SHORT_READ; return; }
	if (r->ObservedIdentity != r->ExpectedIdentity) {
		r->ReadStatus = (ULONG)STATUS_DEVICE_CONFIGURATION_ERROR; r->Unavailable = GU_TD_WRONG_IDENTITY; return;
	}
	if (r->Image[0x0c / 4] & 0x007f0000u) {
		r->ReadStatus = (ULONG)STATUS_DEVICE_CONFIGURATION_ERROR; r->Unavailable = GU_TD_WRONG_HEADER; return;
	}
	r->Command = GuImage16(r->Image, 4);
	if (msi >= 0x40 && msi <= 0xfc && !(msi & 3u) && (r->Image[msi / 4] & 0xffu) == 5u) {
		r->MsiControl = GuImage16(r->Image, msi + 2); r->Flags |= GU_TD_MSI_HEADER;
	}
	r->ImageValid = 1; r->ReadStatus = (ULONG)STATUS_SUCCESS;
}

NTSTATUS GuPciTeardownWrite(WDFDEVICE device, const struct gu_teardown_record *r)
{
	DECLARE_CONST_UNICODE_STRING(name, L"PciTeardownRecord");
	WDFKEY key = NULL;
	NTSTATUS status = GuOsDeviceSubkey(device, L"GpuUnlockStatus", &key);
	if (status != STATUS_SUCCESS) return status;
	status = WdfRegistryAssignValue(key, &name, REG_BINARY, sizeof(*r), (PVOID)r);
	WdfRegistryClose(key);
	return status;
}
#endif
