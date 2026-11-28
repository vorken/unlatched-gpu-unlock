# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Validate the production MSE ABI, completion and restoration interpretation."""
import importlib.util
import json
import struct


def run(windows, out):
    spec = importlib.util.spec_from_file_location('decode_mse', windows/'decode_mse.py')
    decoder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(decoder)
    cases = [('candidate',4,True,False), ('already-on',4,True,False),
             ('partial-enable',2,False,False), ('restore-failed',5,False,True),
             ('gfw-wait',4,True,False), ('gfw-timeout',3,False,False),
             ('lifecycle',4,True,False)]
    for name, outcome, candidate, warning in cases:
        data = (out/f'mse-{name}.bin').read_bytes()
        result = decoder.decode(data)
        assert result['version']==2
        assert result['latest']['trace']['outcome']==outcome
        assert result['candidate_and_restored'] is candidate
        assert result['restoration_warning'] is warning
        (out/f'mse-{name}.json').write_text(json.dumps(result,indent=2))
    data = (out/'mse-candidate.bin').read_bytes()
    result = decoder.decode(data)
    assert [s['event'] for s in result['samples']]==list(range(1,9))
    assert [s['command'] for s in result['samples'][3:7]]==[0x404,0x406,0x406,0x404]
    mutations = [data[:-1],data+b'\0',data[:35],b'\0'*len(data)]
    for offset,value in [(0,0),(4,3),(8,280),(12,31),(16,33),(24,9),
                         (36+44*4,0x19f),(36+50*4,1),(36+48*4,0x402),
                         (36+54*4,0x406),(36+55*4,1),
                         (36+276*6+8*4,0)]:
        bad=bytearray(data); struct.pack_into('<I',bad,offset,value); mutations.append(bytes(bad))
    for bad in mutations:
        try:
            decoder.decode(bad)
        except ValueError:
            continue
        raise AssertionError('Corrupt MSE record accepted')
    # A record stopped after entry assessment must not claim completed success.
    incomplete=bytearray(data)
    struct.pack_into('<I',incomplete,16,6); struct.pack_into('<I',incomplete,24,6)
    incomplete[36:36+276]=data[36+6*276:36+7*276]
    result=decoder.decode(incomplete)
    assert not result['candidate_and_restored'] and result['restoration_warning']
    assert result['verdict'].startswith('INCOMPLETE')
    (out/'mse-decode.log').write_text('PASS: production MSE ABI, enable/restore distinctions, partial failures, incomplete journal and corrupt-record rejection\n')
    print('PASS: production MSE ABI, enable/restore distinctions, partial failures, incomplete journal and corrupt-record rejection')
