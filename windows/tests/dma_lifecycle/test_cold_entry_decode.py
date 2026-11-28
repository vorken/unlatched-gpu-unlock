# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise native ColdRecord fixtures, including corrupt readiness claims."""
import importlib.util
import struct

def run(windows,out):
    spec=importlib.util.spec_from_file_location('cold_decoder',windows/'decode_cold_entry.py')
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
    for name,ready in [('cold-ready',True),('cold-mse-on',True),('cold-warm',False),('cold-restore-failed',False)]:
        s=m.decode((out/(name+'.bin')).read_bytes());assert s['admission_ready']==ready
        assert not s['entry_reset_attempted'] and not s['gpu_mapping_or_publication_allowed'] and not s['nvidia_handoff_verified']
        assert s['record_scope']=='admission_only' and not s['engine_hook_called']
    good=(out/'cold-ready.bin').read_bytes()
    for field,value in [('enable_bytes',1),('restore_bytes',1),('restored_command',0x406),
                        ('gfw_result',1),('wpr2_hi',0x100),('chip',0xb72000a1),('journal_status',1),('flags',0x13f)]:
        bad=bytearray(good);struct.pack_into('<I',bad,4*m.FIELDS.index(field),value)
        try:m.decode(bad)
        except ValueError:pass
        else:raise AssertionError('accepted corrupt '+field)
    try:m.decode(good[:-1])
    except ValueError:pass
    else:raise AssertionError('accepted short ABI')
    t1=m.decode_trial((out/'cold-trial1.bin').read_bytes());t2=m.decode_trial((out/'cold-trial2.bin').read_bytes())
    assert t1['index']==1 and t1['remaining']==1 and t1['admission_ready']
    assert t2['index']==2 and t2['remaining']==0 and not t2['admission_ready']
    assert t1['trial_id']==t2['trial_id'] and t1['boot_filetime']!=t2['boot_filetime']
    trial=(out/'cold-trial1.bin').read_bytes()
    for at,value in [(0,0),(8,104),(20,3),(24,0),(44,0),(48,1),(52,1),(56,1),(60,0)]:
        bad=bytearray(trial);struct.pack_into('<I',bad,at,value)
        try:m.decode_trial(bad)
        except ValueError:pass
        else:raise AssertionError('accepted corrupt trial offset '+str(at))
    print('PASS: native cold ABI, readiness/restoration scope, corrupt records and no inferred DMA/handoff authorization')
    # The exact hardware record which 0.10.4's decoder rejected. Entering the
    # hook is not evidence that firmware was launched or an unlock succeeded.
    hardware=(windows/'tests/dma_lifecycle/fixtures/cold-engine-0104.bin').read_bytes()
    s=m.decode(hardware)
    assert s['flags']==0x37f and s['record_scope']=='engine_hook' and s['engine_hook_called']
    assert s['cold_entry_ready'] and not s['admission_ready']
    assert s['gpu_mapping_or_publication_allowed'] is None and not s['nvidia_handoff_verified']
    assert 'engine hook called' in s['result_name']
    for field,value in [('flags',0x77f),('flags',0x27f),('enable_bytes',1),('gfw_result',1),
                        ('wpr2_hi',0x100),('restored_command',0x406)]:
        bad=bytearray(hardware);struct.pack_into('<I',bad,4*m.FIELDS.index(field),value)
        try:m.decode(bad)
        except ValueError:pass
        else:raise AssertionError('accepted corrupt engine-bearing '+field)
    engine_trial=bytearray(trial);engine_trial[64:]=hardware
    try:m.decode_trial(engine_trial)
    except ValueError:pass
    else:raise AssertionError('accepted engine-bearing admission-only trial')
    spec=importlib.util.spec_from_file_location('unlock_hardware_decoder',windows/'decode_unlock_attempt.py')
    u=importlib.util.module_from_spec(spec);spec.loader.exec_module(u)
    failure=u.decode((windows/'tests/dma_lifecycle/fixtures/unlock-allocation-failed-0104.bin').read_bytes())
    assert failure['engine_errno']==-12 and not failure['engine_reported_success'] and not failure['selectors_show_unlock']
    assert failure['token_durable'] and not failure['resets'] and not failure['exposed']
    print('PASS: hardware 0.10.4 cold and unlock records decode with explicit engine-hook scope, strict flags and no inferred engine success or mapping authorization')
