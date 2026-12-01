# Modified for Unlatched, 2026-11-30: separate UEFI source gate and LF/CRLF-only source JSON evidence checks.
# Modified for Unlatched, 2026-11-28: four operator-authorized publication-only waivers; native gates unchanged.
# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Read-only content scan and publication gate; use --require-release-ready
for a strict release check rather than source-content checks alone.

Reports file names/line numbers, never the contents of suspected secrets.
Only seven exact small driver-record test fixtures are allowlisted.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

SKIP = {'run', 'build', 'audit', '.git', '__pycache__', '.pytest_cache', 'verification', 'payload'}
SOURCE_SUFFIXES = {'.c', '.h', '.py', '.ps1', '.inf', '.cs'}
GENERATED_LOCAL_PATHS = {'uefi/source/observer/bios_fingerprints.h', 'uefi/MANIFEST.json'}
UEFI_SOFTWARE_CHECKS = frozenset({'two_efi_build_and_pe_checks', 'current_native_host_models',
    'asan_and_14_behavioral_mutants', 'controller_75_cases_each_ps51_ps7',
    'private_profile_native_byte_reproduction', 'local_bios_generator_reproduces_all_three_exact_arrays',
    'source_privacy_and_license_scan'})
BIN_FIXTURES = {
    'windows/tests/dma_lifecycle/fixtures/cold-engine-0104.bin':
        (104, '14d4b6d96ef73250985ea542802520dc3ec438a0a031dc82c30fdfa2a29a01ab'),
    'windows/tests/dma_lifecycle/fixtures/unlock-allocation-failed-0104.bin':
        (5068, 'ca1e23c2942b7b21c8ba4628f184b72b5dda3e8c9dbb1564bc3d39e9a99317b9'),
}
BIN_FIXTURES.update({'tests/operator/fixtures/r3-handoff.bin': (12416, 'fe4cdd42dc6f95d28e21bc19454dfc9ded694202f471d59f39952467d307370b'), 'tests/operator/fixtures/r3-historical-teardown.bin': (4224, '748b1d52eac8855d523a60114e4e12087532ae32186e64e873f3f05234340570'), 'tests/operator/fixtures/r3-startup-accepted.bin': (2176, 'a0699f6f2dcc5632143b139e7e67ba3826a643454ff584a57a0771c447c37dd6'), 'tests/operator/fixtures/r3-startup-overflow.bin': (2176, '59fc5b79b9fe2ee768b6b018572c5dba920be77865414a2648aed8786ead8121'), 'tests/operator/fixtures/r3-unlock.bin': (5068, '18e65f492092d5ec39ead81c6cadfef48188a288b4e95fa924667cecafd81cf1')})

FORBIDDEN = {'.exe', '.sys', '.dll', '.cat', '.pdb', '.obj', '.o', '.lib', '.a', '.cer', '.pfx', '.p12', '.pvk', '.key', '.pem', '.snk', '.rom', '.run', '.zip', '.7z', '.rar', '.xz', '.zst', '.gz', '.tar', '.dmp', '.etl', '.pyd', '.exp', '.ilk'}
TAG = re.compile(r'^\s*(?:(?:/\*|//|\*|#|;|<!--)\s*)?SPDX-License-Identifier:\s*([^*<>\r\n]+)')



WAIVABLE_HARDWARE_TESTS = frozenset({'unexpected_restart_fallback', 'five_attempt_budget',
                                      'recovery_and_reenrollment', 'shutdown_timestamp_behavior'})

def checked_publication_waivers(gate):
    """Release metadata only. Never marks an untested hardware case passed."""
    value = gate.get('publication_waivers', {})
    if not isinstance(value, dict):
        return set(), ['publication_waivers must be an object']
    waived, errors = set(), []
    for name, item in value.items():
        if (name not in WAIVABLE_HARDWARE_TESTS or not isinstance(item, dict)
                or item.get('status') != 'waived_untested'
                or item.get('operator_authorized') is not True
                or item.get('scope') != 'publication_only'
                or item.get('not_tested') is not True
                or not isinstance(item.get('reason'), str) or not item['reason'].strip()
                or not isinstance(item.get('recorded_on'), str)
                or not re.fullmatch(r'\d{4}-\d{2}-\d{2}', item['recorded_on'])):
            errors.append('Invalid or non-allowlisted publication waiver: ' + str(name))
        else:
            waived.add(name)
    return waived, errors


def source_files(tree):
    for path in sorted(tree.rglob('*')):
        if (path.is_file() and path.relative_to(tree).as_posix() not in GENERATED_LOCAL_PATHS
                and not any(part in SKIP for part in path.relative_to(tree).parts)):
            yield path


def json_evidence_matches(path, expected):
    """Bind source JSON across Git LF/CRLF checkout conversions only.

    Firmware, binaries and native proof bytes never use this helper.
    No JSON reserialization or other whitespace/content normalization occurs.
    """
    if path.suffix.lower() != '.json':
        return False
    data = path.read_bytes()
    lf = data.replace(b'\r\n', b'\n')
    return expected in {hashlib.sha256(value).hexdigest()
                        for value in (data, lf, lf.replace(b'\n', b'\r\n'))}


def scan(tree):
    result = {'tree': str(tree.resolve()), 'missing_spdx': [], 'unreviewed_license_expression': [],
              'local_workspace_paths': [], 'fixed_gpu_instance': [], 'signer_configuration': [],
              'gpu_uuid': [], 'suspected_secret_locations': [], 'unexpected_binary': [], 'unresolved_placeholders': []}
    for path in source_files(tree):
        if not path.is_file():
            continue
        relative = path.relative_to(tree)
        if any(part in SKIP for part in relative.parts):
            continue
        name = relative.as_posix()
        data = path.read_bytes()
        if path.suffix.lower() == '.bin':
            if BIN_FIXTURES.get(name) != (len(data), hashlib.sha256(data).hexdigest()):
                result['unexpected_binary'].append(name)
            continue
        if path.suffix.lower() in FORBIDDEN or data.startswith(b'MZ'):
            result['unexpected_binary'].append(name)
            continue
        if b'\0' in data:
            result['unexpected_binary'].append(name)
            continue
        text = data.decode('utf-8-sig', 'replace')
        lines = text.splitlines()
        if path.suffix.lower() in SOURCE_SUFFIXES:
            tags = [m.group(1).strip() for line in lines[:80] if (m := TAG.match(line))]
            if not tags:
                result['missing_spdx'].append(name)
            elif any(tag not in {'GPL-2.0-only', 'MIT'} and not (name.startswith('uefi/') and tag == 'BSD-2-Clause-Patent') for tag in tags):
                result['unreviewed_license_expression'].append(name)
        for number, line in enumerate(lines, 1):
            location = {'file': name, 'line': number}
            if re.search(r'(?:E:[\\/]ChatGPT_Projects|D:[\\/]Skills|C:[\\/]Users[\\/](?!<)[^\\/\s]+)', line, re.I):
                result['local_workspace_paths'].append(location)
            if re.search(r'PCI\\VEN_10DE&DEV_249C.*?\\4&[0-9A-F]{8}&[0-9A-F]&[0-9A-F]{4}', line, re.I):
                result['fixed_gpu_instance'].append(location)
            if re.search(r'GPU-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', line, re.I):
                result['gpu_uuid'].append(location)
            if re.search(r"^\s*(?:\[string\])?\$(?:thumb|CertificateThumbprint|SignerThumbprint)\s*=\s*'[0-9a-f]{40}'", line, re.I):
                result['signer_configuration'].append(location)
            if re.search(r'-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----|\bgh[pousr]_[A-Za-z0-9]{25,}|github_pat_[A-Za-z0-9_]{40,}|\bAKIA[A-Z0-9]{16}\b', line):
                result['suspected_secret_locations'].append(location)
            if re.search(r'<(?:maintainer name|repository URL|your name)>', line, re.I):
                result['unresolved_placeholders'].append(location)
    result['source_checks_passed'] = not any(value for key, value in result.items() if key != 'tree')
    try:
        gate = json.loads((tree / 'RELEASE-GATE.json').read_text())
        required = ('multiple_normal_boots', 'unexpected_restart_fallback',
                    'shutdown_timestamp_behavior', 'recovery_and_reenrollment',
                    'system_task_and_acl_deployment','five_attempt_budget','manual_replenishment','idle_post_ack_monitor','interactive_login_status')
        waived, waiver_errors = checked_publication_waivers(gate)
        result['publication_waivers_valid'] = not waiver_errors
        result['waived_untested_hardware_tests'] = sorted(waived)
        result['publication_waiver_errors'] = waiver_errors
        result['required_hardware_tests_remaining'] = [name for name in required if name not in waived and gate.get('hardware_tests', {}).get(name) is not True]
        evidence = gate.get('sanitized_evidence', [])
        checked = bool(evidence)
        for entry in evidence:
            path = (tree / entry['path']).resolve()
            if not path.is_relative_to((tree / 'docs/evidence').resolve()) or not path.is_file():
                checked = False
                break
            if not json_evidence_matches(path, entry['sha256']):
                checked = False
                break
        ready = (gate.get('publication_allowed') is True and gate.get('final_review_passed') is True
                 and not waiver_errors
                 and all(gate.get('hardware_tests', {}).get(name) is True for name in required if name not in waived)
                 and checked)
    except (OSError, ValueError, TypeError, KeyError):
        ready = False
    if (tree / 'uefi').exists():
        try:
            uefi = json.loads((tree / 'uefi/RELEASE-GATE.json').read_text())
            bound = bool(uefi.get('sanitized_evidence'))
            for entry in uefi.get('sanitized_evidence', []):
                path = (tree / entry['path']).resolve()
                if (not path.is_relative_to((tree / 'uefi/docs/evidence').resolve()) or not path.is_file()
                        or not json_evidence_matches(path, entry['sha256'])):
                    bound = False
            result['uefi_source_review_passed'] = (
                uefi.get('scope') == 'experimental_source_reference'
                and uefi.get('final_source_review_passed') is True
                and uefi.get('synthetic_storage_profile') is True
                and uefi.get('public_deployment_enabled') is False
                and uefi.get('windows_publication_waivers_reused') is False
                and bound and bool(uefi.get('software_checks'))
                and all(uefi['software_checks'].get(name) is True for name in UEFI_SOFTWARE_CHECKS)
                and all(v is True for v in uefi['software_checks'].values()))
        except (OSError, ValueError, TypeError, KeyError):
            result['uefi_source_review_passed'] = False
        ready = ready and result['uefi_source_review_passed']
    result['publication_ready'] = result['source_checks_passed'] and ready
    result['publication_hold'] = None if result['publication_ready'] else 'Source publication requirements, valid waiver metadata, evidence or final approval are incomplete'
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path, nargs='?', default=Path(__file__).resolve().parents[1])
    parser.add_argument('--json', type=Path)
    parser.add_argument('--require-release-ready', action='store_true')
    args = parser.parse_args()
    report = scan(args.tree)
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({key: len(value) if isinstance(value, list) else value for key, value in report.items()}, indent=2))
    sys.exit(0 if report['source_checks_passed'] and (not args.require_release_ready or report['publication_ready']) else 1)
