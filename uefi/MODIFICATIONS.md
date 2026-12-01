<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Integration and public export

Zagitta's 610.43.03 engine is retained through the credited Windows r5 port,
with an adapted tobecsw UEFI base. The native transport addresses the tested
machine's missing endpoint EFI PCI I/O interface through narrowly verified
firmware/root-bridge/IOMMU paths. Added integration features include strict
mapping lifecycle/readback checks, 511-page pieces, boot identity, logging,
durable attempt accounting, a dispatcher and protected Windows acknowledgement.
The retained engine is tied to its credited snapshot rather than an unspecified
current upstream release.

The public source export adds licence/modification notices, portable host-test
input paths and documentation. Private storage identities are replaced with
consistent synthetic test identities in the native ABI, C# parser and reference
controller. The public disk-identity lookup unconditionally refuses deployment.
Private installation fixtures and packager/route-plan metadata are excluded.
This is a reference profile; its identity changes have not been hardware-tested.

The current automatic-application model replaces the old manual-application
validation entry. Obsolete manual-only runners and tests are omitted. Route
models use a synthetic Windows load-option fixture containing no captured
Windows BCD or private GPT identity.

Proprietary BIOS comparison arrays are excluded. A local generator requires
the same three exact A15 module/code hashes; it preserves the production
comparisons and rejects A17. Engine, transport, 511-page mapping limit and
seven-attempt algorithms remain unchanged apart from notices. Public builds
use different storage identities from the private deployed images and are not
claimed byte-identical to them. PROVENANCE.json lists per-file hashes and changes.

Existing Windows driver/controller algorithms remain unchanged. UEFI evidence
and source status are separate from the earlier Windows publication waivers.

The 1 December 2026 description rewrite clarifies the integration and export
process. Runtime inputs, upstream notices and evidence remain unchanged.
