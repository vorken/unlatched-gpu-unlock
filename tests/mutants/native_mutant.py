# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import subprocess
import sys
from pathlib import Path

AUDIT = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[2]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--cc',type=Path,required=True)
parser.add_argument('--out',type=Path,required=True)
for option in ('auto-entry','auto-runtime','auto-shutdown','auto-nonone','auto-marker','rewrite-uaf','capture-without-engine','capture-repeated'):
    parser.add_argument('--'+option,action='store_true')
args=parser.parse_args()
SHUTDOWN = '--auto-shutdown' in sys.argv[1:]
NONONE = '--auto-nonone' in sys.argv[1:]
MARKER = '--auto-marker' in sys.argv[1:]
AUTO_ENTRY = '--auto-entry' in sys.argv[1:]
AUTO_RUNTIME = '--auto-runtime' in sys.argv[1:]
REWRITE = '--rewrite-uaf' in sys.argv[1:]
WITHOUT_ENGINE = '--capture-without-engine' in sys.argv[1:]
REPEATED = '--capture-repeated' in sys.argv[1:]
OUT = ROOT / ('build/auto-entry-mutant' if AUTO_ENTRY else 'build/auto-runtime-mutant' if AUTO_RUNTIME else 'build/capture-without-engine-mutant' if WITHOUT_ENGINE else 'build/capture-repeated-mutant' if REPEATED else
              'build/rewrite-uaf-mutant' if REWRITE else 'build/msi-repair-disabled-mutant')
DRIVER = ROOT / 'windows/driver'
HERE = ROOT / 'windows/tests/dma_lifecycle'
ENGINE = ROOT / 'kernel/gpu_unlock'
CC = args.cc.resolve()
if SHUTDOWN: OUT=ROOT/'build/auto-shutdown-mutant'
if NONONE: OUT=ROOT/'build/auto-nonone-mutant'
if MARKER: OUT=ROOT/'build/auto-marker-mutant'
OUT=args.out.resolve()/OUT.name
OUT.mkdir(parents=True, exist_ok=True)
target = 'pnp_os_common.c' if AUTO_ENTRY or AUTO_RUNTIME or SHUTDOWN or NONONE or MARKER else 'pnp_txn.c'
source = (DRIVER / target).read_text(encoding='utf-8')
needle = 'status = GuOsUnlockWrite(device, &t->unlock);' if REWRITE else 'status = GuPciMsiRestore(&t->pci);'
if WITHOUT_ENGINE or REPEATED:
    needle = 't->mode == GU_MODE_UNLOCK_ATTEMPT && t->engine_ran && !t->teardown.Magic'
if AUTO_ENTRY: needle = '    /* Automatic arming uses the same mandatory cold-Fill persistence path'
if SHUTDOWN: needle = 'if (status==STATUS_SUCCESS && !(arm<shutdown && shutdown<=boot))'
if NONONE: needle = 'if (status==STATUS_SUCCESS && enabled!=1)'
if MARKER: needle = 'if (!GuAttempt.Durable || GuAttempt.Marker==GU_MARKER_UNREADABLE)'
if AUTO_RUNTIME: needle = 'now-boot<=120ull*10000000ull && '
if source.count(needle) != 1:
    raise SystemExit('Mutant target changed')
mutant = OUT / target
replacement = (needle + '\n\tif (t->pci.handoff) (void)GuPciHandoffWrite(device, &t->pci);' if REWRITE else
               'status = STATUS_SUCCESS; /* mutant: observe-only handoff */')
if WITHOUT_ENGINE:
    replacement = 't->mode == GU_MODE_UNLOCK_ATTEMPT && !t->teardown.Magic'
if REPEATED:
    replacement = 't->mode == GU_MODE_UNLOCK_ATTEMPT && t->engine_ran'
if AUTO_ENTRY: replacement = '    if (mode==GU_MODE_UNLOCK_ATTEMPT && GuAttempt.Policy==GU_UNLOCK_NEXT_BOOT) (void)GuOsAttemptConsume();\n'+needle
if SHUTDOWN: replacement = 'if (0)'
if NONONE: replacement = 'if (status==STATUS_SUCCESS && enabled==0)'
if MARKER: replacement = 'if (!GuAttempt.Durable || (GuAttempt.Marker==GU_MARKER_UNREADABLE && GuAttempt.Policy!=GU_UNLOCK_NEXT_BOOT))'
if AUTO_RUNTIME: replacement = ''
mutant.write_text(source.replace(needle, replacement), encoding='utf-8')
files = [HERE / 'test_unlock_attempt.c', HERE / 'fake_wdf.c', HERE / 'fake_os.c', mutant]
files += [DRIVER / name for name in ('dma_owner.c', 'pnp_dma.c', 'pnp_driver.c', 'pnp_cold.c', 'pnp_hal.c',
                                  'pnp_pci_state.c', 'pnp_os_common.c', 'pnp_registry.c', 'pnp_target.c', 'pnp_handoff.c', 'pnp_txn.c') if name != target]
files += [ENGINE / name for name in ('unlock_610.c', 'prep_610.c', 'layout_610.c', 'vbios_610.c', 'gfw_eval.c')]
files += [ROOT / 'windows/assets_builtin.c', ROOT / 'windows/backend_sim.c']
flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-multichar', '-D__KERNEL__',
         '-DGU_UNLOCK_BUILD', '-DGU_UNLOCK_TESTS', '-DGU_DMA_OWNER_SLOTS=64']
flags += ['-I' + str(path) for path in (DRIVER, HERE, ROOT / 'windows/include', ROOT / 'windows', ENGINE)]
exe = OUT / 'mutant.exe'
build = subprocess.run([str(CC), *flags, *map(str, files), '-o', str(exe)], capture_output=True, text=True)
if build.returncode:
    sys.stdout.write(build.stdout + build.stderr)
    raise SystemExit('Mutant build failed (not a regression result)')
result = subprocess.run([str(exe)], cwd=OUT, capture_output=True, text=True, timeout=30)
text = result.stdout + result.stderr
(OUT / 'result.log').write_text(text, encoding='utf-8')
expected = 'registry copy from released handoff allocation' if REWRITE else 'get32(0x68)'
if AUTO_ENTRY: expected = '!GuOsAttempt()->Consumed && !fake_mode_writes && !fake_marker_reads'
if SHUTDOWN: expected = '!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_marker_reads'
if NONONE: expected = '!cb->EvtDevicePrepareHardware && !fake_mode_writes && !fake_bar0_maps'
if MARKER: expected = 'GuOsAttempt()->Refusal==GU_REFUSAL_REPLAY_UNRULED'
if AUTO_RUNTIME: expected = '!cb->EvtDevicePrepareHardware && !fake_mode_writes'
if WITHOUT_ENGINE: expected = 'fake_teardown_writes==0'
if REPEATED: expected = 'fake_teardown_writes==1 &&'
if result.returncode == 0 or 'Assertion failed' not in text or expected not in text:
    raise SystemExit('MSI repair bypass did not trigger the expected laptop-loss assertion: ' + text[-2000:])
if AUTO_ENTRY or AUTO_RUNTIME or SHUTDOWN or NONONE or MARKER:
    print('PASS: automatic arming guard mutant is rejected')
    raise SystemExit(0)
print('PASS: removing the engine-ran capture guard is rejected' if WITHOUT_ENGINE else
      'PASS: removing the once-per-load capture guard is rejected' if REPEATED else
      'PASS: restoring the unsafe deferred handoff write triggers the released-allocation regression' if REWRITE else
      'PASS: bypassing MSI repair reproduces the laptop-loss regression failure; production repair passes it')
