<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Integration and public export

I retained Zagitta's610.43.03 engine through the credited Windows r5 port,
and adapted the credited tobecsw UEFI base. My native transport addresses this
machine's missing endpoint EFI PCI I/O interface through narrowly verified
firmware/root-bridge/IOMMU paths. I added strict mapping lifecycle/readback,
511-page pieces, boot identity, logging, durable attempt accounting, dispatcher
and protected Windows acknowledgement. I do not claim that this equals an
unspecified current upstream release.

For this public source export I added licence/modification notices, portable
host-validation input paths and documentation. I replaced private storage
identities with consistent synthetic test identities in the native ABI,
C# parser and reference controller. I added an unconditional refusal in the
public disk-identity lookup. I excluded private captured-installation fixtures
and the private packager/route-plan metadata. This is a reference profile;
these identity changes have not been hardware-tested.

I replaced the old manual-application validation entry with the current
automatic-application model and omitted its obsolete manual-only review runner
and application test. I supplied a synthetic Windows load-option fixture for
the route models; it contains no captured Windows BCD or private GPT identity.

I omitted the proprietary BIOS comparison arrays and added a local generator
that demands the same three exact A15 module/code hashes. It does not weaken
the production comparisons or accept A17. I retained the engine, transport,
511-page limit and seven-attempt algorithms apart from notices. The public
build is not claimed byte-identical to my private deployed images because its
storage identities differ. PROVENANCE.json lists per-file hashes and changes.

I left the existing Windows driver/controller algorithms unchanged. The new
UEFI evidence and source status are separate from the earlier Windows waivers.
