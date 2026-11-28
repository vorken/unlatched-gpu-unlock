# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Use native startup records to check ABI, failure visibility and scope."""
import importlib.util
import struct

def run(windows,out):
    spec=importlib.util.spec_from_file_location('startup_decoder',windows/'decode_startup.py')
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
    ready=m.decode((out/'startup-ready.bin').read_bytes())
    assert ready['consumed']==1 and ready['remaining']==0 and ready['budget_consumption_verified']
    assert not ready['nvidia_handoff_verified'] and not ready['gpu_dma_verified']
    assert ready['execution_state']=='probe_executed' and ready['written_remaining']==0
    names=[e['name'] for e in ready['events']]
    assert names.index('fill')<names.index('eligible')<names.index('budget_write')<names.index('checkpoint')
    for name in ('startup-no-add','startup-no-fill','startup-wrong-target','startup-token-failed'):
        s=m.decode((out/(name+'.bin')).read_bytes());assert not s['consumed']
    noadd=m.decode((out/'startup-no-add.bin').read_bytes());assert 'device_add' not in [e['name'] for e in noadd['events']]
    failed=m.decode((out/'startup-token-failed.bin').read_bytes())
    assert any(e['name']=='token_flush' and e['status']==0xc0000022 for e in failed['events'])
    assert failed['execution_state']=='fill_blocked_before_gpu_access' and failed['written_remaining']==1 and failed['remaining']==2
    recovered=m.decode((out/'startup-entry-flush-recovered.bin').read_bytes())
    assert recovered['execution_state']=='probe_executed' and recovered['entry_flush_failures']==['0xc000014d']*2
    assert recovered['fill_trace_flushes']==['0x00000000'] and recovered['consumed']==1
    blocked=m.decode((out/'startup-fill-flush-failed.bin').read_bytes())
    assert blocked['execution_state']=='fill_blocked_before_gpu_access' and not blocked['consumed'] and blocked['written_remaining'] is None
    assert noadd['execution_state']=='pre_fill_skip' and noadd['gpu_access_recorded'] is None
    overflow=m.decode((out/'startup-overflow.bin').read_bytes());assert overflow['count']==64 and overflow['dropped']
    good=(out/'startup-ready.bin').read_bytes()
    for at,value in [(0,0),(4,2),(8,104),(20,65),(48,2),(40,0),(44,99),(88,1),(96,999)]:
        bad=bytearray(good);struct.pack_into('<I',bad,at,value)
        try:m.decode(bad)
        except ValueError:pass
        else:raise AssertionError('Accepted corrupt startup offset '+str(at))
    try:m.decode(good[:-1])
    except ValueError:pass
    else:raise AssertionError('Accepted truncated receipt')
    print('PASS: native startup ABI, ordered Fill consumption, explicit failure/no-Fill/overflow records, corruption rejection and no inferred handoff/DMA proof')
