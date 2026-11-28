# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Cross-language record ABI and offline reader error handling."""
import importlib.util
import json
import struct
import subprocess
import sys


def run(windows, out):
    reader = windows / 'decode_observer.py'
    spec = importlib.util.spec_from_file_location('decode_observer', reader)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    record = out / 'observer-record.bin'
    data = record.read_bytes()
    decoded = module.decode(data)
    assert decoded['count'] == 4 and decoded['load_time_us'] == 1000
    assert [s['command'] for s in decoded['samples']] == [0x404, 0x404, 0x406, 0x406]
    assert [s['event_name'] for s in decoded['samples']] == [
        'PrepareHardware', 'D0Entry', 'D0EntryPostInterruptsEnabled', 'SelfManagedIoInit']
    assert [s['since_load_us'] for s in decoded['samples']] == [100, 200, 300, 400]
    assert decoded['samples'][0]['bar_action'] == 'not requested'
    assert decoded['samples'][1]['bar_action'] == 'memory decoding disabled'
    assert decoded['latest']['chip'] == 0xb74000a1
    invalid = [data[:-1]]
    assert decoded['version'] == 2 and decoded['sample_bytes'] == 136
    for offset, value in ((0, 3), (4, 120), (8, 64), (12, 0), (12, 33), (20, 99)):
        damaged = bytearray(data)
        struct.pack_into('<I', damaged, offset, value)
        invalid.append(damaged)
    for damaged in invalid:
        try:
            module.decode(damaged)
        except ValueError:
            pass
        else:
            raise AssertionError('Malformed record was accepted')
    result = subprocess.run([sys.executable, str(reader), str(record), '--json'],
                            text=True, capture_output=True, check=True)
    assert json.loads(result.stdout) == decoded
    result = subprocess.run([sys.executable, str(reader), str(record)],
                            text=True, capture_output=True, check=True)
    (out / 'observer-record.txt').write_text(result.stdout)
    (out / 'observer-record.json').write_text(json.dumps(decoded, indent=2) + '\n')
    delayed = module.decode((out / 'observer-delayed-record.bin').read_bytes())
    assert [s['async_due_ms'] for s in delayed['samples'][-3:]] == [100, 1000, 5000]
    assert [s['async_elapsed_us'] for s in delayed['samples'][-3:]] == [100000, 1000000, 5000000]
    assert all(s['bar_skip'] == 10 and not s['valid'] & 64 for s in delayed['samples'][-3:])
    (out / 'observer-delayed-record.json').write_text(json.dumps(delayed, indent=2) + '\n')
    # Archived v1 hardware result must remain readable without modifying it.
    v1 = windows.parent / 'audit/observer-hardware-result-20261124/evidence/observer-record-20261124-121319-368.bin'
    if v1.exists():
        old = module.decode(v1.read_bytes())
        assert old['version'] == 1 and old['count'] == 4 and old['latest']['command'] == 0x404
    print('PASS: production C record decoded offline by Python; callback timeline, read/skip distinction and malformed-record rejection')
