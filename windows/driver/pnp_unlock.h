/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Modified 2026-11-28: bounded five-boot persistent arming journal. */
#ifndef GU_PNP_UNLOCK_H
#define GU_PNP_UNLOCK_H
/* Record of the one unlock attempt (GULK v2). Persisted as one REG_BINARY
 * value with plain registry writes: ULONG fields and CHAR text only, no
 * native pointers, enums or Booleans, so an offline decoder can read it
 * without this header.
 *
 * Version 2 lists final differences and their owners. In 0.10.7, separate
 * GPHF v1 evidence records MSI replay and before/reset/final images. This
 * GULK layout remains unchanged and does not assert a write policy. It shows how
 * the attempt's token was made durable. */
#define GU_UNLOCK_MAGIC 0x4b4c5547u /* GULK */
#define GU_UNLOCK_VERSION 2u
#define GU_UNLOCK_DIFFS 48u
#define GU_UNLOCK_LOG 4096u
/* How far the attempt got. The record is rewritten at each step, so a start
 * that never returns still shows the last step reached. */
enum gu_unlock_stage {
	GU_UNLOCK_NOT_REACHED = 0,	/* cold entry not ready, or no attempt armed */
	GU_UNLOCK_HOOK,			/* engine hook entered, decode still on */
	GU_UNLOCK_SNAPSHOT,		/* configuration image saved */
	GU_UNLOCK_ENGINE,		/* engine running */
	GU_UNLOCK_ENGINE_DONE,		/* engine returned; selectors read back */
	GU_UNLOCK_OBSERVED,		/* configuration after the engine compared with the image */
	GU_UNLOCK_TOKEN_NOT_DURABLE,	/* the token was refused: no store made it durable, or a replay could not
						 * be ruled out. The engine did not run. */
	GU_UNLOCK_REPLAY_REFUSED,	/* the marker says this attempt already ran */
	GU_UNLOCK_SKIPPED		/* hook entered after a cancellation */
};
/* Who owns a configuration dword that differs, after Microsoft's "Accessing
 * PCI device configuration space": the header, a capability, or the space
 * outside both, which is the vendor's to define. */
enum gu_unlock_owner {
	GU_UNLOCK_OWNER_UNKNOWN = 0,	/* the capability lists of the image were not well formed */
	GU_UNLOCK_OWNER_HEADER = 1,
	GU_UNLOCK_OWNER_CAPABILITY = 2,
	GU_UNLOCK_OWNER_VENDOR = 3
};
/* What the operator chose when arming. */
enum gu_unlock_policy {
	GU_UNLOCK_REQUIRE_DURABLE = 0,	/* the engine runs only if the token was made durable */
	GU_UNLOCK_ACCEPT_UNDURABLE = 1,	/* the operator accepted that a crash can repeat the attempt */
	GU_UNLOCK_BOOT_RETRY = 4, /* five durably journaled full-boot attempts */
	GU_UNLOCK_NEXT_BOOT = 2 /* next full boot after recorded shutdown; consumed at cold Fill */
};
/* Why the token was refused, when it was. */
enum gu_unlock_refusal {
	GU_UNLOCK_REFUSAL_NONE = 0,
	GU_UNLOCK_REFUSAL_NOT_DURABLE = 1,	/* no store accepted the token */
	GU_UNLOCK_REFUSAL_REPLAY_UNRULED = 2	/* the marker could not be read, so a replay is not ruled out */
};
struct gu_unlock_diff { ULONG Offset, Before, After, Owner; };
struct gu_unlock_status {
	ULONG Magic, Version, Bytes, Stage;
	/* The operator's attempt identity, when it was armed (UTC FILETIME), and
	 * the policy the arm chose. */
	ULONG AttemptLo, AttemptHi, ArmLo, ArmHi, ArmAgeSeconds, Policy;
	/* Consume: Mode=0 written and read back, then made durable by a hive
	 * flush or by a marker file written through and read back. */
	ULONG ConsumeStatus, ReadbackStatus, Readback;
	ULONG FlushStatus, MarkerStatus, Durable, UndurableAccepted, ReplayRefused, LaterFlushStatus, Refusal;
    /* UndurableAccepted is the applied replay-risk override: policy 1 can
     * also accept an unreadable prior marker after a durable write succeeds.
     * Thus this flag and Durable can both be 1. Field name/layout retained. */
	/* Configuration space saved before the engine and compared afterwards. */
	ULONG SnapshotStatus, SnapshotBytes;
	ULONG EngineResult, EngineLo, EngineHi;	/* errno; microseconds inside */
	ULONG Ss0Before, Ss1Before, Ss0After, Ss1After, PlmAfter, Wpr2HiAfter;
	ULONG Exposed, Resets, ResetFailures, Retained, Aborted, Cancelled;
	ULONG CommandOriginal, CommandAfterEngine, CommandFinal;
	/* Comparisons of the configuration space with the image, all read-only.
	 * FinalDifferences counts every dword that differs at the last one;
	 * Listed counts those the latest successful comparison lists: header first, then capability, then
	 * vendor. An unused entry has Offset 0xFFFFFFFF. */
	ULONG Observations, FailedObservations, FinalDifferences;
	ULONG Listed, HeaderDifferences, CapabilityDifferences, VendorDifferences;
	struct gu_unlock_diff Diff[GU_UNLOCK_DIFFS];
	ULONG Reserved[4];
	CHAR Log[GU_UNLOCK_LOG];		/* last engine messages, newest at the end */
};
#endif
