<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI source publication scope. -->
# Combined source publication checklist

- [x] Shared overview and separate Windows/UEFI landing pages, results and build paths.
- [x] Clear project descriptions; first-person testing observations; Zagitta-led credits and preserved upstream notices.
- [x] Distinct signing requirements: Windows test-signed filter versus UEFI with test signing off.
- [x] Windows r5 native inputs and historical evidence retained; four waivers remain explicitly scoped.
- [x] UEFI reviewed native inputs retained; synthetic reference profile refuses live deployment.
- [x] Exact A15, one-laptop and storage-profile limits remain visible; A17 remains rejected.
- [x] Seven-attempt UEFI policy and five-attempt Windows policy described separately.
- [x] Unresolved 1 December overnight graphics failure disclosed in README, release notes and known issues.
- [x] Short performance gains, slower 1 × 2K inference, thermal flags and accuracy limits disclosed.
- [x] Source-only distribution excludes private identities, firmware, keys, raw dumps and executable payloads.
- [x] Strict source checks, privacy/licence scan, publication models and input-preservation checks.
- [x] Exact staged index and source archive retained in the 1 December preparation receipt.
- [x] Combined Windows/UEFI source published in the existing public repository, with matching About metadata.

The original combined-source publication is commit
[`e9e2f30`](https://github.com/vorken/unlatched-gpu-unlock/commit/e9e2f30af3d547318ce0be904a74a01097140d9a).
Later documentation updates retain separate validation and publication receipts;
this checklist alone is not evidence of a later remote upload. The private signed
Windows delivery and hardware-tested private UEFI profile are excluded.
See [publication steps](PREPUBLICATION-STEPS.md).
