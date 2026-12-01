<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI source publication scope. -->
# Combined source publication checklist

- [x] Shared overview and separate Windows/UEFI landing pages, results and build paths.
- [x] First-person project prose with Zagitta-led credits and preserved upstream notices.
- [x] Distinct signing requirements: Windows test-signed filter versus UEFI with test signing off.
- [x] Windows r5 native inputs and historical evidence retained; four waivers remain explicitly scoped.
- [x] UEFI reviewed native inputs retained; synthetic reference profile refuses live deployment.
- [x] Exact A15, one-laptop and storage-profile limits remain visible; A17 remains rejected.
- [x] Seven-attempt UEFI policy and five-attempt Windows policy described separately.
- [x] Unresolved 1 December overnight graphics failure disclosed in README, release notes and known issues.
- [x] Short performance gains, slower 1 × 2K inference, thermal flags and accuracy limits disclosed.
- [x] Source-only distribution excludes private identities, firmware, keys, raw dumps and executable payloads.
- [x] Strict source checks, privacy/licence scan, publication models and input-preservation checks.
- [ ] Retain the exact final staged index and source archive in the local preparation receipt.
- [ ] Push the reviewed commit to the existing public repository and verify its About metadata.

The last two actions are recorded by the local preparation/publication receipts;
this checklist alone is not evidence of a remote upload. I do not publish the
private signed Windows delivery or the hardware-tested private UEFI profile.
See [publication steps](PREPUBLICATION-STEPS.md).
