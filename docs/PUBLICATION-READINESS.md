<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI source publication scope. -->
# Combined experimental source publication

This update was prepared on 1 December 2026 for the existing public repository,
`vorken/unlatched-gpu-unlock`. It combines the Windows 0.10.8 r5 reviewfix1
source with the UEFI UR4-r3 reference source. Native inputs remain identical to
the separately reviewed exports. The root Windows version stays 0.10.8; this
documentation update does not invent a new driver version.

Source-publication readiness does not mean that all hardware tests passed.
The [Windows gate](../RELEASE-GATE.json) retains its historical evidence and
four explicit publication waivers. The [UEFI gate](../uefi/RELEASE-GATE.json)
is separate, with synthetic identities and live deployment disabled.

**Known runtime failure:** the private UEFI-unlocked profile developed an
overnight graphics deadlock and fatal NVIDIA timeout recovery on 1 December.
The original trigger and any unlock contribution remain unresolved. This update
includes [the incident](../uefi/docs/KNOWN-ISSUES.md) and sanitized findings.
A later successful boot/renewal is not a fix or a new performance measurement.

## UEFI evidence and limits

Recorded tests demonstrate normal internal-SSD boot without USB/F7, connected
displays, matching engine/cleanup/handoff proof, one retry admission and healthy
renewal of seven future attempts. Full-rate MMA measured 84.2/84.2/42.1 TFLOPS for
FP16/BF16-to-FP32 and TF32. Selected inference has separately documented gains,
a noisy 1 × 2K regression, thermal slowdown and limited saved-score checks.

Two EFI builds, host/ASan models, behavioral guard mutants, controller models
under Windows PowerShell 5.1 and PowerShell 7, source-gate models and exact
private-profile reproduction checks support the reviewed UEFI export. This
documentation update carries those unchanged input hashes; it does not repeat
hardware or native builds. See [UEFI provenance](../uefi/PROVENANCE.json).

All-seven exhaustion, many repeated cycles, general recovery, sleep/D3cold,
GPU power-loss survival and latest SSD-log durability remain unestablished.
The public synthetic profile is deliberately not enrolled or hardware-tested.
The A15 firmware gate rejects A17. The Windows waivers do not cover these cases.

## Historical Windows r5 readiness — 28 November 2026

The following section applies only to the Windows driver and its saved tests.
Its publication decisions do not claim UEFI stability or broader compatibility.

| Area | Demonstrated evidence |
| --- | --- |
| Normal automatic operation | Two consecutive exact r5 boot/renewal cycles; durable Fill spend, engine/selectors/MSI/NVIDIA success, renewed five-attempt bank |
| Tensor throughput | First-boot FP16/BF16-to-FP32 about 83–84 TFLOPS versus 42.3 stock; TF32 about 41 versus 21.1 |
| UltraBERT inference | Both complete runs retained; all-six-pass median, +35.8% at 1x32K; no clear 1x2K gain |
| Output checks | Four saved full-window scores match exactly per run; unchanged checkpoint/source |
| Display timeout/monitor | Unlocked MMA ratios and healthy advancing watch despite 430 dropped diagnostic events; lower absolute rates/controls, cause unknown |
| Regular manual refill | Task Ready/result 0 and a fresh five-attempt future bank, enabled session with an already-full bank |
| Deployment/status | Saved exact SYSTEM task XML/security reviewed; protected payload hash/ACL traversal passed; actual login window observed |
| Offline code validation | 13 suites/62 retained host checks, 611 model executions, 27 rejected negative variants, two clean WDK analysis builds/INFs/unsigned images |

The remaining Windows hardware-test publication requirements were explicitly waived.
RELEASE-GATE.json retains false actual pass flags and explicit publication-only
waivers for retry/fallback, five-attempt exhaustion, recovery/re-enrollment
(including disabled resume), and full shutdown/full-boot behavior. These are
**untested limitations**, not validated recovery or power-transition claims.
No native driver, arming, retry limit, proof or health guard was relaxed.
Recovery instructions remain available in [RECOVERY.md](RECOVERY.md).

Final source/evidence, licence/credit, dated-notice/SPDX, privacy, contact,
archive and local index checks are completed by the final preparation record.
The publication checker accepts only the four authorized waiver names and
still requires all unwaived tests, matching evidence, final review and explicit
source-publication approval. Focused file-only models cover that behavior.
Unchanged native code validation is carried by exact input hashes; only the
publication tools/models are changed and rechecked in this final snapshot.

Public identity: vorken/unlatched-gpu-unlock; maintainer vorken and Unlatched
contributors. Non-sensitive reports use repository issues; SECURITY.md gives
the private-reporting/fallback route without inventing an email address.
Zagitta leads the credits. The release is experimental and supported by one
AMD/NVIDIA hybrid MUX laptop configuration, with test signing enabled and Secure
Boot disabled. Hibernation is disabled, standby unavailable and sleep/hibernate
timers Never; Fast Startup is effectively off despite a stored on preference.
The Windows test power state and the historical UEFI interface/DMA blocker are
documented in [tested conditions](TESTED-CONDITIONS.md).
It is not a production-signed driver or general compatibility
claim. Training, long-duration stability, general accuracy, full pipeline speed
and survival of GPU power loss were not measured.


## Distribution and final source checks

Zagitta-led engine credit, the Windows and UEFI bases, their upstream lineage,
TianoCore headers and applicable licence notices are preserved. The package contains
source and reviewed small fixtures, excluding firmware, executable payloads,
private deployment identities, keys, raw memory dumps, models and datasets.
The final local preparation receipt records source checks, archive/index
verification and whether any remote action actually occurred.

See [the checklist](PUBLICATION-CHECKLIST.md), [publication steps](PREPUBLICATION-STEPS.md)
and the [documentation index](README.md).
