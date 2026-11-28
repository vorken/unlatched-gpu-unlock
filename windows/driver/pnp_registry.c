/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "pnp_os.h"

NTSTATUS GuOsDeviceSubkey(WDFDEVICE Device, PCWSTR Name, WDFKEY *Key)
{
	UNICODE_STRING name;
	WDFKEY scope = NULL;
	NTSTATUS status;
	*Key = NULL;
	/* The API returns the device's parameter scope. Treat it as opaque:
	 * appending another literal Device Parameters duplicated the path on
	 * the laptop. Only our own subkey belongs beneath the returned handle. */
	status = WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE,
		KEY_CREATE_SUB_KEY, WDF_NO_OBJECT_ATTRIBUTES, &scope);
	if (!NT_SUCCESS(status)) return status;
	RtlInitUnicodeString(&name, Name);
	/* Query access is also required when a caller durably flushes the key. */
	status = WdfRegistryCreateKey(scope, &name, KEY_QUERY_VALUE | KEY_SET_VALUE,
		REG_OPTION_NON_VOLATILE, NULL, WDF_NO_OBJECT_ATTRIBUTES, Key);
	WdfRegistryClose(scope);
	return status;
}
