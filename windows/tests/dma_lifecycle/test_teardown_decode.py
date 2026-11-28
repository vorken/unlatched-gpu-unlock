# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""GPTD native fixtures: release state never becomes a NVIDIA-cause claim."""
import importlib.util
import struct
import sys


def run(windows, out):
    sys.path.insert(0, str(windows))
    try:
        spec = importlib.util.spec_from_file_location('teardown_decoder', windows / 'decode_pci_teardown.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    finally:
        sys.path.pop(0)
    raw = (out / 'teardown-present.bin').read_bytes()
    good = module.decode(raw)
    assert good['image_available'] and good['read_status'] == 0 and good['owner_resets'] == 1
    assert good['msi']['enabled'] is False and good['msi']['address_low_hex'] == '0xfee01004'
    assert good['phase'] == 'release_hardware_after_owner_cleanup' and not good['failure_cause_proven']
    assert not good['nvidia_start_verified'] and good['boot_time_is_estimate']
    removed = module.decode((out / 'teardown-logically-removed.bin').read_bytes())
    assert removed['flags'] & 8 and not removed['flags'] & 4 and removed['image_available']
    for name, why in (('unavailable', 'inexact_read'), ('wrong-identity', 'identity_changed')):
        result = module.decode((out / ('teardown-' + name + '.bin')).read_bytes())
        assert not result['image_available'] and result['image_hex'] is None and result['msi'] is None
        assert result['read_status'] and result['unavailable_reason'] == why
    def reject(data):
        try:
            module.decode(data)
        except ValueError:
            return
        raise AssertionError('Corrupt teardown evidence accepted')
    for index, value in ((0, 0), (1, 2), (2, 4223), (5, 0), (6, 0xc0000001), (7, 0), (8, 2),
                         (9, 0), (10, 0), (11, 0), (13, 0x81), (14, 0), (21, 3), (22, 256), (25, 1)):
        data = bytearray(raw)
        struct.pack_into('<I', data, index * 4, value)
        reject(data)
    data = bytearray(raw)
    struct.pack_into('<I', data, 128, 0xffffffff)
    reject(data)
    reject(raw[:-1]); reject(raw + b'\0')
    print('PASS: GPTD v1 preserves release-time MSI diagnostics and unavailable states, rejects contradictory images, and never claims NVIDIA failure cause')
