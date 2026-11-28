# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Build a local unsigned review delivery. Firmware is obtained separately."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import zipfile

ROOT = Path(__file__).resolve().parents[1]
DECODERS = ('decode_startup.py', 'decode_cold_entry.py', 'decode_unlock_attempt.py',
            'decode_pci_handoff.py', 'decode_pci_teardown.py')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def unsigned_image(path):
    b = path.read_bytes()
    offset = struct.unpack_from('<I', b, 0x3c)[0]
    if b[offset:offset + 4] != b'PE\0\0' or struct.unpack_from('<H', b, offset + 24)[0] != 0x20b:
        raise ValueError('Expected a PE32+ driver')
    if struct.unpack_from('<II', b, offset + 24 + 112 + 32) != (0, 0):
        raise ValueError('Review delivery must have an empty PE certificate directory')


def package(build, output):
    if output.exists() or output.with_suffix('.zip').exists():
        raise FileExistsError('Refuse to overwrite a reviewed delivery')
    unsigned_image(build / 'gpuunlock_pnp.sys')
    output.mkdir(parents=True)
    (output / 'package').mkdir()
    for name in ('gpuunlock_pnp.sys', 'gpuunlock_pnp.inf'):
        shutil.copyfile(build / name, output / 'package' / name)
    for source, target in [('windows/unlock_attempt_control.ps1', 'UnlockAttempt-Control.ps1'),
                           ('windows/boot_policy.ps1', 'BootPolicy.ps1'),
                           ('windows/boot_retry.ps1', 'BootRetry.ps1'),
                           ('windows/show_unlock_status.ps1', 'Show-UnlockStatus.ps1'),
                           ('windows/prepare_status_task.ps1', 'Prepare-StatusTask.ps1'),
                           ('firmware/expected-assets.json', 'firmware-manifest.json'),
                           ('docs/RECOVERY.md', 'RECOVERY.md'), ('docs/OPERATIONS.md', 'OPERATIONS.md'),
                           ('docs/BOOT-POLICY-REVIEW.md', 'BOOT-POLICY-REVIEW.md'), ('windows/operator_helpers.ps1', 'Operator-Helpers.ps1'), ('LICENSE', 'LICENSE')]:
        shutil.copyfile(ROOT / source, output / target)
    for name in DECODERS:
        shutil.copyfile(ROOT / 'windows' / name, output / name)
    files = [{'name': p.relative_to(output).as_posix(), 'sha256': sha(p)}
             for p in sorted(output.rglob('*')) if p.is_file()]
    manifest = {'driver_version': '0.10.8.0', 'mode': 4, 'attempts_per_load': 1,
                'arm_freshness_seconds': 300, 'boot_policy_schema': 2, 'persistent_arming_revision': 5, 'monitor_revision':5, 'max_unconfirmed_attempt_boots':5, 'retry_policy':4, 'retry_journal_requires_registry_flush':True,
                'hive_flush_policy': 'none in a load that read Mode=4 except the token itself',
                'token_durability': 'registry flush or write-through marker; the engine refuses without one unless the arm accepts it',
                'configuration_writes': 'cold span Command word plus guarded same-attempt MSI replay after completed reset',
                'files': files, 'signed': False, 'published': False,
                'hardware_release_ready': False, 'firmware_included': False,
                'operator_revision': 'r5-reviewfix1',
                'review_scope': 'Private publication preparation based on 0.10.8 r5 reviewfix1; not the sealed signed hardware-test delivery'}
    (output / 'unsigned-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    with zipfile.ZipFile(output.with_suffix('.zip'), 'x', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(output.rglob('*')):
            if path.is_file():
                archive.write(path, output.name + '/' + path.relative_to(output).as_posix())
    with zipfile.ZipFile(output.with_suffix('.zip')) as archive:
        assert archive.testzip() is None
        for path in output.rglob('*'):
            if path.is_file():
                assert archive.read(output.name + '/' + path.relative_to(output).as_posix()) == path.read_bytes()
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    package(args.build.resolve(), args.output.resolve())
    print('Created unsigned private review delivery; nothing installed, signed or published.')
