# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved GPTD v1 release-time diagnostic; no device or registry access."""
import argparse
import json
import struct
from datetime import datetime, timedelta, timezone
from pathlib import Path
from decode_pci_handoff import msi_fields

FIELDS = ('magic version bytes attempt_lo attempt_hi reason read_status read_bytes image_valid expected_identity '
          'observed_identity command msi_offset msi_control flags time_lo time_hi boot_lo boot_hi clock_lo clock_hi '
          'unavailable requested_bytes owner_resets owner_reset_failures '
          'reserved0 reserved1 reserved2 reserved3 reserved4 reserved5 reserved6').split()
BYTES = 4224
UNAVAILABLE = ('none', 'bus_unavailable', 'invalid_request_size', 'inexact_read', 'identity_changed', 'header_changed')


def decode(data):
    if len(data) != BYTES:
        raise ValueError('PCI teardown record must be exactly 4224 bytes')
    s = dict(zip(FIELDS, struct.unpack_from('<32I', data)))
    if (s['magic'], s['version'], s['bytes'], s['reason']) != (0x44545047, 1, BYTES, 1):
        raise ValueError('Unsupported PCI teardown ABI/reason')
    if not s['attempt_lo'] | s['attempt_hi'] or any(s['reserved' + str(i)] for i in range(7)):
        raise ValueError('Invalid identity/reserved fields')
    if s['image_valid'] not in (0, 1) or s['unavailable'] >= len(UNAVAILABLE) or s['flags'] & ~0x7f or not s['flags'] & 1:
        raise ValueError('Invalid teardown state')
    if s['requested_bytes'] not in (256, 4096) and s['unavailable'] != 2:
        raise ValueError('Invalid requested image size')
    if bool(s['image_valid']) != (s['read_status'] == 0 and s['unavailable'] == 0):
        raise ValueError('Inconsistent read status/image availability')
    if not s['image_valid'] and (not s['read_status'] or not s['unavailable'] or
                                 s['command'] != 0xffffffff or s['msi_control'] != 0xffffffff or s['flags'] & 64):
        raise ValueError('Unavailable image claims hardware fields')
    image = data[128:]
    identity = struct.unpack_from('<I', image)[0]
    if s['expected_identity'] != 0x249c10de or (s['read_bytes'] >= 4 and identity != s['observed_identity']):
        raise ValueError('Inconsistent device identity')
    if s['image_valid']:
        if s['read_bytes'] != s['requested_bytes'] or not s['flags'] & 16 or identity != s['expected_identity']:
            raise ValueError('Unvalidated configuration image')
        if struct.unpack_from('<I', image, 12)[0] & 0x007f0000 or struct.unpack_from('<H', image, 4)[0] != s['command']:
            raise ValueError('Inconsistent header/Command')
    s['msi'] = msi_fields(image, s['msi_offset']) if s['image_valid'] and s['msi_offset'] else None
    if bool(s['flags'] & 64) != (s['msi'] is not None):
        raise ValueError('Inconsistent sampled MSI header')
    if s['msi'] is not None and s['msi']['control'] != s['msi_control']:
        raise ValueError('MSI control contradicts image')
    if s['msi'] is None and s['msi_control'] != 0xffffffff:
        raise ValueError('MSI control without a sampled MSI header')
    s['attempt_id'] = f"{s['attempt_hi']:08x}{s['attempt_lo']:08x}"
    s['read_status_hex'] = f"0x{s['read_status']:08x}"
    s['unavailable_reason'] = UNAVAILABLE[s['unavailable']]
    s['phase'] = 'release_hardware_after_owner_cleanup'
    s['image_available'] = bool(s['image_valid'])
    s['command_hex'] = f"0x{s['command']:04x}" if s['image_valid'] else None
    s['image_hex'] = image[:s['requested_bytes']].hex() if s['image_valid'] else None
    s['raw_read_hex_unvalidated'] = image[:min(s['read_bytes'], len(image))].hex()
    for prefix in ('time', 'boot'):
        value = s[prefix + '_lo'] | s[prefix + '_hi'] << 32
        try:
            s[prefix + '_utc'] = (datetime(1601, 1, 1, tzinfo=timezone.utc) + timedelta(microseconds=value // 10)).isoformat()
        except OverflowError as error:
            raise ValueError('Invalid teardown timestamp') from error
    s['boot_time_is_estimate'] = True
    s['nvidia_start_verified'] = False
    s['failure_cause_proven'] = False
    s['scope'] = ('Release-time bus configuration diagnostic only. May reflect normal interrupt teardown or power-down; '
                  'does not identify the NVIDIA failure cause or replace the pre-NVIDIA GULK/GPHF images.')
    return s


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('record', type=Path)
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args()
    try:
        result = decode(args.record.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print(f"PCI teardown {result['attempt_id']}: available={result['image_available']}; {result['read_status_hex']}; {result['unavailable_reason']}")
        print(result['scope'])


if __name__ == '__main__':
    main()
