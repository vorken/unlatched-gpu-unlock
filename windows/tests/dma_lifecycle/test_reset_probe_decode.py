# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode production probe output and reject forged success claims; file-only."""
import importlib.util
import struct

def run(windows, out):
    spec = importlib.util.spec_from_file_location('decode_reset_probe', windows / 'decode_reset_probe.py')
    module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
    good = {'reset-complete','reset-no-replay','reset-mse-dropped','reset-mse-originally-on'}
    bad = {'reset-selectors-changed','reset-cancelled','reset-unavailable','reset-refused',
           'reset-completed-failure','reset-restore-failed','reset-consumed'}
    for name in good | bad:
        result = module.decode((out / (name + '.bin')).read_bytes())
        assert result['reset_and_restored'] == (name in good), name
        assert result['sampled_fields_restored'] == (name in good), name
        assert result['full_device_state_restored'] is False
        assert result['handoff_verified'] is False
    data = (out / 'reset-complete.bin').read_bytes()
    # Corrupt only the latest summary, so no history equality can hide acceptance.
    for field, value in [('completion_count',0),('completion_status',1),('state_verify',63),
                         ('restore_command',0x406),('reenable_bytes',1),('request_status',0x102)]:
        broken = bytearray(data)
        struct.pack_into('<I',broken,36 + 4*(44+module.TRACE.index(field)),value)
        try: module.decode(broken)
        except ValueError: pass
        else: raise AssertionError('accepted invalid '+field)
    for broken in (data[:-1],bytes(11520),data[:36]):
        try: module.decode(broken)
        except ValueError: pass
        else: raise AssertionError('accepted malformed record')
    # A later lifecycle summary can be healthy while device handoff is still unknown.
    assert not module.decode((out / 'reset-no-replay.bin').read_bytes())['handoff_verified']
    print('PASS: reset record decoder, production fixtures, corrupted success and separate handoff result')
