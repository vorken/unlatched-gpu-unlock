/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only WDK substitute. Never linked into a driver. */
#ifndef GU_TEST_NTDDK_H
#define GU_TEST_NTDDK_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <wchar.h>
#include <assert.h>
typedef int32_t NTSTATUS;
typedef uint32_t ULONG;
typedef wchar_t WCHAR;
typedef void *PVOID;
typedef void VOID;
typedef int32_t LONG;
typedef char CHAR;
typedef uint16_t USHORT;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef uintptr_t ULONG_PTR;
typedef uint8_t BOOLEAN;
typedef void *PDRIVER_OBJECT;
typedef struct { int signaled; } KEVENT;
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
typedef struct { int64_t QuadPart; } PHYSICAL_ADDRESS;
typedef struct { uint32_t Data1; uint16_t Data2,Data3; uint8_t Data4[8]; } GUID;
typedef ULONG *PULONG;
typedef struct { const WCHAR *Buffer; } UNICODE_STRING;
typedef UNICODE_STRING *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
typedef const WCHAR *PCWSTR;
typedef ULONG ACCESS_MASK;
typedef enum { FunctionLevelDeviceReset, PlatformLevelDeviceReset } DEVICE_RESET_TYPE;
typedef void (*PINTERFACE_REFERENCE)(PVOID);
typedef void (*PINTERFACE_DEREFERENCE)(PVOID);
typedef struct {
	uint16_t Size,Version; PVOID Context;
	PINTERFACE_REFERENCE InterfaceReference; PINTERFACE_DEREFERENCE InterfaceDereference;
} INTERFACE,*PINTERFACE;
typedef struct {
	uint16_t Size,Version; PVOID Context;
	PINTERFACE_REFERENCE InterfaceReference; PINTERFACE_DEREFERENCE InterfaceDereference;
	NTSTATUS (*DeviceReset)(PVOID,DEVICE_RESET_TYPE,ULONG,PVOID);
	ULONG SupportedResetTypes; PVOID Reserved;
} DEVICE_RESET_INTERFACE_STANDARD;
typedef struct {
	ULONG Size;
	void (*DeviceResetCompletion)(NTSTATUS,PVOID);
	PVOID CompletionContext;
} FUNCTION_LEVEL_DEVICE_RESET_PARAMETERS;
/* wdm.h BUS_INTERFACE_STANDARD: only GetBusData is used by production code. */
typedef ULONG (*PGET_SET_DEVICE_DATA)(PVOID,ULONG,PVOID,ULONG,ULONG);
typedef PVOID (*PTRANSLATE_BUS_ADDRESS)(PVOID,PHYSICAL_ADDRESS,PULONG,PHYSICAL_ADDRESS);
typedef PVOID (*PGET_DMA_ADAPTER)(PVOID,void *,PULONG);
typedef struct {
	uint16_t Size,Version; PVOID Context;
	PINTERFACE_REFERENCE InterfaceReference; PINTERFACE_DEREFERENCE InterfaceDereference;
	PTRANSLATE_BUS_ADDRESS TranslateBusAddress;
	PGET_DMA_ADAPTER GetDmaAdapter;
	PGET_SET_DEVICE_DATA SetBusData;
	PGET_SET_DEVICE_DATA GetBusData;
} BUS_INTERFACE_STANDARD,*PBUS_INTERFACE_STANDARD;
#define PCI_WHICHSPACE_CONFIG 0
#define DEVICE_RESET_INTERFACE_VERSION_1 1
typedef enum { DevicePropertyHardwareID, DevicePropertyBusNumber, DevicePropertyAddress } DEVICE_REGISTRY_PROPERTY;
typedef enum { CmResourceTypePort = 1, CmResourceTypeInterrupt = 2, CmResourceTypeMemory = 3 } CM_RESOURCE_TYPE;
typedef struct _CM_PARTIAL_RESOURCE_DESCRIPTOR {
	uint8_t Type, ShareDisposition;
	uint16_t Flags;
	union {
		struct { PHYSICAL_ADDRESS Start; ULONGLONG Length; } Memory;
		struct { PHYSICAL_ADDRESS Start; ULONGLONG Length; } Port;
	} u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR,*PCM_PARTIAL_RESOURCE_DESCRIPTOR;
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)-1)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)-2)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)-3)
#define STATUS_OBJECT_NAME_EXISTS ((NTSTATUS)1)
#define STATUS_DEVICE_HUNG ((NTSTATUS)-4)
#define STATUS_DATA_ERROR ((NTSTATUS)-5)
#define STATUS_DEVICE_BUSY ((NTSTATUS)-6)
#define STATUS_PENDING ((NTSTATUS)0x103)
/* A wait timeout is nonnegative: callers must compare with STATUS_SUCCESS. */
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102u)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022u)
#define STATUS_REGISTRY_IO_FAILED ((NTSTATUS)0xC000014Du)
#define STATUS_NOT_READY ((NTSTATUS)0xC00000A3u)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3u)
#define STATUS_RETRY ((NTSTATUS)0xC000022Du)
#define STATUS_MEDIA_WRITE_PROTECTED ((NTSTATUS)0xC00000A2u)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000Du)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xC0000004u)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034u)
#define STATUS_DEVICE_CONFIGURATION_ERROR ((NTSTATUS)0xC0000182u)
#define STATUS_FILE_TOO_LARGE ((NTSTATUS)0xC0000904u)
#define STATUS_FILE_CORRUPT_ERROR ((NTSTATUS)0xC0000102u)
#define NT_SUCCESS(s) ((s) >= 0)
#define PAGE_SIZE 4096
#define TRUE 1
#define FALSE 0
#define Executive 0
#define KernelMode 0
#define NotificationEvent 0
#define IO_NO_INCREMENT 0
#define FIELD_OFFSET(t,f) offsetof(t,f)
#define DECLSPEC_NORETURN _Noreturn
#define NonPagedPoolNx 1
#define POOL_FLAG_NON_PAGED 0x40ull
#define UNREFERENCED_PARAMETER(p) ((void)(p))
#define RTL_NUMBER_OF(a) (sizeof(a) / sizeof((a)[0]))
#define RtlZeroMemory(p,n) memset(p,0,n)
#define RtlCopyMemory(d,s,n) memcpy((d),(s),(n))
#define RtlMoveMemory(d,s,n) memmove((d),(s),(n))
#define KeMemoryBarrier() ((void)0)
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define KEY_CREATE_SUB_KEY 0x0004
#define REG_BINARY 3ul
#define REG_DWORD 4ul
#define REG_OPTION_NON_VOLATILE 0ul
#define PLUGPLAY_REGKEY_DRIVER 2
#define PLUGPLAY_REGKEY_DEVICE 1
#define DECLARE_CONST_UNICODE_STRING(var,text) const UNICODE_STRING var = { text }
static inline void KeInitializeEvent(KEVENT *e,int type,int state) { (void)type; e->signaled=state; }
static inline void KeClearEvent(KEVENT *e) { e->signaled=0; }
static inline void KeSetEvent(KEVENT *e,int increment,int wait) { (void)increment;(void)wait; e->signaled=1; }
static inline LONG InterlockedIncrement(volatile LONG *v) { return ++*v; }
static inline LONG InterlockedExchange(volatile LONG *v,LONG value) { LONG old=*v; *v=value; return old; }
static inline LONG InterlockedCompareExchange(volatile LONG *v,LONG value,LONG compare) {
	LONG old=*v; if(old==compare) *v=value; return old;
}
NTSTATUS KeWaitForSingleObject(KEVENT *,int,int,int,LARGE_INTEGER *);
DECLSPEC_NORETURN void KeBugCheckEx(ULONG,ULONG_PTR,ULONG_PTR,ULONG_PTR,ULONG_PTR);
static inline void RtlInitUnicodeString(UNICODE_STRING *s, const WCHAR *v) { s->Buffer=v; }
static inline int RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, int ignore) {
	(void)ignore; return wcscmp(a->Buffer,b->Buffer)==0;
}
void *ExAllocatePool2(uint64_t Flags,size_t Bytes,ULONG Tag);
void ExFreePoolWithTag(void *Memory,ULONG Tag);
#endif
