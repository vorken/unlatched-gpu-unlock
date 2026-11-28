# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode saved GPHF v1 PCI/MSI handoff evidence; no registry or device access."""
import argparse
import json
import struct
from pathlib import Path

FIELDS = ('magic version bytes attempt_lo attempt_hi snapshot_bytes image_valid admission_status restore_status '
          'outcome calls writes offset length last_write_offset last_write_length last_write_expected '
          'last_write_actual last_write_status reset_read_status final_read_status before_restore_differences '
          'final_differences control_before control_reset control_final time_lo time_hi '
          'reserved0 reserved1 reserved2 reserved3').split()
BYTES = 12416
OUTCOMES = ('not_applicable', 'pending', 'unchanged', 'restored', 'failed')


def msi_fields(image, offset):
    """Decode only a bounded MSI capability at a supplied saved offset."""
    if not 0x40 <= offset <= 0xfc or offset & 3 or offset + 4 > len(image) or image[offset] != 5:
        return None
    control = struct.unpack_from('<H', image, offset + 2)[0]
    length = (24 if control & 0x100 else 16) if control & 0x80 else (20 if control & 0x100 else 12)
    result = {'offset': f'0x{offset:03x}', 'control': control, 'control_hex': f'0x{control:04x}',
              'enabled': bool(control & 1), 'address_64_bit': bool(control & 0x80),
              'layout_valid': offset + length <= min(len(image), 256)}
    if result['layout_valid']:
        low = struct.unpack_from('<I', image, offset + 4)[0]
        high = struct.unpack_from('<I', image, offset + 8)[0] if control & 0x80 else 0
        data = struct.unpack_from('<H', image, offset + (12 if control & 0x80 else 8))[0]
        result.update(address_low_hex=f'0x{low:08x}', address_high_hex=f'0x{high:08x}', data_hex=f'0x{data:04x}')
    return result


def decode(data):
    if len(data) != BYTES:
        raise ValueError('PCI handoff record must be exactly 12416 bytes')
    s = dict(zip(FIELDS, struct.unpack_from('<32I', data)))
    if (s['magic'], s['version'], s['bytes']) != (0x46485047, 1, BYTES):
        raise ValueError('Unsupported PCI handoff ABI')
    if any(s['reserved' + str(i)] for i in range(4)):
        raise ValueError('Nonzero reserved field')
    if s['snapshot_bytes'] not in (256, 4096) or s['image_valid'] & ~7 or not s['image_valid'] & 1:
        raise ValueError('Invalid PCI image dimensions/validity')
    if not (s['attempt_lo'] | s['attempt_hi']) or s['outcome'] >= len(OUTCOMES):
        raise ValueError('Invalid attempt/outcome')
    if bool(s['image_valid'] & 2) != (s['reset_read_status'] == 0):
        raise ValueError('Inconsistent reset image status')
    if bool(s['image_valid'] & 4) != (s['final_read_status'] == 0):
        raise ValueError('Inconsistent final image status')
    if s['outcome'] == 0 and (s['offset'] or s['length'] or s['writes'] or s['restore_status'] or s['admission_status']):
        raise ValueError('Invalid not-applicable state')
    if s['outcome'] == 1 and (s['writes'] or s['calls'] or s['restore_status'] != 0x103 or s['admission_status']):
        raise ValueError('Invalid pending state')
    if s['outcome'] in (2, 3) and (not s['calls'] or s['restore_status'] or s['admission_status']):
        raise ValueError('Success without successful restore/admission')
    if s['outcome'] == 2 and s['writes']:
        raise ValueError('Unchanged state has writes')
    if s['outcome'] == 3 and (not s['writes'] or not s['image_valid'] & 2):
        raise ValueError('Restored state without writes/reset evidence')
    if s['outcome'] == 4 and not s['restore_status']:
        raise ValueError('Failure without failure status')
    if s['writes'] and (not s['calls'] or s['last_write_length'] not in (2, 4)):
        raise ValueError('Invalid write telemetry')
    if s['writes'] > s['calls'] * 6:
        raise ValueError('Impossible MSI write count')
    if s['writes'] and s['last_write_length'] == 2 and s['last_write_expected'] > 0xffff:
        raise ValueError('Word write value exceeds width')
    if s['writes'] and s['last_write_status'] == 0 and s['last_write_actual'] != s['last_write_expected']:
        raise ValueError('Successful write contradicts exact readback')
    s['attempt_id'] = f"{s['attempt_hi']:08x}{s['attempt_lo']:08x}"
    s['outcome_name'] = OUTCOMES[s['outcome']]
    for field in ('admission_status', 'restore_status', 'last_write_status', 'reset_read_status', 'final_read_status'):
        s[field + '_hex'] = f'0x{s[field]:08x}'
    images = {name: data[128 + i * 4096:128 + (i + 1) * 4096]
              for i, name in enumerate(('before', 'reset', 'final'))}
    s['images'] = {name: {'valid': bool(s['image_valid'] & bit),
                          'hex': images[name][:s['snapshot_bytes']].hex() if s['image_valid'] & bit else None}
                   for name, bit in (('before', 1), ('reset', 2), ('final', 4))}
    s['msi_fields_match_before'] = None
    s['differences'] = None
    s['command_before'] = struct.unpack_from('<H', images['before'], 4)[0]
    s['command_final'] = None
    if s['image_valid'] & 4:
        s['command_final'] = struct.unpack_from('<H', images['final'], 4)[0]
        rows = []
        for at in range(0, s['snapshot_bytes'], 4):
            before, after = struct.unpack_from('<I', images['before'], at)[0], struct.unpack_from('<I', images['final'], at)[0]
            if at != 4 and before != after:
                rows.append({'offset': f'0x{at:03x}', 'before': f'0x{before:08x}', 'after': f'0x{after:08x}'})
        if len(rows) != s['final_differences']:
            raise ValueError('Final difference count contradicts full images')
        s['differences'] = rows
    if s['admission_status'] == 0 and s['offset']:
        at = s['offset']
        if at < 0x40 or at & 3 or s['length'] not in (12, 16, 20, 24) or at + s['length'] > 256:
            raise ValueError('Invalid admitted MSI layout')
        before = images['before']
        control = struct.unpack_from('<H', before, at + 2)[0]
        length = (24 if control & 0x100 else 16) if control & 0x80 else (20 if control & 0x100 else 12)
        if before[at] != 5 or not control & 1 or length != s['length'] or control != s['control_before']:
            raise ValueError('MSI plan differs from before image')
        if s['writes']:
            payloads = {at + 2: 2, at + 4: 4, at + (12 if control & 0x80 else 8): 2}
            if control & 0x80:
                payloads[at + 8] = 4
            if control & 0x100:
                payloads[at + (16 if control & 0x80 else 12)] = 4
            if payloads.get(s['last_write_offset']) != s['last_write_length']:
                raise ValueError('Write telemetry outside the allowed MSI fields')
            if s['outcome'] == 3 and (s['last_write_status'] or s['last_write_offset'] != at + 2 or
                                      s['last_write_length'] != 2 or s['last_write_expected'] != control):
                raise ValueError('Successful replay did not end with verified saved control')
        if s['image_valid'] & 2 and struct.unpack_from('<H', images['reset'], at + 2)[0] != s['control_reset']:
            raise ValueError('Reset control differs from reset image')
        if s['image_valid'] & 4:
            if struct.unpack_from('<H', images['final'], at + 2)[0] != s['control_final']:
                raise ValueError('Final control differs from final image')
            compared = length - (4 if control & 0x100 else 0)  # pending bits are volatile, never restored
            s['msi_fields_match_before'] = images['before'][at:at + compared] == images['final'][at:at + compared]
            if s['outcome'] in (2, 3) and not s['msi_fields_match_before']:
                raise ValueError('Successful MSI outcome contradicts final image')
    if s['outcome'] in (1, 2, 3) and not s['offset']:
        raise ValueError('MSI outcome without a plan')
    s['msi_handoff_verified_in_record'] = s['outcome'] in (2, 3) and s['msi_fields_match_before'] is True
    s['msi_images'] = {name: msi_fields(images[name], s['offset']) if s['image_valid'] & bit and s['offset'] else None
                       for name, bit in (('before', 1), ('reset', 2), ('final', 4))}
    s['nvidia_start_verified'] = False
    s['rate_cap_removed_verified'] = False
    s['scope'] = 'Same-attempt pre-NVIDIA MSI replay and PCI observations. Engine result, NVIDIA health, boot provenance and performance are separate evidence.'
    return s


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('record', type=Path)
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args()
    try:
        s = decode(args.record.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    if args.json:
        print(json.dumps(s, indent=2))
    else:
        print(f"PCI/MSI handoff {s['attempt_id']}: {s['outcome_name']}; status {s['restore_status_hex']}; writes {s['writes']}")
        print(s['scope'])


if __name__ == '__main__':
    main()
