<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: experimental source release and explicit publication waivers. -->
# Publishing the reviewed experimental source

The operator accepted the completed tests as sufficient on 28 November 2026.
**No additional laptop test is required by this release checklist.** Untested
retry/exhaustion/fallback, disabled recovery/re-enrollment and full shutdown/
full-boot behavior remain explicitly disclosed and waived for publication.
The source release retains all native guards and [recovery instructions](RECOVERY.md).

## 1. Use the final source snapshot

Publish the reviewed 0.10.8 r5 reviewfix1 source export, not the private driver
working tree or hardware-test delivery. Preserve the final archive, checksum,
licences, credits and provenance. Do not change the source to make it appear
that an untested case passed. The optional future validation work is described
by the untested cases in [readiness](PUBLICATION-READINESS.md), not a release hold.

## 2. Run the file-only final checks

```powershell
Set-Location -LiteralPath 'C:\src\unlatched-gpu-unlock'
python -B .\tools\check_publication.py --require-release-ready
if ($LASTEXITCODE -ne 0) { throw 'Source publication check failed' }
python -B .\tests\publication\test_gate_waivers.py
if ($LASTEXITCODE -ne 0) { throw 'Publication waiver models failed' }
```

These checks do not query or change the GPU, arming, tasks, signing or power
settings. Full native validation is carried only when the exact validated
native inputs are unchanged. A future driver/operator change needs its own
offline review and validation; it does not inherit the hardware result blindly.

## 3. Review the exact upload

Target repository: https://github.com/vorken/unlatched-gpu-unlock.
Public maintainer: vorken and Unlatched contributors. Use repository issues for
non-sensitive reports and SECURITY.md for the security-report route.
Keep the experimental scope, AMD/NVIDIA hybrid MUX details, Windows signing
requirements and limitations visible in README and release notes.

The upload must contain source/docs and the seven hash-allowlisted small test
fixtures only. Exclude build output, private audit trees/history, firmware,
NVIDIA packages, signed drivers/catalogs, keys/certificates, symbols, raw private
collections, model weights and datasets. Use a clean source history; do not
copy the private workspace's history or publish ticket identities.

## 4. Choose the actual public upload

After inspecting the exact source/archive and destination, commit/push the
reviewed files and choose public visibility or an experimental source release.
The preparation/checker never makes this remote change itself. Use the release
title "0.10.8 r5 reviewfix1 — experimental Windows source release" and the
prepared RELEASE-NOTES.md. Do not attach the private signed test delivery.

The current installed laptop needs no reinstallation, Arm, EnableBoot or
manual refill for publication. Its existing future bank is separate from
source publication. No additional hardware action is implied by this guide.
