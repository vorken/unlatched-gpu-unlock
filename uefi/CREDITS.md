<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Credits and scope

**The unlock engine and technique are Zagitta's.** I do not claim to have
invented the tensor unlock or to have written all the code in this directory.

| Origin | What I reused or referenced |
| --- | --- |
| [Zagitta/gpu-unlock](https://github.com/Zagitta/gpu-unlock) | The underlying unlock technique,610.43.03 engine, firmware pipeline and register knowledge; GPL-2.0-only |
| [blhs2030/GPU-Unlock-windows](https://github.com/blhs2030/GPU-Unlock-windows), reviewed commit `e1bb9b6dbe020bd9eb02c23d0718c033fb7b0d2c` | The Windows-carried engine and compatibility work, carried through my r5 reviewfix1 integration |
| [tobecsw/rtx3080m-unlock](https://github.com/tobecsw/rtx3080m-unlock), reviewed saved snapshot `3bba414a85b2` | UEFI compatibility, I/O/FLR, allocation/runtime/format/SHA base and inherited notices; I adapted this code for my transport and entry policy |
| craftingmod/rtx30-unlock; rough2515-hub/rtx3080-unlock-public | The UEFI lineage credited by the saved tobecsw source; I preserve its notices without inventing an unavailable craftingmod commit |
| [TianoCore/edk2](https://github.com/tianocore/edk2/tree/c1415771ac592ad8509351c46cd3cda4f38d7d52) | Pinned UEFI headers with original BSD-2-Clause-Patent notices and licence |
| [PZH1gdmu/CMP40HX-Unlock](https://github.com/PZH1gdmu/CMP40HX-Unlock) | Inherited EFI reference and preserved MIT notice; the link was unavailable in the earlier review |
| [NVIDIA/open-gpu-kernel-modules](https://github.com/NVIDIA/open-gpu-kernel-modules) | Pinned source definitions/extraction input; MIT source notice is separate from NVIDIA's firmware licence |
| [WildFlash1st/cmp90hx-unlock](https://github.com/WildFlash1st/cmp90hx-unlock) | V67 generation constants through the existing credited firmware pipeline |
| [KohakuBlueleaf/mmapeak](https://github.com/KohakuBlueleaf/mmapeak), derived from ReinForce-II/mmapeak | Performance measurement only; I do not redistribute its source or binary |

I implemented the laptop-specific native root-bridge/IOMMU integration,
checked suballocation/mapping ownership and permission proofs, the below 512-page
mapping rule, boot-source and Windows-target binding, log readback checks,
durable seven-attempt policy, BootNext dispatcher, protected Windows proof and
renewal/recovery tooling, and the associated host/fault/mutation checks.
Those are integration contributions, not ownership claims over the reused
engine, UEFI base or headers. Source provenance records the saved base hashes
and the later public-export edits.

I preserve [the upstream UEFI notices verbatim](THIRD_PARTY_NOTICES-UPSTREAM.md),
the project GPL-2.0-only licence and component notices under LICENSES.
BIOS code-comparison arrays and NVIDIA binary assets must be generated or
obtained locally; I do not redistribute them in this source package.
