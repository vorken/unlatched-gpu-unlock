# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Offline native tests. Does not load a driver, enumerate or access a GPU.

The provider suites link the production filter driver, PnP DMA owner, in-kernel
HAL and transaction provider together with the unmodified unlock engine. The
txn-engine suite runs that engine on the simulated GA104 (backend_sim.c) with
every DMA buffer owned by the PnP owner.
"""
from pathlib import Path
import argparse
import subprocess
import test_observer_decode
import test_readiness_decode
import test_mse_decode
import test_reset_probe_decode
import test_cold_entry_decode
import test_startup_decode
import test_unlock_decode
import test_handoff_decode
import test_teardown_decode
import test_marker_padding
import test_marker_io

p = argparse.ArgumentParser()
p.add_argument('--cc', required=True)
p.add_argument('--out', required=True)
p.add_argument('--suite', action='append', help='Run selected native suites while developing')
a = p.parse_args()
here = Path(__file__).resolve().parent
windows = here.parent.parent
driver = windows / 'driver'
engine = windows.parent / 'kernel' / 'gpu_unlock'
out = Path(a.out).resolve()
out.mkdir(parents=True, exist_ok=True)

engine_sources = [engine / name for name in (
    'unlock_610.c', 'prep_610.c', 'layout_610.c', 'vbios_610.c', 'gfw_eval.c')]
model = [here / 'fake_wdf.c', here / 'fake_os.c', driver / 'dma_owner.c']
owner = [driver / 'pnp_dma.c']
target = driver / 'pnp_target.c'
provider = [driver / name for name in (
    'pnp_driver.c', 'pnp_txn.c', 'pnp_cold.c', 'pnp_hal.c', 'pnp_pci_state.c',
    'pnp_os_common.c', 'pnp_registry.c', 'pnp_target.c', 'pnp_handoff.c')]
flags = [a.cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-multichar',
         '-D__KERNEL__',
         '-I' + str(here), '-I' + str(windows / 'include'), '-I' + str(windows), '-I' + str(engine)]
suites = (
    ('pnp-chip', [here / 'test_pnp_chip.c']),
    # Four slots: the owner suites prove that exhaustion never evicts a mapping.
    ('dma-owner', ['-DGU_DMA_OWNER_SLOTS=4', here / 'test_dma_owner.c', driver / 'dma_owner.c']),
    # The owner suite is built like the unlock image: three DMA enablers per
    # device, so every way to ask for a buffer is exercised.
    ('pnp-dma-callbacks', ['-DGU_RETIRED_TRANSACTION_TESTS', '-DGU_UNLOCK_BUILD', '-DGU_DMA_OWNER_SLOTS=4',
                           here / 'test_pnp_dma.c', here / 'fake_wdf.c',
                           driver / 'pnp_dma.c', driver / 'dma_owner.c', target]),
    ('pnp-driver-integration', ['-DGU_RETIRED_TRANSACTION_TESTS', '-DGU_DMA_OWNER_SLOTS=4', here / 'test_pnp_integration.c',
                                here / 'stub_assets.c', *model, *owner, *provider, *engine_sources]),
    # The engine itself needs eight mappings for the built-in synthetic image.
    ('txn-engine', ['-DGU_RETIRED_TRANSACTION_TESTS', '-DGU_DMA_OWNER_SLOTS=64', here / 'test_txn_engine.c', *model, *owner, *provider,
                    *engine_sources, windows / 'assets_builtin.c', windows / 'backend_sim.c']),
    # Real 610.43.03 .fwimage geometry, synthetic bytes, production capacity.
    ('txn-engine-large', ['-DGU_RETIRED_TRANSACTION_TESTS', '-DGU_LARGE_FIRMWARE', '-DGU_SIM_GSP_IMAGE_SIZE=84226048u',
                          here / 'test_txn_engine.c', *model, *owner, *provider,
                          *engine_sources, windows / 'assets_builtin.c', windows / 'backend_sim.c']),
    # Mode 4, the single unlock attempt: the real engine inside the cold span,
    # with the configuration-space restore checked against the device model.
    ('unlock-attempt', ['-DGU_UNLOCK_BUILD', '-DGU_UNLOCK_TESTS', '-DGU_DMA_OWNER_SLOTS=64',
                        here / 'test_unlock_attempt.c', *model, *owner, *provider,
                        *engine_sources, windows / 'assets_builtin.c', windows / 'backend_sim.c']),
    ('unlock-attempt-large', ['-DGU_UNLOCK_BUILD', '-DGU_UNLOCK_TESTS', '-DGU_LARGE_FIRMWARE', '-DGU_SIM_GSP_IMAGE_SIZE=84226048u',
                              here / 'test_unlock_attempt.c', *model, *owner, *provider,
                              *engine_sources, windows / 'assets_builtin.c', windows / 'backend_sim.c']),
    ('observer-only', ['-DGU_OBSERVER_ONLY', here / 'test_observer.c', here / 'fake_wdf.c',
                       here / 'fake_os.c', here / 'stub_assets.c', target,
                       *[driver / name for name in ('observer_driver.c', 'pnp_observer.c',
                                                   'pnp_registry.c', 'pnp_os_common.c')]]),
    ('readiness-only', ['-DGU_READINESS_ONLY', here / 'test_readiness.c', here / 'fake_wdf.c',
                       here / 'fake_os.c', here / 'stub_assets.c', target, engine / 'gfw_eval.c',
                       *[driver / name for name in ('readiness_driver.c', 'pnp_readiness.c',
                                                   'pnp_registry.c', 'pnp_os_common.c')]]),
    ('mse-only', ['-DGU_READINESS_ONLY', '-DGU_MSE_ONLY', here / 'test_mse.c', here / 'fake_wdf.c',
                  here / 'fake_os.c', here / 'stub_assets.c', target, engine / 'gfw_eval.c',
                  *[driver / name for name in ('mse_driver.c', 'pnp_mse.c',
                                              'pnp_registry.c', 'pnp_os_common.c')]]),
    ('cold-entry', ['-DGU_READINESS_ONLY', '-DGU_MSE_ONLY', here / 'test_cold_entry.c',
                    here / 'stub_assets.c', *model, *owner, *provider, engine / 'gfw_eval.c']),
    ('reset-probe', ['-DGU_READINESS_ONLY', '-DGU_MSE_ONLY', '-DGU_RESET_PROBE_ONLY',
                  here / 'test_reset_probe.c', here / 'fake_wdf.c', here / 'fake_os.c',
                  here / 'stub_assets.c', target, engine / 'gfw_eval.c',
                  *[driver / name for name in ('reset_probe_driver.c', 'pnp_reset_probe.c',
                                              'pnp_registry.c', 'pnp_os_common.c')]]),
)
for name, files in suites:
    if a.suite and name not in a.suite:
        continue
    exe = out / (name + '.exe')
    command = [*flags, *map(str, files), '-o', str(exe)]
    subprocess.run(command, check=True)
    result = subprocess.run([str(exe)], text=True, capture_output=True, cwd=out)
    (out / (name + '.log')).write_text(result.stdout + result.stderr)
    print(result.stdout, end='')
    print(result.stderr, end='')
    result.check_returncode()
for mode in ((5,6,7) if not a.suite or 'reset-probe' in a.suite else ()):
    result = subprocess.run([str(out / 'reset-probe.exe'),str(mode)], text=True, capture_output=True, cwd=out)
    (out / f'reset-fatal-{mode}.log').write_text(result.stdout + result.stderr)
    print(result.stdout, end=''); print(result.stderr, end=''); result.check_returncode()

if not a.suite or 'reset-probe' in a.suite:
    test_reset_probe_decode.run(windows, out)

if not a.suite or 'cold-entry' in a.suite:
    test_cold_entry_decode.run(windows, out)
    test_startup_decode.run(windows, out)

if not a.suite or 'unlock-attempt' in a.suite:
    test_unlock_decode.run(windows, out)
    test_handoff_decode.run(windows, out)
    test_teardown_decode.run(windows, out)
    test_marker_padding.run(flags, driver, out)
    test_marker_io.run(a.cc, driver, out)

if a.suite:
    raise SystemExit(0)

test_observer_decode.run(windows, out)
test_readiness_decode.run(windows, out)
test_mse_decode.run(windows, out)
