<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: tested disk geometry, EFI paths and identity-binding explanation. -->
# Tested internal boot layout and identity binding

The tested route uses a dedicated FAT32 ESP on the internal Samsung SSD 970 EVO
Plus 1TB, in the existing gap between C: and D:. Windows remains on its existing
installation and boots through its original Microsoft loader on the original
ESP. The dedicated unlock ESP holds the dispatcher, application, local assets
and logs. It does not replace the Microsoft loader or require the USB at boot.

The geometry below is the real tested geometry retained in the published
reference source. Machine-unique disk/partition GUIDs and serial identifiers
were replaced with synthetic values. The physical layout, paths and identity
checks are material parts of the implementation.

## Physical partition order

| Role | Creation-time partition number | Offset, bytes | Size, bytes |
| --- | ---: | ---: | ---: |
| Original Windows ESP | 1 | 1048576 | 104857600 |
| Microsoft reserved partition | 2 | 105906176 | 16777216 |
| C: basic-data partition | 3 | 122683392 | 321210286080 |
| Dedicated unlock ESP | 5 | 321332969472 | 805306368 |
| D: basic-data partition | 4 | 322139324416 | 644245094400 |

The unlock ESP occupies 768 MiB of the existing 769 MiB C:–D: gap and leaves
1 MiB before D:. It is FAT32 with 4096-byte allocation units, label `GU_INTERNAL`
and no assigned Windows drive letter. Existing volumes were not moved or shrunk
to create it. Its GPT partition type is the standard EFI System Partition type.
The table describes the pinned partitions, not a requirement to fill the disk.

Partition numbers are not physical order: the newly created partition was
number 5 even though it lies before D:. Windows disk numbers, drive letters and
UEFI Shell names such as `fs0:` are not durable identity checks. The controller
matches partition GUIDs, types, offsets and sizes; the enrolled EFI load option
also carries the actual source partition number.

## Files and control flow

```text
Samsung 970 EVO Plus, GPT
  Original Windows ESP
    \EFI\Microsoft\Boot\bootmgfw.efi     original Windows handoff target

  Dedicated GU_INTERNAL ESP between C: and D:
    \EFI\GA104\UR4\AUTO-BOOT.efi         BootNext dispatcher
    \EFI\GA104\UR4\GA104-UR4.efi         unlock application
    \EFI\GA104\UR4\ASSETS\...           locally prepared firmware inputs
    \EFI\GA104\UR4\...                  per-attempt logs
```

An enrolled firmware entry identifies the dispatcher on the dedicated ESP.
The dispatcher validates that entry and loads the unlock application from the
same source device. The application validates the distinct original Windows
ESP and its loader before GPU work. After successful cleanup and proof logging,
control passes to that loader. A separate loader copy under C:\EFI is not the
target selected by this route.

Native [device-path validation](../source/native_route.c) requires exactly one
source and one target filesystem, matching their configured partition GUIDs
and byte geometry. Both must have an NVMe namespace in the path and share the
same parent device-path prefix. USB paths are rejected. The loaded application's
source handle and the loaded Windows child's target handle must match the
validated partitions. This binds the route to two partitions on the same NVMe
path instead of choosing the first file named `bootmgfw.efi`.

The [dispatcher](../source/bootstrap.c) additionally checks the enrolled
`BootCurrent` option's source geometry, dispatcher path and session options.
BootNext supplies the bounded automatic route while the normal Windows-first
BootOrder remains the fallback. These checks are independent of GPU PCI and
IOMMU discovery, which the [technical guide](TECHNICAL.md) explains separately.

## Which identity belongs where

| Role | Binding points |
| --- | --- |
| Source unlock ESP | `UaSource` in [auto_protocol.h](../source/auto_protocol.h), `Source` in [Protocol.cs](../operator/Protocol.cs), source volume/file paths and disk-layout verification |
| Original Windows ESP | `UaWindows` / `Target`, native Windows device path and [Get-UaWindowsLoader](../operator/Common.ps1) |
| Disk and existing partitions | [Identity.ps1](../operator/Identity.ps1): disk model/geometry/readiness plus unique local identities and preserved partition geometry |
| Firmware entry | [LoadOption](../operator/Protocol.cs) and dispatcher checks: source number, start, size, GUID, file path and enrollment session |
| Windows acknowledgement | Protected request and current-boot proof: matching session, epoch, attempt and source/target identities |

The source and target GUIDs must agree across the native code, C# parser,
controller paths, firmware option and protected proof. A label or filename
cannot substitute for those agreements. The public `1111…` and `2222…` values
are consistent placeholders for the two roles, not identifiers to copy onto
another disk. The protocol vendor GUID is a separate namespace constant.

## What adaptation still requires

The public layout verifier contains an unconditional refusal in `Get-Gu970Disk`
and synthetic serial/disk values. The public GPU-instance profile is also not
enrolled. Thus, published source does not silently become a working installation
by compiling it or finding the same SSD model.

A local profile needs reviewed actual identities, its complete partition
geometry, matching native/controller definitions, the correct original Windows
loader, verified EFI device paths, protected payload/task deployment, recovery
and hardware validation. Moving the ESP or changing the target requires revisiting
the corresponding geometry and route checks; publishing this laptop's unique
GUID bytes would not establish those properties on another machine.

The retained exact A15 firmware and NVIDIA-driver gates still apply. See
[build requirements](BUILD.md), [technical sequence](TECHNICAL.md) and
[known issues](KNOWN-ISSUES.md). No partitioning or deployment command is supplied
by this explanatory page.
