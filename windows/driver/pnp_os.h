/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Modified 2026-11-28: bounded five-boot persistent arming journal. */
#ifndef GU_PNP_OS_H
#define GU_PNP_OS_H
/* Everything that talks to the OS beyond the owner's own WDF calls.
 *
 * The shared part is pnp_os_common.c, compiled into the driver and into the
 * host tests unchanged. The leaves below it are pnp_os_kernel.c in the driver
 * and fake_os.c in the host tests: register accessors, clock, pool, file read
 * and formatted output. No decision is made in any leaf. */
#include "../compat.h"
#include "pnp_dma.h"
#include "pnp_startup.h"
#include "pnp_unlock.h"
#include <stdarg.h>

struct gu_txn_status;
struct gu_os_bar0;		/* adapter-private mapped BAR0 */
struct gu_os_bus { BUS_INTERFACE_STANDARD interface; };

/* Parameters\Mode: 0/default is inert; 3 selects cold admission with at most
 * two eligible Fill attempts. DriverEntry reads the token; consumption is
 * deferred until first-prepare/D0/config admission, before MSE/MMIO.
 * 4 selects the single unlock attempt: the engine runs at the first eligible
 * cold Fill. Values 1/2 are historical regression identifiers and inert. */
#define GU_MODE_INERT 0u
#define GU_MODE_PROBE 1u
#define GU_MODE_UNLOCK 2u
#define GU_MODE_COLD_ENTRY 3u /* admission only, no reset/firmware/DMA mapping */
#define GU_MODE_UNLOCK_ATTEMPT 4u /* engine once, only in the GU_UNLOCK_BUILD image */

#if defined(GU_RETIRED_TRANSACTION_TESTS) && (defined(GU_KERNEL_BUILD) || defined(_KERNEL_MODE))
#error Retired reset/unlock tests must never be enabled in a kernel driver
#endif
static inline BOOLEAN GuOsModeEnabled(ULONG mode)
{
	if (mode == GU_MODE_COLD_ENTRY) return TRUE;
#ifdef GU_UNLOCK_BUILD
	if (mode == GU_MODE_UNLOCK_ATTEMPT) return TRUE;
#endif
#ifdef GU_RETIRED_TRANSACTION_TESTS
	if (mode == GU_MODE_PROBE || mode == GU_MODE_UNLOCK) return TRUE;
#endif
	return FALSE;
}

/* Mode 4 arming. The operator writes Mode=4, an attempt identity, the UTC
 * time of arming and a policy while the system is fully up, so those are
 * durable. The attempt runs only while the arm is fresh. That bounds what an
 * unspent arm can do, and how often a crash can repeat an attempt whose token
 * was not made durable; five minutes is three times what a restart took to
 * reach the first Fill on the laptop (104 s, measured on 2026-11-26).
 *
 * The token is the one thing the mode makes durable. No other hive flush is
 * issued: on this machine ZwFlushKey fails about two seconds after boot,
 * where the first Fill runs, and succeeds later in the same boot. */
#define GU_ATTEMPT_FRESH_SECONDS 300ull
/* An arm time may lie this far ahead of the clock read at a later boot. */
#define GU_ATTEMPT_CLOCK_SLACK 1200000000ull	/* two minutes, FILETIME units */
/* What the marker file says at this load. */
enum gu_attempt_marker {
	GU_MARKER_UNCHECKED = 0, GU_MARKER_ABSENT, GU_MARKER_OURS, GU_MARKER_OTHER, GU_MARKER_UNREADABLE, GU_MARKER_PREPARED, GU_MARKER_RETRY_JOURNAL
};
/* Why the token was refused, when it was. Kept apart from the status codes
 * the refusals return: those are shared with other failures. */
enum gu_attempt_refusal {
	GU_REFUSAL_NONE = 0,
	GU_REFUSAL_NOT_DURABLE,		/* no store accepted the token */
	GU_REFUSAL_REPLAY_UNRULED		/* the marker could not be read, so a replay is not ruled out */
};
struct gu_attempt {
	ULONG IdLo, IdHi, ArmLo, ArmHi;
	ULONG AgeSeconds;
	ULONG Policy;			/* enum gu_unlock_policy */
	ULONG Marker;			/* enum gu_attempt_marker */
	ULONG Refusal;			/* enum gu_attempt_refusal */
	BOOLEAN Latched, Consumed, Durable, UndurableAccepted, ReplayRefused;
	NTSTATUS ConsumeStatus;		/* the token: written, read back, made durable, or not run */
	NTSTATUS ReadbackStatus;	/* Mode read back afterwards */
	ULONG Readback;
	NTSTATUS FlushStatus;		/* ZwFlushKey on the service key, right after the token */
	NTSTATUS MarkerStatus;		/* the marker file, written through and read back */
	NTSTATUS LaterFlushStatus;	/* a second attempt at that flush, after the start */
};
BOOLEAN GuOsAttemptClaim(void);
NTSTATUS GuOsAttemptConsume(void);
BOOLEAN GuOsAttemptActive(void);
const struct gu_attempt *GuOsAttempt(void);
/* Read the marker file before the first Fill: an attempt that already ran is
 * refused there. */
void GuOsAttemptMarker(void);
/* After the start: when the token's flush failed, try once more. */
void GuOsAttemptFlushLater(void);

/* The token's second store, independent of the registry: one file that names
 * the attempt, written through to the disk before any GPU write. At a later
 * load the file says whether this attempt already ran. The operator
 * controller uses the same path:
 *   System32\drivers\gpuunlock\UnlockAttempt.consumed */
#define GU_MARKER_BYTES 64u
#define GU_ATTEMPT_TEXT 52u		/* "gpuunlock consumed ", eight hex words' worth, terminator */
/* Overwrite only this arm's existing 64-byte prepared slot, flush, close. */
NTSTATUS GuOsLeafMarkerWrite(const char *Text);
/* Read it into GU_MARKER_BYTES. STATUS_OBJECT_NAME_NOT_FOUND when there is none. */
NTSTATUS GuOsLeafMarkerRead(char *Text);

/* The five firmware files the engine names, each matched on the final path
 * component of its Linux name. Read once at PrepareHardware. */
#define GU_OS_ASSET_COUNT 5
#define GU_OS_ASSET_MAX (128u * 1024u * 1024u)
extern const char *const GuOsAssetNames[GU_OS_ASSET_COUNT];
struct gu_os_assets {
	u8 *data[GU_OS_ASSET_COUNT];
	size_t size[GU_OS_ASSET_COUNT];
};

/* ------------------------------------------------------------- shared */
ULONG GuOsReadMode(WDFDRIVER Driver);
struct gu_cold_load {
	ULONG TrialLo, TrialHi, Index, Remaining, Consumed;
	u64 SystemTime, BootTime; /* FILETIME units; boot time is an estimate */
};
const struct gu_cold_load *GuOsColdLoad(void);
BOOLEAN GuOsColdClaim(void);
NTSTATUS GuOsColdConsume(void);
void GuOsTimeIdentity(u64 *SystemTime, u64 *BootTime);
NTSTATUS GuOsLastShutdown(u64 *Time);
NTSTATUS GuOsBusAcquire(WDFDEVICE Device, struct gu_os_bus **Bus);
void GuOsBusRelease(struct gu_os_bus *Bus);
/* Read-only configuration access, first 256 bytes. Returns bytes read, 0 on
 * failure. The OS owns BARs and bus mastering. */
u32 GuOsConfigRead(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length);
/* Extended configuration space, up to 4 KiB, read-only. Returns bytes read.
 * The header and the capabilities are the operating system's to modify
 * (Microsoft, Accessing PCI device configuration space); these read wrappers do not write. Mode 4 additionally has an experimental
 * MSI-only replay helper in pnp_handoff.c; see the 0.10.7 policy review. */
u32 GuOsConfigSpace(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length);
/* Map BAR0, found by its bus address among the device's own resources. */
NTSTATUS GuOsBar0Map(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated,
		     u32 Bar0Config, struct gu_os_bar0 **Bar0, void **Virtual,
		     size_t *Length);
void GuOsBar0Unmap(struct gu_os_bar0 *Bar0);
NTSTATUS GuOsAssetsLoad(WDFDEVICE Device, struct gu_os_assets **Assets);
void GuOsAssetsRelease(struct gu_os_assets *Assets);
/* Index of the named asset, or a negative errno. */
int GuOsAssetFind(const struct gu_os_assets *Assets, const char *Name,
		  const u8 **Data, size_t *Size);
/* printf-compatible formatting of the engine's messages. Always
 * NUL-terminated and truncated to fit; returns the length written. */
size_t GuOsFormat(char *Buffer, size_t Bytes, const char *Format, va_list Args);
/* Rewrite z and ll size modifiers into the OS printf dialect. Returns the
 * length written, 0 when the result does not fit. */
size_t GuOsNormalizeFormat(char *Out, size_t Bytes, const char *Format);
/* Best effort: one record under the device's own Device Parameters key. */
NTSTATUS GuOsStatusWrite(WDFDEVICE Device, const struct gu_txn_status *Status);
/* Create only the named child beneath the API-returned device scope. */
NTSTATUS GuOsDeviceSubkey(WDFDEVICE Device, PCWSTR Name, WDFKEY *Key);
/* The attempt's own record under that scope. Plain writes, never flushed. */
struct gu_unlock_status;
NTSTATUS GuOsUnlockWrite(WDFDEVICE Device, const struct gu_unlock_status *Status);
/* Run Func later at PASSIVE_LEVEL in a system worker thread. The work item is
 * parented to Device; the framework disposes it before the device's cleanup
 * callback (Microsoft, "Using Framework Work Items"). */
NTSTATUS GuOsQueueWork(WDFDEVICE Device, EVT_WDF_WORKITEM *Func);

/* -------------------------------------------------------------- leaves */
u32 GuOsLeafConfigRead(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length);
NTSTATUS GuOsLeafBar0Map(PHYSICAL_ADDRESS Physical, size_t Length,
			 struct gu_os_bar0 **Bar0, void **Virtual);
void GuOsLeafBar0Unmap(struct gu_os_bar0 *Bar0);
u32 GuOsRegRead(const volatile void *Virtual);
void GuOsRegWrite(u32 Value, volatile void *Virtual);
u64 GuOsClockUs(void);
void GuOsDelayUs(u32 Microseconds);
void *GuOsAlloc(size_t Bytes);
void GuOsFree(void *Memory);
NTSTATUS GuOsLeafAssetLoad(ULONG Index, u8 **Data, size_t *Size);
/* Formats an already normalized (OS printf dialect) string. */
void GuOsLeafFormat(char *Buffer, size_t Bytes, const char *Normalized, va_list Args);
size_t GuOsTextLength(const char *Text, size_t Limit);
void GuOsDbgPrint(int Error, const char *Text);
#endif
