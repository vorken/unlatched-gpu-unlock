<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: r5 reviewfix1 private release preparation. -->
# r5 reviewfix1 boot policy

Native version: 0.10.8.0. Persistent/monitor revision: 5. State schema: 2.
Policy 4 uses a 64-byte checksummed registry journal with a maximum of five
eligible GPU attempt boots in one session. It replaces r3's clean-shutdown
ticket gate for this mode; historical r3 ShutdownTime results are not r5 proof.

DriverEntry reads the session without file I/O or a mandatory hive flush. It
can admit the next attempt only early in a different full boot. The original
cold Fill rechecks identity/session, spends one journal entry, writes Mode=0,
flushes the registry and reads the state back before MSE, MMIO or DMA begins.
Automatic policy 4 has no marker-only or AcceptReplayRisk escape. Same-boot
reload and a sixth unconfirmed attempt refuse GPU access.

Five means the first eligible attempt plus four retries, not five retries.
A crash before the Fill has not spent a GPU attempt and is outside that count.
The bank does not bound the number of OS boots which never reach the Fill.
The on-disk bank has no short wall-clock expiry; entry still checks boot
identity, arm time, runtime and the enrollment gate. Tests model these limits;
two normal durable hardware attempts/renewals passed; exhaustion and login-
restart retry sequences remain untested and explicitly waived for publication.

The SYSTEM monitor waits within its bounded startup window for a slow Fill.
It requires paired current-attempt startup/engine/MSI records and healthy
NVIDIA for at least 60 healthy seconds and boot uptime of at least three
minutes. It saves
the accepted proof before replacing the future bank. Explicit failure,
matching release, unhealthy NVIDIA, image changes or exhaustion disable.
A healthy but unconfirmed boot with retries left retains the bank; it does
not invent an acknowledgement. Historical success is labeled historical.

After acknowledgement, a fixed accepted proof anchor permits later idle
D0/D3 diagnostic overflow. Changed identity, records, a matching teardown,
unhealthy NVIDIA or changed signed image still cancel. r5 reviewfix1 also
rejects matching release in either registry alias before creating/saving the
anchor, including release appearing while evidence is copied.

GpuUnlock-0.10.8-ReplenishBudget is a protected SYSTEM task with no triggers.
Only an explicit manual Run replenishes. It checks the protected invocation,
reviewed signed installation, exact INF/firmware, full-boot policy, uptime and
NVIDIA health. It prepares five future attempts and enables the exact startup
monitor, without unlocking now, launching a task or rebooting. It can resume
a disabled retained enrollment. ResetBoot stops both workers, forces the
gates inert again and archives the protected evidence before unregistering.

The unlock persists only while the GPU remains powered. Disarm, removal,
display flicker or a status window cannot establish stock performance or
present tensor rate. r3 MMA showed retention across one reported display
timeout; actual sleep, hibernate and D3cold remain outside that result.
The viewer reports acknowledgement plus sampled health, never a new rate test.

Two consecutive exact r5 normal boots/renewals are supported by hardware
evidence; the complete MMA/UltraBERT comparison belongs to the first boot.
Later display-timeout MMA retained unlocked ratios and a healthy monitor;
regular enabled-session manual refill also passed. Retry/exhaustion/fallback,
disabled recovery/re-enrollment and full shutdown/full-boot remain untested.
Those hardware cases were explicitly waived only as source-publication
requirements. Native policy and recovery guards remain intact. See
PUBLICATION-READINESS.md and PREPUBLICATION-STEPS.md for the release scope.
