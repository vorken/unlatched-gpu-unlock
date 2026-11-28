# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode native GPHF fixtures and reject evidence that could misstate handoff."""
import importlib.util
import struct


def run(windows, out):
    spec = importlib.util.spec_from_file_location('handoff_decoder', windows / 'decode_pci_handoff.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    restored_bytes = (out / 'handoff-restored.bin').read_bytes()
    restored = module.decode(restored_bytes)
    assert restored['outcome_name'] == 'restored' and restored['writes'] == 2
    assert restored['msi_handoff_verified_in_record'] and restored['msi_fields_match_before']
    assert restored['image_valid'] == 7 and restored['final_differences'] == 2
    assert [row['offset'] for row in restored['differences']] == ['0x080', '0x89c']
    assert not restored['nvidia_start_verified'] and not restored['rate_cap_removed_verified']
    for name, outcome in (('unchanged', 'unchanged'), ('layout-failed', 'failed'), ('write-failed', 'failed'),
                          ('masked64', 'restored'), ('admission-failed', 'failed'), ('pending', 'pending')):
        result = module.decode((out / ('handoff-' + name + '.bin')).read_bytes())
        assert result['outcome_name'] == outcome
        assert not result['nvidia_start_verified'] and not result['rate_cap_removed_verified']
    def rejected(data):
        try:
            module.decode(data)
        except ValueError:
            return
        raise AssertionError('Corrupt PCI handoff evidence accepted')
    for index, value in ((0, 0), (1, 2), (2, 12415), (6, 8), (7, 0xc0000001), (8, 0xc0000001),
                         (9, 99), (10, 0), (11, 0), (12, 0xfc), (13, 12), (14, 0x89c),
                         (16, 0), (17, 0), (18, 0xc0000001), (11, 7),
                         (19, 0xc0000001), (20, 0xc0000001), (22, 0), (23, 0x80), (25, 0x80), (28, 1)):
        data = bytearray(restored_bytes)
        struct.pack_into('<I', data, index * 4, value)
        rejected(data)
    data = bytearray(restored_bytes)
    struct.pack_into('<I', data, 128 + 8192 + 0x6c, 0)
    rejected(data)
    data = bytearray(restored_bytes)
    for index, value in ((14, 0x6c), (15, 4), (16, 0xfee00004), (17, 0xfee00004)):
        struct.pack_into('<I', data, index * 4, value)
    rejected(data)
    rejected(restored_bytes[:-1])
    rejected(restored_bytes + b'\0')
    print('PASS: GPHF v1 decodes native MSI handoff and full images, rejects corrupt or contradictory telemetry, and never claims NVIDIA or performance success')
