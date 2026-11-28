/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "pnp_dma.h"

/* Property validation only; shared with the observer, with no DMA ownership
 * or reset dependency. Never opens another PDO or enumerates the PCI bus. */
NTSTATUS GuPnpDmaValidateTarget(WDFDEVICE Device)
{ return GuPnpDmaValidateTargetEx(Device, NULL); }
NTSTATUS GuPnpDmaValidateTargetEx(WDFDEVICE Device, struct gu_pnp_target_detail *Detail)
{
	WCHAR ids[256];
	UNICODE_STRING actual, expected;
	ULONG bytes = 0, bus = 0, address = 0;
	NTSTATUS status;
	if (Detail) {
		RtlZeroMemory(Detail, sizeof(*Detail));
		Detail->IdsStatus = Detail->BusStatus = Detail->AddressStatus = STATUS_DEVICE_NOT_READY;
	}
	RtlZeroMemory(ids, sizeof(ids));
	status = WdfDeviceQueryProperty(Device, DevicePropertyHardwareID, sizeof(ids), ids, &bytes);
	if (Detail) { Detail->IdsStatus = status; Detail->IdsBytes = bytes; }
	if (!NT_SUCCESS(status) || bytes < sizeof(WCHAR) * 2 || bytes > sizeof(ids))
		return STATUS_NOT_SUPPORTED;
	ids[RTL_NUMBER_OF(ids) - 1] = 0;
	RtlInitUnicodeString(&actual, ids);
	RtlInitUnicodeString(&expected, L"PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1");
	if (!RtlEqualUnicodeString(&actual, &expected, TRUE)) return STATUS_NOT_SUPPORTED;
	if (Detail) Detail->IdsMatch = 1;
	status = WdfDeviceQueryProperty(Device, DevicePropertyBusNumber, sizeof(bus), &bus, &bytes);
	if (Detail) { Detail->BusStatus = status; Detail->BusBytes = bytes; Detail->Bus = bus; }
	if (!NT_SUCCESS(status) || bytes != sizeof(bus) || bus != 1) return STATUS_NOT_SUPPORTED;
	status = WdfDeviceQueryProperty(Device, DevicePropertyAddress, sizeof(address), &address, &bytes);
	if (Detail) { Detail->AddressStatus = status; Detail->AddressBytes = bytes; Detail->Address = address; }
	if (!NT_SUCCESS(status) || bytes != sizeof(address) || address != 0) return STATUS_NOT_SUPPORTED;
	return STATUS_SUCCESS;
}
