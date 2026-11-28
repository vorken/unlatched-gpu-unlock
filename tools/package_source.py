# Modified for Unlatched, 2026-11-28: distinguish source readiness from complete hardware validation.
# SPDX-License-Identifier: GPL-2.0-only
"""Create a checked source archive. Never include local build or audit output."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile

from check_publication import scan, source_files

ROOT = Path(__file__).resolve().parents[1]


def package(output):
    report = scan(ROOT)
    if not report['source_checks_passed']:
        raise ValueError('Source publication scan failed; run tools/check_publication.py')
    if output.exists():
        raise FileExistsError('Refuse to replace an existing archive')
    files = list(source_files(ROOT))
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, 'x', zipfile.ZIP_DEFLATED) as archive:
        for path in files:
            archive.write(path, 'unlatched-gpu-unlock-' + (ROOT / 'VERSION').read_text().strip() + '/' + path.relative_to(ROOT).as_posix())
    with zipfile.ZipFile(output) as archive:
        assert archive.testzip() is None
        assert len(archive.namelist()) == len(files)
        for path, name in zip(files, archive.namelist()):
            assert archive.read(name) == path.read_bytes()
    return {'source_files': len(files), 'sha256': hashlib.sha256(output.read_bytes()).hexdigest(),
            'signed': False, 'published': False, 'hardware_release_ready': False,
            'source_publication_ready': report['publication_ready'],
            'all_hardware_tests_passed': all(value is True for value in json.loads((ROOT / 'RELEASE-GATE.json').read_text())['hardware_tests'].values())}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(package(args.output.resolve()), indent=2))
