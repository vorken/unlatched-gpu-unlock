/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Driver-side leaves of pnp_os.h. Everything with a decision in it lives in
 * pnp_os_common.c, which the host tests run unchanged. This file only maps
 * what the kernel offers onto those calls: config reads over the standard bus
 * interface, BAR0 through MmMapIoSpaceEx, register accessors, the performance
 * counter, nonpaged pool, five firmware files, the token's marker file and
 * formatted debug output. There is no configuration-space write in this file:
 * the only one of this driver is the cold span's temporary decode, in
 * pnp_cold.c, which returns the original word.
 */
/* ZwFlushBuffersFile is declared in ntifs.h, which has to come before the
 * headers that pnp_os.h pulls in: included after them, it redefines what
 * wdm.h already defined. */
#include <ntifs.h>
#include "pnp_os.h"
#include <ntstrsafe.h>

#define GU_OS_POOL_TAG 'oGuP'

struct gu_os_bar0 { PVOID virtual; SIZE_T length; };

/* Where the operator places the five files of the pinned 610.43.03 package.
 * Read once at PrepareHardware, never in the start or power path. */
static const WCHAR *const GuOsAssetPaths[GU_OS_ASSET_COUNT] = {
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\610.43.03\\gsp_ga10x.bin",
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\610.43.03\\booter_load_ga102.bin",
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\610.43.03\\v67-ga102-610.43.03.bin",
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\610.43.03\\gsp_boot_ga102.bin",
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\610.43.03\\gsp_boot_desc_ga102.bin",
};

u32 GuOsLeafConfigRead(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length)
{
	/* GetBusData only. This file has no configuration write: the one of this
	 * driver is the cold span's decode toggle in pnp_cold.c. */
	return (u32)Bus->interface.GetBusData(Bus->interface.Context, PCI_WHICHSPACE_CONFIG,
					     Buffer, Offset, Length);
}

/* Arm creates and flushes the fixed-size prepared slot while Windows is up.
 * Boot may only overwrite that existing slot; it never creates/truncates it. */
static const WCHAR *const GuOsMarkerPath =
	L"\\SystemRoot\\System32\\drivers\\gpuunlock\\UnlockAttempt.consumed";

NTSTATUS GuOsLeafMarkerWrite(const char *Text)
{
	UNICODE_STRING full;
	OBJECT_ATTRIBUTES attributes;
	IO_STATUS_BLOCK block;
	FILE_STANDARD_INFORMATION information;
	char prepared[GU_MARKER_BYTES], current[GU_MARKER_BYTES];
	LARGE_INTEGER offset;
	HANDLE handle = NULL;
	NTSTATUS status;
	RtlInitUnicodeString(&full, GuOsMarkerPath);
	InitializeObjectAttributes(&attributes, &full, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	/* FILE_WRITE_THROUGH, NtCreateFile: "drivers that write data to the file
	 * must actually transfer the data to the file before any requested write
	 * operation is considered complete". */
	status = ZwCreateFile(&handle, FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, &attributes, &block, NULL,
			      0, 0, FILE_OPEN,
			      FILE_WRITE_THROUGH | FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
	if (!NT_SUCCESS(status))
		return status;
	status = ZwQueryInformationFile(handle, &block, &information, sizeof(information), FileStandardInformation);
	if (NT_SUCCESS(status) && information.EndOfFile.QuadPart != GU_MARKER_BYTES)
		status = STATUS_DATA_ERROR;
	offset.QuadPart = 0;
	if (NT_SUCCESS(status)) {
		status = ZwReadFile(handle, NULL, NULL, NULL, &block, current, GU_MARKER_BYTES, &offset, NULL);
		if (NT_SUCCESS(status) && block.Information != GU_MARKER_BYTES) status = STATUS_DATA_ERROR;
	}
	/* Only the prepared slot for this exact identity/time may be consumed. */
	RtlCopyMemory(prepared, Text, GU_MARKER_BYTES);
	RtlCopyMemory(prepared + 10, "prepared", 8);
	if (NT_SUCCESS(status) && memcmp(current, prepared, GU_MARKER_BYTES)) status = STATUS_DATA_ERROR;
	if (NT_SUCCESS(status)) {
		status = ZwWriteFile(handle, NULL, NULL, NULL, &block, (PVOID)Text, GU_MARKER_BYTES, &offset, NULL);
		if (NT_SUCCESS(status) && block.Information != GU_MARKER_BYTES) status = STATUS_DATA_ERROR;
	}
	/* ZwFlushBuffersFile, NTSTATUS page: "The flush operation is synchronous." */
	if (NT_SUCCESS(status))
		status = ZwFlushBuffersFile(handle, &block);
	ZwClose(handle);
	return status;
}

NTSTATUS GuOsLeafMarkerRead(char *Text)
{
	UNICODE_STRING full;
	OBJECT_ATTRIBUTES attributes;
	IO_STATUS_BLOCK block;
	FILE_STANDARD_INFORMATION information;
	LARGE_INTEGER offset;
	HANDLE handle = NULL;
	NTSTATUS status;
	RtlInitUnicodeString(&full, GuOsMarkerPath);
	InitializeObjectAttributes(&attributes, &full, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	status = ZwCreateFile(&handle, FILE_READ_DATA | SYNCHRONIZE, &attributes, &block, NULL, 0, 0, FILE_OPEN,
			      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
	if (!NT_SUCCESS(status))
		return status;		/* STATUS_OBJECT_NAME_NOT_FOUND when there is none */
	status = ZwQueryInformationFile(handle, &block, &information, sizeof(information), FileStandardInformation);
	if (NT_SUCCESS(status) && information.EndOfFile.QuadPart != GU_MARKER_BYTES) status = STATUS_DATA_ERROR;
	offset.QuadPart = 0;
	if (NT_SUCCESS(status))
		status = ZwReadFile(handle, NULL, NULL, NULL, &block, Text, GU_MARKER_BYTES, &offset, NULL);
	ZwClose(handle);
	/* A marker is all GU_MARKER_BYTES or it is not one that was verified. */
	if (NT_SUCCESS(status) && block.Information != GU_MARKER_BYTES)
		return STATUS_DATA_ERROR;
	return status;
}
NTSTATUS GuOsLeafBar0Map(PHYSICAL_ADDRESS Physical, size_t Length,
			 struct gu_os_bar0 **Bar0, void **Virtual)
{
	struct gu_os_bar0 *bar0;
	PVOID base;
	*Bar0 = NULL;
	*Virtual = NULL;
	bar0 = (struct gu_os_bar0 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*bar0), GU_OS_POOL_TAG);
	if (!bar0)
		return STATUS_INSUFFICIENT_RESOURCES;
	base = MmMapIoSpaceEx(Physical, (SIZE_T)Length, PAGE_READWRITE | PAGE_NOCACHE);
	if (!base) {
		ExFreePoolWithTag(bar0, GU_OS_POOL_TAG);
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	bar0->virtual = base;
	bar0->length = (SIZE_T)Length;
	*Bar0 = bar0;
	*Virtual = base;
	return STATUS_SUCCESS;
}
void GuOsLeafBar0Unmap(struct gu_os_bar0 *Bar0)
{
	if (!Bar0)
		return;
	MmUnmapIoSpace(Bar0->virtual, Bar0->length);
	ExFreePoolWithTag(Bar0, GU_OS_POOL_TAG);
}
u32 GuOsRegRead(const volatile void *Virtual)
{
	return (u32)READ_REGISTER_ULONG((volatile ULONG *)(uintptr_t)Virtual);
}
void GuOsRegWrite(u32 Value, volatile void *Virtual)
{
	WRITE_REGISTER_ULONG((volatile ULONG *)(uintptr_t)Virtual, Value);
}

u64 GuOsClockUs(void)
{
	LARGE_INTEGER frequency, counter;
	counter = KeQueryPerformanceCounter(&frequency);
	if (!frequency.QuadPart)
		return 0;
	/* Split so neither product can overflow. */
	return (u64)(counter.QuadPart / frequency.QuadPart) * 1000000ull +
	       (u64)(counter.QuadPart % frequency.QuadPart) * 1000000ull / (u64)frequency.QuadPart;
}
/* A conservative local admission signal, not a request to change power state.
 * ShutdownTime is a Windows-maintained FILETIME; uncertain data fails closed.
 * Its relationship to completed shutdown still requires hardware validation. */
NTSTATUS GuOsLastShutdown(u64 *Time)
{
    DECLARE_CONST_UNICODE_STRING(path,L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Windows");
    DECLARE_CONST_UNICODE_STRING(name,L"ShutdownTime");
    OBJECT_ATTRIBUTES attributes;
    HANDLE key=NULL;
    union { ULONGLONG alignment; UCHAR bytes[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION,Data)+sizeof(u64)]; } buffer;
    PKEY_VALUE_PARTIAL_INFORMATION value=(PKEY_VALUE_PARTIAL_INFORMATION)buffer.bytes;
    ULONG returned=0;
    NTSTATUS status;
    *Time=0;
    RtlZeroMemory(&buffer,sizeof(buffer));
    InitializeObjectAttributes(&attributes,(PUNICODE_STRING)&path,OBJ_CASE_INSENSITIVE|OBJ_KERNEL_HANDLE,NULL,NULL);
    status=ZwOpenKey(&key,KEY_QUERY_VALUE,&attributes);
    if (status!=STATUS_SUCCESS) return status;
    status=ZwQueryValueKey(key,(PUNICODE_STRING)&name,KeyValuePartialInformation,
        &buffer,sizeof(buffer.bytes),&returned);
    ZwClose(key);
    if (status!=STATUS_SUCCESS) return status;
    if (returned!=sizeof(buffer.bytes) || value->Type!=REG_BINARY || value->DataLength!=sizeof(u64))
        return STATUS_DATA_ERROR;
    RtlCopyMemory(Time,value->Data,sizeof(*Time));
    return *Time ? STATUS_SUCCESS : STATUS_DATA_ERROR;
}
void GuOsTimeIdentity(u64 *SystemTime, u64 *BootTime)
{
	LARGE_INTEGER now;
	u64 uptime = KeQueryInterruptTime();
	KeQuerySystemTimePrecise(&now);
	*SystemTime = (u64)now.QuadPart;
	*BootTime = *SystemTime >= uptime ? *SystemTime - uptime : 0;
}
void GuOsDelayUs(u32 Microseconds)
{
	LARGE_INTEGER interval;
	if (!Microseconds)
		return;
	/* Never busy-wait in the start path: the engine tests its condition
	 * before its deadline, so a longer sleep costs time, not correctness. */
	interval.QuadPart = -(LONGLONG)(Microseconds < 50 ? 50 : Microseconds) * 10;
	(void)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

void *GuOsAlloc(size_t Bytes)
{
	return Bytes ? ExAllocatePool2(POOL_FLAG_NON_PAGED, Bytes, GU_OS_POOL_TAG) : NULL;
}
void GuOsFree(void *Memory)
{
	if (Memory)
		ExFreePoolWithTag(Memory, GU_OS_POOL_TAG);
}

static NTSTATUS GuOsReadAsset(const WCHAR *Path, u8 **Data, size_t *Size)
{
	UNICODE_STRING full;
	OBJECT_ATTRIBUTES attributes;
	IO_STATUS_BLOCK block;
	FILE_STANDARD_INFORMATION information;
	LARGE_INTEGER offset;
	HANDLE handle = NULL;
	ULONGLONG bytes;
	PVOID buffer = NULL;
	NTSTATUS status;
	*Data = NULL;
	*Size = 0;
	RtlInitUnicodeString(&full, Path);
	InitializeObjectAttributes(&attributes, &full, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
	status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &attributes, &block, NULL,
			      FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
			      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
	if (!NT_SUCCESS(status))
		return status;
	status = ZwQueryInformationFile(handle, &block, &information, sizeof(information),
					FileStandardInformation);
	bytes = NT_SUCCESS(status) ? (ULONGLONG)information.EndOfFile.QuadPart : 0;
	if (NT_SUCCESS(status) && (!bytes || bytes > GU_OS_ASSET_MAX))
		status = STATUS_FILE_TOO_LARGE;
	if (NT_SUCCESS(status)) {
		buffer = ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)bytes, GU_OS_POOL_TAG);
		if (!buffer)
			status = STATUS_INSUFFICIENT_RESOURCES;
	}
	if (NT_SUCCESS(status)) {
		offset.QuadPart = 0;
		status = ZwReadFile(handle, NULL, NULL, NULL, &block, buffer, (ULONG)bytes, &offset, NULL);
		if (NT_SUCCESS(status) && block.Information != bytes)
			status = STATUS_FILE_CORRUPT_ERROR;
	}
	if (!NT_SUCCESS(status) && buffer)
		ExFreePoolWithTag(buffer, GU_OS_POOL_TAG);
	ZwClose(handle);
	if (NT_SUCCESS(status)) {
		*Data = (u8 *)buffer;
		*Size = (size_t)bytes;
	}
	return status;
}
NTSTATUS GuOsLeafAssetLoad(ULONG Index, u8 **Data, size_t *Size)
{
	if (Index >= GU_OS_ASSET_COUNT)
		return STATUS_INVALID_PARAMETER;
	return GuOsReadAsset(GuOsAssetPaths[Index], Data, Size);
}

void GuOsLeafFormat(char *Buffer, size_t Bytes, const char *Normalized, va_list Args)
{
	/* Either result leaves a NUL-terminated string in Buffer. */
	(void)RtlStringCbVPrintfA(Buffer, Bytes, Normalized, Args);
}
size_t GuOsTextLength(const char *Text, size_t Limit)
{
	size_t length = 0;
	if (!Text)
		return 0;
	(void)RtlStringCbLengthA(Text, Limit, &length);
	return length;
}
void GuOsDbgPrint(int Error, const char *Text)
{
	DbgPrintEx(DPFLTR_IHVDRIVER_ID, Error ? DPFLTR_ERROR_LEVEL : DPFLTR_TRACE_LEVEL,
		   "%s", Text);
}
