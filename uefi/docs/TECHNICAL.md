<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: source-linked explanation of the tested UEFI integration. -->
# How the UEFI integration works

For structured file/symbol navigation, use [INTEGRATION-MAP.json](../INTEGRATION-MAP.json)
and the [diagnosis/adaptation/build workflow](AI-WORKFLOW.md).

The demonstrated result is a pre-Windows tensor-rate unlock on the documented
AMD/NVIDIA hybrid laptop, with the AMD-driven internal panel and NVIDIA-driven
external displays still usable after Windows starts. The tested route does not
require switching to dGPU-only mode or loading the experimental Windows filter.
It retains an active firmware IOMMU and checks its mappings and permissions.

This guide describes UR4-r3 and the retained 610.43.03 engine. It is not a claim
of general MUX-laptop compatibility or the first implementation of GPU unlocking.
The [overnight graphics failure](KNOWN-ISSUES.md) remains unresolved. Short
performance measurements establish the intended rate change, not long stability.

## The firmware obstacle

On this laptop in the captured hybrid configuration, firmware did not publish
the GPU endpoint's `EFI_PCI_IO_PROTOCOL` or the parent bridge's corresponding
interface. The GPU was still present and readable through a PCI root bridge.
The IOMMU protocol was also present. These are distinct interfaces and facts.

A conventional endpoint PCI-I/O transport cannot simply use the missing handle.
For this configuration, a native transport supplies PCI configuration and BAR
access through `EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL`. Its PCI-shaped adapter is a
private call interface for the port; it is never installed as a firmware
protocol or passed off as a newly enumerated GPU handle.

Root-bridge buffer mapping alone was insufficient in the earlier investigation:
sampled translations existed but effective device read/write permissions were
zero. Consequently, a successful `Map()` call is not treated as permission to
start the engine. See the [historical observations](../../docs/TESTED-CONDITIONS.md).
UEFI defines root-bridge access and DMA mapping in its
[PCI bus support chapter](https://uefi.org/specs/UEFI/2.10/14_Protocols_PCI_Bus_Support.html).

## Boot and execution sequence

The diagram shows a successful attempt. Denied/inert paths and unsafe stops
are handled separately as described below.

```mermaid
flowchart TD
    F["Firmware: enrolled internal BootNext entry"] --> D["AUTO-BOOT.efi: validate route and queue bounded retry"]
    D --> A["GA104-UR4.efi: validate policy, source, Windows target and assets"]
    A --> S["Spend one attempt and read back durable state"]
    S --> M["Allocate and map owned buffers through the root bridge"]
    M --> P["Grant IOMMU permissions and verify translations and neighbors"]
    P --> E["Credited unlock engine, selectors and one PCIe FLR"]
    E --> C["Prove containment, revoke, unmap and free"]
    C --> L["Seal log and current-boot result"]
    L --> W["Original Windows EFI loader, then normal NVIDIA driver"]
    W --> H["Protected healthy-boot proof and seven-attempt renewal"]
    W --> B["Separate MMA and UltraBERT measurements"]
```

The [internal boot layout](BOOT-LAYOUT.md) explains the two ESPs, file paths,
device-path checks and synthetic identifier substitutions. Storage routing
selects the application and Windows loader. GPU/root-bridge/IOMMU binding
selects the hardware access path. One does not replace the other.

## Admission before GPU work

[bootstrap.c](../source/bootstrap.c) checks the loaded image's source handle,
its enrolled `BootCurrent` load option, the source partition geometry, the
24-byte session options and the policy bank. A retained same-boot guard or an
invalid/exhausted bank refuses another engine attempt.

[app.c](../source/app.c) establishes the original Windows loader target before
opening the automatic policy. It opens the run log, disables the firmware
watchdog and discovers the exact hardware/firmware profile. Asset files must
match their expected sizes and SHA256 values. The application then calls
`UaConsume()` in [auto_policy.c](../source/auto_policy.c): the nonvolatile spend
must be written and read back before DMA preparation, bus mastering or engine
writes. Loading files or discovering a route is not an unlock attempt.

The observer's A15 reference inputs cover `PciBus`, `AmdNbioIOMMUDxe` and
`PciRootBridge`. [permission_probe.c](../source/observer/permission_probe.c)
matches executable images and callback relationships before private firmware
reads; the root/IOMMU fingerprints and context used by the transport are
admission checks. Some PCI-tree observations are diagnostic, as the source
comments state; a logged observation is not automatically an execution gate.
Private reads are restricted through the current EFI memory map to accepted
allocated RAM ranges. The reference arrays are generated locally by
[prepare_bios_fingerprints.py](../tools/prepare_bios_fingerprints.py).
The existing A15 profile rejects the changed A17 firmware.

The transport also checks the captured hybrid display policy, expected PCI
identities/state, missing endpoint/parent interfaces and the display framebuffer
conditions required for its reset path. It does not change the MUX policy to
make the GPU's endpoint interface appear.

## Owned mappings and IOMMU permission grants

The retained engine sees compatible Linux/PCI operations through
[port.c](../source/port.c) and [root_transport.c](../source/root_transport.c).
Firmware services still own the actual buffer allocations and map tokens.

The DMA arena is 96 MiB. It is backed by 49 separately allocated and mapped
pieces, each **strictly below 512 pages**, with a maximum of 511 pages at
4096 bytes per page. The limit is an audited constraint of this firmware path,
not a general limit imposed by the UEFI specification. The small mapping path
is part of the ownership model; increasing one map to 512 pages is not an
equivalent refactor.

For every piece, `GuRootPrepare()` requires the requested length to be mapped
exactly, an aligned and bounded device address, a unique returned token, and
non-overlapping CPU/device ranges. The firmware's private map-record shape is
checked against the owned allocation, length, page count and device address.

`UrSnapshot()` walks the observed four-level GPU translation format, verifies
the expected physical backing and initially absent permissions, then snapshots
complete leaf pages. Each entry is marked as owned or neighboring. Before and
after permission changes, `UrTablesCheck()` verifies the saved context, route
to each leaf page, owned entries and unchanged neighboring entries. Its read
cache is rebuilt for each proof; no cached table proof survives a firmware
mapping callback.

The permission call is deliberately visible in the source:

```c
UrIommu->SetAttribute(UrIommu, UrImage, bank->token, 3);
```

The handle is this application's loaded-image handle, and the token is its
own root-bridge mapping token. This is an **A15-specific firmware path**, not a
portable assertion that any loaded-image handle is a valid GPU device handle.
The integration validates the actual observed GPU translation context and
permission changes. It does not fabricate a GPU handle or patch IOMMU page
tables directly. Firmware `Map`, `SetAttribute` and `Unmap` perform the changes.

The public [EDK2 IOMMU interface](https://github.com/tianocore/edk2/blob/c1415771ac592ad8509351c46cd3cda4f38d7d52/MdeModulePkg/Include/Protocol/IoMmu.h)
defines the mapping-token and device-handle contract, read/write access flags,
and revocation through zero access. That interface alone does not guarantee
the behavior of this firmware-specific route. Software page-table checks also
do not constitute a general proof of hardware DMA isolation.

The engine's suballocations remain within individual mapped pieces. Allocation
records retain the requested and rounded size, CPU address, device address and
live state. Freeing requires an exact owned allocation and a containment proof;
an engine allocator cannot release an arbitrary firmware allocation.

## The credited unlock engine and reset

[Zagitta's engine](https://github.com/Zagitta/gpu-unlock), carried through the
credited Windows port, remains in [vendor/unlock_610.c](../source/vendor/unlock_610.c).
It performs the firmware/FWSEC transaction, selector programming and reset
sequence. The integration adapts memory, PCI access and lifecycle operations;
it does not introduce a new tensor-unlock algorithm.

The retained transaction checks firmware results and the SS0/SS1 selectors,
performs one PCIe function-level reset, waits for post-reset state and verifies
the required quiescent state, selectors and WPR2 condition before release.
The expected selector values are `0x88888888` and `0x8`. Register readback alone
is not substituted for the engine's firmware-result checks. A later MMA run is
still required to measure the effective tensor rate.

The engine's 610.43.03 input assets are separate from the installed Windows
NVIDIA 617.42 driver. Local asset preparation does not flash the laptop BIOS
or replace the installed Windows driver. [Credits](../CREDITS.md) identify
Zagitta, the blhs2030 Windows base, tobecsw's UEFI base and its credited lineage,
TianoCore headers and the project-specific integration contributions.

## Why both display paths can remain available

The integration leaves the tested hybrid/MUX configuration unchanged. The AMD
iGPU continues to own the internal-panel path; Windows initializes NVIDIA for
the external-display path after the preboot work. The preboot admission checks
include the firmware display/framebuffer conditions needed for the NVIDIA FLR.
Keeping an external display connected is distinct from allowing a firmware
framebuffer to depend on the GPU being reset.

The useful distinction is therefore an unlock through the root-bridge/IOMMU
path when hybrid firmware withholds the endpoint PCI-I/O interface. It is not
an IOMMU bypass, an iGPU disable operation or a forced dGPU-only configuration.
The successful boot and throughput results demonstrate this combination on
the documented laptop. They do not prove universal hybrid-display support or
eliminate the recorded overnight graphics failure.

## Containment, cleanup and handoff

After the engine, the application requires engine success, one FLR, quiescence
and no retained/live engine allocations or fault. The transport checks bus
mastering/pending transactions, the observed engine state and ownership before
releasing DMA backing.

`GuRootFinish()` revokes access using `SetAttribute(..., 0)`, verifies the
permission changes, unmaps each owned token and verifies mapping absence.
Only then are the backing buffers freed. Final PCI state is compared with the
saved state. Ambiguous ownership, failed containment or unproven cleanup stops
the application and retains resources; it does not hand uncertain DMA state
to Windows. The unsafe-stop path calls for physical power-off.

[app_io.c](../source/app_io.c) checks submitted log bytes, handles short writes
and errors, flushes/closes/reopens the file and compares the exact length and
SHA256. The current-boot receipt binds the engine/cleanup result and log digest.
Firmware readback is not an independent proof of final SSD media durability.

[native_route.c](../source/native_route.c) loads the original Windows loader
from the uniquely matched target ESP and verifies the loaded child's device
handle. It clears the unlock-specific load options before starting Windows.
A returned loader is recorded as a return, not a successful Windows boot.
The normal Windows NVIDIA driver subsequently initializes the GPU; the
experimental Windows unlock filter is absent on this tested UEFI route.

## Automatic retries and healthy renewal

The dispatcher has no GPU/MMIO/DMA operations. For attempts 1–6 it queues its
own next `BootNext` before loading the engine application. Attempt 7 leaves
no queued retry, allowing the normal Windows-first order to serve as fallback.
Foreign `BootNext` choices are preserved. Windows Recovery remains enabled.
The standard meanings of these variables are described by the
[UEFI boot manager specification](https://uefi.org/specs/UEFI/2.10/03_Boot_Manager.html).

The protocol uses a 96-byte nonvolatile policy bank, a same-boot volatile guard,
a 176-byte engine receipt, a separate 64-byte dispatcher trace and 24-byte load
options. CRC fields check structure and accidental corruption; protected
Windows deployment and proof checks provide a separate trust boundary.
A dispatcher trace alone is not current-boot engine proof.

After at least 180 seconds of healthy Windows and matching current-boot proof,
the protected monitor in [Common.ps1](../operator/Common.ps1) queues the future
route before renewing seven attempts. The [protocol parser](../operator/Protocol.cs)
checks the enrolled session, epoch, attempt, source/target identities and result.
Missing proof, bad health or conflicting state does not earn renewal. This
UEFI policy is independent of the Windows filter's five-attempt policy.

## What the evidence establishes

The successful private-profile boot demonstrates the intended route, engine
result, cleanup/handoff and healthy renewal. Recorded MMA measurements show
the unlocked FP16/BF16-to-FP32 and TF32 rates. Selected UltraBERT runs supply
application measurements and four saved-score comparisons. These are separate
claims with separate evidence in [results](RESULTS.md).

External NVIDIA display activity can consume GPU resources after Windows starts;
full tensor rates do not mean all simultaneous workloads retain peak throughput.
The overnight TDR, general recovery, exhaustion, many repeated cycles,
sleep/D3cold and general accuracy limits remain in [known issues](KNOWN-ISSUES.md).

## Source, build and review map

| Component | Source or instructions |
| --- | --- |
| Internal storage and Windows target | [Boot layout](BOOT-LAYOUT.md), [native route](../source/native_route.c) |
| Dispatcher and boot-variable checks | [bootstrap.c](../source/bootstrap.c) |
| Automatic application sequencing | [app.c](../source/app.c), [auto_policy.c](../source/auto_policy.c) |
| Native transport, mappings and cleanup | [root_transport.c](../source/root_transport.c), [root_transport.h](../source/root_transport.h) |
| Firmware references and read gates | [permission_probe.c](../source/observer/permission_probe.c), [root_bridge.c](../source/observer/root_bridge.c) |
| Engine and adaptation | [unlock_610.c](../source/vendor/unlock_610.c), [port.c](../source/port.c) |
| Asset and log verification | [app_io.c](../source/app_io.c) |
| Windows enrollment, parsing and monitoring | [Common.ps1](../operator/Common.ps1), [Protocol.cs](../operator/Protocol.cs), [BootMonitor.ps1](../operator/BootMonitor.ps1) |
| Host and fault models | [tests](../source/tests), [controller models](../operator/Test-Models.ps1) |
| Local inputs and build commands | [Build guide](BUILD.md), [BIOS profile](../BIOS-PROFILE.json) |

The mechanism and its source are published. Machine-unique identifiers,
proprietary firmware payloads and generated BIOS comparison bytes are excluded.
The public reference controller deliberately refuses enrollment until a local
exact profile is independently reviewed. This is not a ready-to-install generic
UEFI release; reproducing a different layout or firmware requires more than
replacing one GUID or removing a check.
