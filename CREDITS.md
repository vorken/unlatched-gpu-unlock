<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: public project maintainer identity. -->
# Credits and origin

I added a separate [UEFI integration](uefi/README.md). Its
[detailed credits](uefi/CREDITS.md) identify Zagitta's engine, the
blhs2030 Windows-carried code, the tobecsw UEFI base and its credited
craftingmod/rough2515-hub lineage, TianoCore headers and other inherited
components. I distinguish that reused code from my native transport,
DMA ownership, 511-page mapping, boot-route, retry, logging and validation work.
I preserve all upstream notices and do not claim to have invented the unlock.

**The unlock is Zagitta's.** [Zagitta/gpu-unlock](https://github.com/Zagitta/gpu-unlock)
supplies the unlock technique/engine, register knowledge, firmware pipeline,
tests and archived Linux component. I supply the Windows and UEFI integrations documented in this repository.

The immediate Windows base is [blhs2030/GPU-Unlock-windows](https://github.com/blhs2030/GPU-Unlock-windows)
at `e1bb9b6dbe020bd9eb02c23d0718c033fb7b0d2c`. The engine is preserved as
carried by that snapshot, including its compiler adaptation; this is not a
claim that it equals an unspecified current upstream release. Removing the
old Windows executable does not remove blhs2030's contribution: compatibility
headers, Linux API shims, shared HAL declarations, synthetic assets and
simulator remain. `windows/driver/pnp_hal.c` is adapted from that port's HAL.

| Source | Contribution and scope |
| --- | --- |
| [Zagitta/gpu-unlock](https://github.com/Zagitta/gpu-unlock) | Unlock engine/technique, firmware pipeline, tests and Linux origin; GPL-2.0-only |
| [blhs2030/GPU-Unlock-windows](https://github.com/blhs2030/GPU-Unlock-windows) | Immediate Windows base, shims and adapted HAL structure; inherited GPL notices retained |
| [tobecsw/rtx3080m-unlock](https://github.com/tobecsw/rtx3080m-unlock) | UEFI compatibility/I/O/FLR base; saved snapshot `3bba414a85b2`, credited craftingmod/rough2515-hub lineage and notices retained; see [UEFI provenance](uefi/PROVENANCE.json) |
| [TianoCore/edk2](https://github.com/tianocore/edk2/tree/c1415771ac592ad8509351c46cd3cda4f38d7d52) | Pinned UEFI headers; original BSD-2-Clause-Patent notices retained |
| [yuuichirou0808/nvidia-gpu-unlock-windows](https://github.com/yuuichirou0808/nvidia-gpu-unlock-windows) | Boot-filter design and published PCI-state/Code 43 restoration reference; no code included |
| [XWIDE/X-WIDE-gpu-unlock-win](https://github.com/XWIDE/X-WIDE-gpu-unlock-win) | Comparison reference; no code included |
| [WildFlash1st/cmp90hx-unlock](https://github.com/WildFlash1st/cmp90hx-unlock) | V67 constants via the generator; pinned origin and GPL notice in firmware/NOTICE.md |
| [PZH1gdmu/CMP40HX-Unlock](https://github.com/PZH1gdmu/CMP40HX-Unlock) | EFI reference; preserved notice in licenses/CMP40HX-MIT.txt |
| [NVIDIA/open-gpu-kernel-modules](https://github.com/NVIDIA/open-gpu-kernel-modules) | Source definitions and extraction input; relevant MIT notice preserved, firmware license is separate |
| [KohakuBlueleaf/mmapeak](https://github.com/KohakuBlueleaf/mmapeak), derived from [ReinForce-II/mmapeak](https://github.com/ReinForce-II/mmapeak) | Benchmark attribution only; code/binary not redistributed |

The Windows filter, framework DMA ownership, guarded MSI replay, operator
policy, records/decoders, fake WDF/OS framework and regression tests were
developed for this project. Copied/adapted parts retain their provenance.
File/line counts are not used as an authorship or ownership percentage.

yuuichirou0808's [porting notes](https://github.com/yuuichirou0808/nvidia-gpu-unlock-windows/blob/main/docs/PORTING.md)
already describe Code 43 after a successful unlock and its repair through
restoring Windows-programmed PCI state, including MSI/MSI-X. This narrow MSI
handoff implementation and laptop-specific analysis are independent work;
I do not claim to be the first Windows port or the first PCI-state repair.
No implementation from that unlicensed design reference is included.

The inherited engine is identified by the direct-base commit above, rather
than by an assertion that every file equals today's upstream main. Old file
counts predate removal of the retired tool and publication cleanup. Line-ending
changes and modification notices also affect byte comparisons; none measures
authorship. Preserve provenance, file notices and component licence texts.

The CMP40HX reference URL was unavailable (404) when rechecked; its preserved
MIT notice remains. NVIDIA source definitions and pinned extraction inputs
have separate provenance from the NVIDIA firmware licence. No firmware or
benchmark source/binary is distributed. For the pinned mmapeak, attribution
does not establish redistribution permission; obtain a licence grant before
including code or a compiled benchmark in a future delivery.

Framework range-request refusal and reset/MSI restoration findings were made
against the particular Windows/framework/driver binaries used in development;
they are not claims about every Windows version. The observed hardware scope
is stated in docs/RESULTS.md. Related projects are not endorsers.

Maintained by [vorken](https://github.com/vorken) and Unlatched contributors. The combined work is GPL-2.0-only with
original notices retained. Preserve LICENSE, licenses/ and firmware/NOTICE.md.
Support for the original unlock author: https://buymeacoffee.com/zagitta
