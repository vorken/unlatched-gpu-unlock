<!-- Modified for Unlatched, 2026-11-27: Windows integration/publication preparation; original notices retained. -->
<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: explicit repository reporting route. -->
# Security and reporting

This is experimental kernel code running below the NVIDIA driver. It uses
undocumented GPU behavior and guarded PCI configuration writes/reset handoff.
The native target is narrow; broader device support requires separate review.
The legacy Windows helper/CLI, raw physical DMA fallback and platform reset
are not included in the operator flow. The AMD/iGPU stack is outside scope.

The automatic worker runs as SYSTEM from a protected installation. Exact image,
catalog, selected signer, proof and task identity checks remain important.
Recovery must disable the native gate before task/file cleanup and preserve
evidence. Administrative compromise is outside those directory protections.

Once a repository is public, prefer its private vulnerability-reporting channel
if enabled. Otherwise open an issue asking for a private contact, with a minimal
description and no sensitive attachments. Do not post private keys, dumps,
firmware, personal paths, GPU UUIDs, model weights or filing data. The repository is https://github.com/vorken/unlatched-gpu-unlock.
Preparing the source does not enable private reporting or contact anyone.
