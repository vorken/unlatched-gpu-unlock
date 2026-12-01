<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: record final experimental publication scope. -->
# Modification notices

On 30 November 2026 I added [UR4-r3 UEFI source](uefi/README.md), with its
[separate modification record](uefi/MODIFICATIONS.md), inherited credits,
synthetic storage identities and sanitized evidence. I left the Windows
driver/controller algorithms unchanged. I extended the source checker for
the separate UEFI review status and retained EDK2 licensing; local generated
firmware comparisons, payloads and validation outputs stay out of archives.

Modified 27 November 2026 for unlatched-gpu-unlock. The immediate base is
blhs2030/GPU-Unlock-windows at `e1bb9b6dbe020bd9eb02c23d0718c033fb7b0d2c`.
Original license/copyright notices remain. Changed retained source and
documentation files carry dated comments; the adapted pnp_hal.c is also marked.

Retained modified paths relative to that snapshot:

- `CONTRIBUTING.md` — dated notice in file.
- `docs/README.linux.md` — dated notice in file.
- `Makefile` — dated notice in file.
- `README.md` — dated notice in file.
- `SECURITY.md` — dated notice in file.
- `tests/unlock_shim/linux/printk.h` — dated notice in file.
- `VERSION` — plain metadata; version/source-preparation change recorded here.
- `windows/assets_builtin.c` — dated notice in file.
- `windows/backend_sim.c` — dated notice in file.
- `windows/build_driver.ps1` — dated notice in file.
- `windows/compat.h` — dated notice in file.
- `windows/hal.h` — dated notice in file.

The version metadata now names 0.10.8. New project files and added tests/tools
carry SPDX tags. Retired Windows CLI/helper files are omitted, while shared
HAL declarations, compatibility headers and simulator support remain.
pnp_hal.c retains credit for adaptation from the earlier Windows HAL.
See CREDITS.md, PROVENANCE.json and RELEASE-NOTES.md.

Modified 28 November 2026: integrate r5 reviewfix1 retry journal/header, monitor and manual refill; retain the proven engine/reset/MSI path. Port explicit target/signer inputs into both protected tasks, add regression models and refresh the private release gates. All overlaid source files have dated notices; original credits and licence texts remain.

Modified 28 November 2026: documentation-only first-r5-boot/readiness snapshot; add sanitized boot/MMA/UltraBERT evidence and remaining prepublication steps. All code/test/build/tool/licence inputs unchanged from the validated preboot export.

Modified 28 November 2026: documentation/evidence-only second-r5-boot snapshot; close the multiple-normal-boots gate with exact saved-ticket/raw-proof evidence. No code/test/tool/build/licence change or second-boot performance claim.

Modified 28 November 2026: add display-timeout evidence and explicit publication-only step-4 waivers; add allowlisted release-checker handling and focused tests. Native driver/controller/host/build inputs unchanged. Untested hardware flags remain false.

Modified 28 November 2026: documentation/evidence-only regular manual-refill snapshot. Scope the manual gate to the demonstrated enabled-session path and retain disabled resume under recovery. No driver/controller/tool/test/build/licence change.

Modified 28 November 2026: final experimental source-release preparation on explicit operator instruction. Waive remaining recovery/full-shutdown publication tests without rewriting their actual false pass flags. Extend only release-checker waiver metadata/models and source packaging readiness reporting; native driver/controller/host/build unchanged. Rewrite release-facing status and contact, correct stale r3/count references, retain recovery guidance and all evidence.

Modified 28 November 2026: documentation-only follow-up records current read-only power settings, differentiates effective Fast Startup off from stored HiberbootEnabled=1, and explains historical missing EFI PCI I/O publication/device DMA permissions accurately. Native/code/tests/tools/build unchanged from the immediately preceding release-ready snapshot.

Modified 28 November 2026: clarify yuuichirou0808 prior PCI-state/Code 43 work, separate independent MSI implementation from prior design, retire stale authorship counts, preserve unavailable-reference notices and benchmark/NVIDIA distribution boundaries. Documentation/provenance only; native code/tests/tools/build unchanged.

## Combined description update — 1 December 2026

I rewrote the project overview, About-description metadata, component landing pages, documentation index and release notes for both Windows and UEFI. I added a sanitized report of the unresolved overnight graphics failure. I retained all native code, build paths, licences, upstream notices and prior evidence bytes. The new source-publication description does not convert an untested case or observed failure into a pass.
