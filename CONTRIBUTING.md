<!-- Modified for Unlatched, 2026-11-27: Windows integration/publication preparation; original notices retained. -->
<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Contributing

Preserve upstream copyrights/notices and component provenance. Put the chosen
SPDX tag in source comments and a prominent dated notice on modified inherited
files; adding an SPDX line does not establish permission for unlicensed code.
Keep the combined work GPL-2.0-only and applicable MIT and BSD-2-Clause-Patent notices intact.

Use offline fake-device tests for code changes. Extend behavioral assertions
and targeted mutation checks when a guard changes. Do not replace a missing
test with a convenient PASS count. Record toolchain and source hashes. Hardware
tests need a separate explicit hardware-test decision and recovery plan. Never
modify a frozen candidate to make its old evidence appear current.

Do not submit firmware, NVIDIA/Microsoft binaries or symbols, signed outputs,
keys/certificates, raw private collections, model weights or datasets. Keep
personal paths, signer defaults and device instance identifiers out of source.
Do not broaden hardware allowlists without corresponding evidence and review.
