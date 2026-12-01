<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI source publication scope. -->
# Security and reporting

This project contains experimental Windows kernel and preboot UEFI code using
undocumented GPU behavior, PCI configuration writes, DMA mappings and reset
handoff. Support is narrow and component-specific. The UEFI public storage
profile deliberately refuses deployment; the exact A15 firmware checks must
not be bypassed to imply support for other firmware or machines.

The Windows path uses a locally test-signed KMDF filter. The UEFI path runs
before the original Windows loader and requires the experimental filter to be
absent. Both tested paths used Secure Boot off. A source build does not confer
trust, install a driver, enroll the UEFI route or validate a different profile.

Windows-side automatic workers run as SYSTEM from protected installations.
Exact image, signer where applicable, proof, task and boot identity checks
matter. Follow the component's recovery instructions and preserve evidence
before cleanup. Administrative compromise is outside these path protections.
The AMD/iGPU driver is outside the implementation scope, even though my hybrid
test system also uses it. The [overnight graphics failure](uefi/docs/KNOWN-ISSUES.md)
remains unresolved.

For sensitive reports, prefer the repository's private vulnerability-reporting
channel if enabled. Otherwise open an issue asking for a private contact with
a minimal description and no sensitive attachments. Do not post private keys,
raw dumps, firmware, personal paths, GPU UUIDs, model weights or private data.
The repository is https://github.com/vorken/unlatched-gpu-unlock.
Preparing or uploading source does not itself enable private reporting or
contact anyone.
