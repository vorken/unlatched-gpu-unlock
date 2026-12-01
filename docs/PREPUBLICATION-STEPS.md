<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI source publication scope. -->
# Publishing the combined experimental source

Target: [vorken/unlatched-gpu-unlock](https://github.com/vorken/unlatched-gpu-unlock).
I chose the existing public repository, with Windows and UEFI as separate
components. This update uses its existing public history, not the private
workspace history or a new fork. It does not need a private-review repository
or a repository visibility change.

## Review the combined presentation

Use [PROJECT.json](../PROJECT.json) for the exact GitHub About description and
topics. The [root overview](../README.md) presents both paths;
[Windows](../windows/README.md) and [UEFI](../uefi/README.md) each explain their
own requirements. Use the title **Windows r5 and UEFI UR4-r3 — experimental
source update** and [RELEASE-NOTES.md](../RELEASE-NOTES.md) if creating a release.
Publishing source does not require creating a GitHub release or uploading binaries.

Keep the unresolved overnight TDR, synthetic UEFI deployment refusal, exact
A15 gate, test-signing distinction, upstream credit and measured-result limits
visible. Do not turn a false hardware pass flag or a known failure into a pass.

## Check the exact source

```powershell
python -B .\tools\check_publication.py --require-release-ready
if ($LASTEXITCODE -ne 0) { throw 'Source publication check failed' }
python -B .\tests\publication\test_gate_waivers.py
if ($LASTEXITCODE -ne 0) { throw 'Windows publication models failed' }
python -B .\tests\publication\test_uefi_gate.py
if ($LASTEXITCODE -ne 0) { throw 'UEFI publication models failed' }
```

These are file-only checks. Carry previous native validation only while its
exact inputs remain unchanged. A later runtime/controller change needs its own
review and appropriate tests. Do not infer new hardware success from packaging.

## Upload only the reviewed source

Use an ordinary non-forced push of the reviewed commit to `main`, after checking
that the public branch still matches the reviewed base. A changed remote head
requires review before integrating it. Set the GitHub About description and
topics from PROJECT.json, then verify the public head and metadata.

Exclude private audit trees/history, firmware, NVIDIA packages, signed drivers,
catalogs, keys, symbols, raw captures, model weights and datasets. Preserve
licences, notices, provenance and the exact source archive/hash. Non-sensitive
reports go to repository issues; follow [SECURITY.md](../SECURITY.md) for sensitive
reports. No installation, re-arming, refill, partition or boot-setting action is
needed to publish this source.
