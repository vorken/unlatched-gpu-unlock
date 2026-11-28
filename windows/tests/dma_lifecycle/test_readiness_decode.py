# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode production C records, including rejected/corrupted layouts."""
import importlib.util
import json
import struct


def run(windows, out):
    spec = importlib.util.spec_from_file_location('decode_readiness', windows / 'decode_readiness.py')
    decoder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(decoder)
    for name, expected in [('candidate', 6), ('decode-off', 0), ('gfw-running', 3)]:
        data = (out / f'readiness-{name}.bin').read_bytes()
        record = decoder.decode(data)
        assert record['latest']['entry_assessment'] == expected
        assert [s['event'] for s in record['samples']] == [1, 2, 3, 4]
        assert record['samples'][0]['command'] == 0x404
        assert record['samples'][1]['command'] == (0x404 if name == 'decode-off' else 0x406)
        (out / f'readiness-{name}.json').write_text(json.dumps(record, indent=2))
    candidate = (out / 'readiness-candidate.bin').read_bytes()
    mutations = [candidate[:-1], candidate + b'\0', candidate[:20], b'\0' * len(candidate)]
    for offset, value in [(0, 0), (4, 2), (8, 180), (12, 31), (16, 33), (24, 5),
                          (36 + 8, 3), (36 + 32, 0)]:
        bad = bytearray(candidate)
        struct.pack_into('<I', bad, offset, value)
        mutations.append(bytes(bad))
    for bad in mutations:
        try:
            decoder.decode(bad)
        except ValueError:
            continue
        raise AssertionError('Corrupt record accepted')
    (out / 'readiness-decode.log').write_text('PASS: readiness ABI, raw adapter histories, assessments and corrupt/stale layout rejection\n')
    print('PASS: readiness ABI, raw adapter histories, assessments and corrupt/stale layout rejection')
