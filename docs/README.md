<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Documentation index

Windows and UEFI documentation covers each path's signing requirements, boot
policy and test results separately.

| Area | Entry points |
| --- | --- |
| Project overview | [Windows and UEFI](../README.md) |
| Windows KMDF | [Windows landing page](../windows/README.md), [build](BUILD.md), [operations](OPERATIONS.md), [recovery](RECOVERY.md) |
| Windows evidence | [Results](RESULTS.md), [tested conditions](TESTED-CONDITIONS.md), [historical Windows release notes](../windows/RELEASE-NOTES.md) |
| UEFI reference | [UEFI landing page](../uefi/README.md), [profile/build](../uefi/docs/BUILD.md), [credits](../uefi/CREDITS.md) |
| UEFI mechanism | [Root-bridge/IOMMU walkthrough](../uefi/docs/TECHNICAL.md), [internal boot layout and identity binding](../uefi/docs/BOOT-LAYOUT.md) |
| Coding-assistant entry points | [AGENTS.md](../AGENTS.md), [UEFI machine-readable map](../uefi/INTEGRATION-MAP.json), [diagnosis/adaptation/build workflow](../uefi/docs/AI-WORKFLOW.md) |
| UEFI evidence | [Results](../uefi/docs/RESULTS.md), [known issues and overnight failure](../uefi/docs/KNOWN-ISSUES.md) |
| Source publication | [Readiness](PUBLICATION-READINESS.md), [checklist](PUBLICATION-CHECKLIST.md), [procedure](PREPUBLICATION-STEPS.md) |

The root release gate retains the Windows r5 evidence/waivers. The UEFI gate
is independent; it records its synthetic profile and unresolved stability issue.
Neither gate means that every hardware case passed.

README.linux.md and kernel/linux-legacy/ are inherited archived Linux material.
Their authors' notices remain; they are not instructions for either Windows path.
