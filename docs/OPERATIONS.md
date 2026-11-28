<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: r5 reviewfix1 private release preparation. -->
# Operations for r5 reviewfix1

Use a separately reviewed signed delivery and its full phase commands. The
source verifier generates an unsigned review package only; VerifyFiles is its
only package action. There is no automatic signing, trust import, installation,
arming, task registration, power change or reboot in the build workflow.

For a reviewed signed delivery, the operator supplies the exact NVIDIA
instance and signer with -GpuInstanceId and -SignerThumbprint. Both values are
validated and propagated into the two protected SYSTEM task actions. Examples
use neutral paths; never copy an OEM number or another machine's instance.

The reviewed replacement order is: preserve old collection and exact saved
INF; ResetBoot/archive old enrollment; use the old exact-INF Remove route;
new Stage and InstallInert; inspect displays and require a real fresh current-
boot inert receipt; EnableBoot; update/verify the user login task; independently
verify the two SYSTEM tasks, protected payload and ACLs. Stop if a manual
unarmed restart is required. No phase should automatically reboot.

EnableBoot prepares five eligible future attempt boots and registers startup
BootHealth plus GpuUnlock-0.10.8-ReplenishBudget without triggers. Do not also
run Arm. Before a later manual test restart require Mode=4, AutoBootEnabled=1,
schema=2, phase=pending, retry_max=5, retry_used=0 and retry_remaining=5, paired
with the expected signed image. Take a collection after the test boot and
review current attempt/sequence/durable engine/MSI/NVIDIA records and renewal.
Do not accept an older successful record as proof of the current boot.

Manual refill is optional recovery from an exhausted/disabled retained bank,
not a setup step: Task Scheduler as Administrator -> Task Scheduler Library ->
GpuUnlock-0.10.8-ReplenishBudget -> Run. Require three minutes uptime and the
exact healthy reviewed installation. Inspect Last Run Result and BootStatus.
It replenishes future attempts only; no current-boot unlock, other task start
or reboot occurs. Do not repeatedly start it while a prior run is active.

Show-UnlockStatus.ps1 can print JSON or display a user window. Its user logs
are under LOCALAPPDATA\Unlatched\Status. Prepare-StatusTask.ps1 creates only
preview XML for an interactive, least-privilege logon task delayed PT3M. It
does not register or start it. Effective registered defaults can be omitted
from XML; review effective SID, run level, enabled state and exact action.
The window reports earlier boot proof and sampled health, not current MMA rate.

Read RECOVERY.md before any hardware test. Do not change AMD/iGPU, MUX/UEFI,
ACLs or trust to make an unexpected task/payload pass. Two normal boots/renewals, first-boot performance, ordinary display-timeout
monitoring and regular enabled-session manual refill passed. Retry/exhaustion,
disabled recovery/re-enrollment and full shutdown/full-boot remain untested
and are waived as publication requirements, not operational safety guards.
See PUBLICATION-READINESS.md and PREPUBLICATION-STEPS.md for release scope.
