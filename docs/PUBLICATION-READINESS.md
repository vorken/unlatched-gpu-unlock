<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: experimental source release and explicit publication waivers. -->
# Experimental source publication readiness

**Ready for source publication: 0.10.8 r5 reviewfix1, 28 November 2026.**
This statement covers the reviewed source export with the limitations below.
The preparation operation does not upload, change repository visibility or
create a release. Source builds stay unsigned; the locally test-signed hardware
delivery and private raw captures remain separate.

| Area | Demonstrated evidence |
| --- | --- |
| Normal automatic operation | Two consecutive exact r5 boot/renewal cycles; durable Fill spend, engine/selectors/MSI/NVIDIA success, renewed five-attempt bank |
| Tensor throughput | First-boot FP16/BF16-to-FP32 about 83–84 TFLOPS versus 42.3 stock; TF32 about 41 versus 21.1 |
| UltraBERT inference | Both complete runs retained; all-six-pass median, +35.8% at 1x32K; no clear 1x2K gain |
| Output checks | Four saved full-window scores match exactly per run; unchanged checkpoint/source |
| Display timeout/monitor | Unlocked MMA ratios and healthy advancing watch despite 430 dropped diagnostic events; lower absolute rates/controls, cause unknown |
| Regular manual refill | Operator task Ready/result 0 and fresh five-attempt future bank, enabled session with an already-full bank |
| Deployment/status | Saved exact SYSTEM task XML/security reviewed; operator protected payload hash/ACL traversal passed; actual login window observed |
| Offline code validation | 13 suites/62 retained host checks, 611 model executions, 27 rejected negative variants, two clean WDK analysis builds/INFs/unsigned images |

The operator removed the remaining hardware-test publication requirements.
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
The exact current power state and historical UEFI interface/DMA blocker are
documented in [tested conditions](TESTED-CONDITIONS.md).
It is not a production-signed driver or general compatibility
claim. Training, long-duration stability, general accuracy, full pipeline speed
and survival of GPU power loss were not measured.

See [release checklist](PUBLICATION-CHECKLIST.md), [publication steps](PREPUBLICATION-STEPS.md)
and [results](RESULTS.md). Historical r3 evidence remains separately labelled.
