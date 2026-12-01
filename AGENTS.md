<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Project map for coding assistants

This repository contains two integrations of Zagitta's tensor-rate unlock:
the Windows KMDF filter and the native UEFI path. Start with [README.md](README.md).
Upstream engine authorship and inherited port code must remain credited in
[CREDITS.md](CREDITS.md) and [uefi/CREDITS.md](uefi/CREDITS.md).

## Read before diagnosing or changing a component

| Task | Primary sources |
| --- | --- |
| Windows driver, controller or build | [windows/README.md](windows/README.md), [docs/BUILD.md](docs/BUILD.md), [docs/OPERATIONS.md](docs/OPERATIONS.md), [docs/RECOVERY.md](docs/RECOVERY.md) |
| UEFI mechanism and hardware interfaces | [uefi/docs/TECHNICAL.md](uefi/docs/TECHNICAL.md) |
| Internal ESP, Windows loader or storage adaptation | [uefi/docs/BOOT-LAYOUT.md](uefi/docs/BOOT-LAYOUT.md) |
| UEFI file/symbol/configuration map | [uefi/INTEGRATION-MAP.json](uefi/INTEGRATION-MAP.json) |
| UEFI diagnosis, adaptation and build workflow | [uefi/docs/AI-WORKFLOW.md](uefi/docs/AI-WORKFLOW.md), [uefi/docs/BUILD.md](uefi/docs/BUILD.md) |
| Performance and stability claims | [docs/RESULTS.md](docs/RESULTS.md), [uefi/docs/RESULTS.md](uefi/docs/RESULTS.md), [uefi/docs/KNOWN-ISSUES.md](uefi/docs/KNOWN-ISSUES.md) |

The JSON map describes source relationships, not live hardware state or proof
that a local machine is enrolled. Check source symbols before adapting it to a
changed revision. The source is authoritative when documentation drifts.

## Keep these distinctions explicit

- Hybrid firmware withheld the GPU endpoint's PCI-I/O interface, not the IOMMU.
  The tested native transport uses the root bridge and the active IOMMU.
- The PCI-shaped transport view is private. It is not a firmware GPU protocol.
- A root-bridge mapping, a permission grant, an engine result, Windows handoff,
  measured tensor rate and long stability are different pieces of evidence.
- UEFI uses seven eligible attempts. The Windows filter uses five. Their gates,
  proof formats, signing requirements and evidence cannot substitute for each other.
- Public UEFI identities are synthetic; tested geometry and paths are retained.
  The controller deliberately refuses live deployment. A successful build is
  not enrollment, and replacing one GUID is not a validated profile adaptation.
- Every native DMA mapping remains below 512 pages, at most 511. Preserve exact
  ownership, translation/neighbor checks, containment and cleanup requirements.
- The UEFI grant path depends on the audited A15 firmware. It is not a generic
  EDK2 promise about loaded-image handles. Do not claim A17 or another board is
  supported by removing a comparison or ignoring a failed proof.

## Workflow

1. Establish the requested component and operation: inspect, diagnose, build,
   adapt or deploy. An inspection/build request does not imply boot-variable,
   partition, driver, signing or task changes. Honor the user's authorized scope.
2. Record the exact source revision and local evidence. Follow the source map
   from the observed failure to its admission check. Preserve the first error.
3. For adaptation, enumerate all binding points in the JSON map, including
   storage, firmware, GPU/display and Windows-driver dependencies. Inspect the
   actual machine instead of treating example identifiers as its configuration.
4. Make the smallest coherent change. Preserve upstream notices, existing
   evidence and completed candidates. Keep generated firmware/BIOS bytes,
   executable payloads and raw private captures out of source commits.
5. Run checks appropriate to the change. Documentation needs source/link/diff
   checks; it does not require rerunning native or GPU workloads. Changed native
   or policy guards need the relevant host/fault models and reviewed build checks.
6. Report what passed, what was actually measured, what changed and what remains
   unproven. Do not repair a failure by editing an old receipt into a pass.

Use neutral project descriptions. Retain first-person wording for recorded
tests and measurements where appropriate. Commit titles should describe the
resulting change, such as rewritten descriptions or documented boot routing.

## Baseline source check

From the repository root:

```powershell
python -B ./tools/check_publication.py --require-release-ready
```

This is a file-only publication check, not a hardware compatibility certificate.
See the component build guides for native and controller validation commands.
Do not infer current unlock from an old success record or a status window;
current-boot proof and measured performance must be evaluated separately.
