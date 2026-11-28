# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Use native unlock-attempt records (GULK v2) to check ABI, honesty and scope of the decoder."""
import importlib.util
import struct

def run(windows,out):
    spec=importlib.util.spec_from_file_location('unlock_decoder',windows/'decode_unlock_attempt.py')
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
    def load(name):return m.decode((out/(name+'.bin')).read_bytes())
    assert m.BYTES==5068
    auto=load('unlock-auto')
    assert auto['policy_name']=='next_boot_require_durable' and auto['token_durable'] and auto['engine_reported_success']
    assert not auto['undurable_accepted'] and auto['arm_age_seconds']==86400
    print('PASS: native automatic policy-2 attempt decodes as strict durable next-boot execution without a replay-risk override')
    clean=load('unlock-clean')
    assert clean['stage_name']=='observed' and clean['engine_errno']==0 and clean['engine_reported_success']
    assert clean['selectors_show_unlock'] and clean['configuration_unchanged'] is True
    assert clean['mode_written'] and clean['token_consumed'] and clean['token_durable'] and clean['durable']==1
    assert clean['flush_status']==0xc000014d and clean['marker_status']==0	# the laptop's hive refused; the marker did not
    assert clean['policy_name']=='require_durable' and clean['refusal_name']=='none'
    assert not (clean['replay_refused'] or clean['undurable_accepted'])
    assert clean['differences']==[] and clean['listed']==0 and clean['final_differences']==0
    assert clean['observations']==3 and clean['failed_observations']==0
    assert clean['header_differences']==clean['capability_differences']==clean['vendor_differences']==0
    assert clean['attempt_id']=='8642ace013572468' and clean['arm_age_seconds']==60 and clean['armed_utc']
    assert clean['snapshot_bytes']==0x1000 and clean['snapshot_status']==0
    assert clean['command_original_hex']=='0x0404' and clean['command_after_engine_hex']=='0x0406' and clean['command_final_hex']=='0x0404'
    assert clean['resets']==1 and clean['exposed']==1 and not (clean['cancelled'] or clean['aborted'] or clean['retained'])
    assert 'PCIe FLR returned: result=0' in clean['log'] and not clean['nvidia_start_verified'] and not clean['rate_cap_removed_verified']
    caps=load('unlock-capabilities')
    assert caps['stage_name']=='observed' and caps['engine_errno']==0 and caps['configuration_unchanged'] is False
    assert 'separate same-attempt PCI/MSI handoff record' in caps['attempt_state'] and caps['observations']==3
    assert caps['final_differences']==14 and caps['listed']==14
    assert caps['capability_differences']==14 and caps['header_differences']==0 and caps['vendor_differences']==0
    assert [d['offset'] for d in caps['differences'][:4]]==['0x048','0x060','0x068','0x080'] and all(d['owner']=='capability' for d in caps['differences'])
    assert caps['differences'][0]=={'offset':'0x048','before':'0xc0075811','after':'0x00075811','owner':'capability'}
    header=load('unlock-header')
    assert header['stage_name']=='observed' and header['engine_errno']==-5 and not header['engine_reported_success']
    assert header['final_differences']==17 and header['listed']==17 and header['failed_observations']==0
    assert header['header_differences']==4 and header['capability_differences']==13 and header['vendor_differences']==0
    assert [d['owner'] for d in header['differences']]==['header']*4+['capability']*13
    assert [d['offset'] for d in header['differences'][:4]]==['0x00c','0x010','0x020','0x03c']
    assert header['differences'][1]=={'offset':'0x010','before':'0xfb000000','after':'0x00000000','owner':'header'}
    assert header['configuration_unchanged'] is False and header['command_final_hex']=='0x0402' and header['token_durable']
    vendor=load('unlock-vendor')
    assert vendor['final_differences']==64 and vendor['listed']==48 and vendor['vendor_differences']==48
    assert vendor['header_differences']==0 and vendor['capability_differences']==0
    assert all(d['owner']=='vendor' for d in vendor['differences'])
    assert vendor['differences'][0]['offset']=='0x200' and vendor['differences'][-1]['offset']=='0x2bc'
    failed=load('unlock-failed')
    assert failed['stage_name']=='observed' and failed['engine_errno']==-5 and not failed['engine_reported_success']
    assert failed['resets']==1 and failed['configuration_unchanged'] is False and failed['selectors_show_unlock'] is False
    assert 'error 5' in failed['attempt_state'] and failed['observations']==2 and failed['final_differences']==13
    removed=load('unlock-removed')
    assert removed['stage_name']=='observed' and removed['cancelled'] and removed['selectors_show_unlock'] is False
    assert removed['resets']==0 and removed['token_durable'] and removed['observations']==2 and removed['failed_observations']==1
    assert removed['configuration_unchanged']=='could not be read' and 'could not be verified' in removed['attempt_state']
    unreached=load('unlock-not-reached')
    assert unreached['stage_name']=='not_reached' and unreached['selectors_show_unlock'] is None and unreached['engine_reported_success'] is None
    assert unreached['configuration_unchanged'] is None and unreached['mode_written'] and unreached['token_durable']
    unreadable=load('unlock-unreadable')
    assert unreadable['stage_name']=='snapshot' and unreadable['snapshot_status']==0xc0000182 and 'no configuration image' in unreadable['attempt_state']
    notdurable=load('unlock-not-durable')
    assert notdurable['stage_name']=='token_not_durable' and notdurable['refusal_name']=='not_durable'
    assert notdurable['mode_written'] and not notdurable['token_durable'] and not notdurable['token_consumed']
    assert notdurable['engine_reported_success'] is None and notdurable['snapshot_bytes']==0 and notdurable['durable']==0
    accepted=load('unlock-undurable-accepted')
    assert accepted['stage_name']=='observed' and accepted['policy_name']=='accept_undurable' and accepted['undurable_accepted']
    assert not accepted['durable'] and not accepted['token_durable'] and accepted['engine_reported_success']
    assert accepted['refusal_name']=='none' and 'undurable token accepted' not in accepted['attempt_state']
    replay=load('unlock-replay')
    assert replay['stage_name']=='replay_refused' and replay['replay_refused'] and replay['consume_status']==0xc000022d
    assert replay['engine_reported_success'] is None and replay['refusal_name']=='none' and replay['mode_written']
    assert 'already ran' in replay['attempt_state']
    disarmed=load('unlock-disarmed')
    assert disarmed['stage_name']=='not_reached' and not disarmed['mode_written'] and disarmed['token_durable'] is None
    durable_override=load('unlock-durable-override')
    assert durable_override['durable'] and durable_override['undurable_accepted'] and durable_override['policy_name']=='accept_undurable'
    assert durable_override['engine_reported_success'] and durable_override['configuration_unchanged'] is True
    cleared=load('unlock-transient-cleared')
    assert cleared['final_differences']==0 and cleared['differences']==[] and cleared['configuration_unchanged'] is True
    moved=load('unlock-transient-moved')
    assert moved['listed']==moved['final_differences']==1 and moved['differences']==[
        {'offset':'0x204','before':'0x00000000','after':'0x00005678','owner':'vendor'}]
    changed_command=load('unlock-command-changed')
    assert changed_command['final_differences']==0 and changed_command['configuration_unchanged'] is False
    payload=load('unlock-capability-payload')
    assert payload['capability_differences']==2 and payload['vendor_differences']==0
    assert [d['offset'] for d in payload['differences']]==['0x11c','0x1c8']
    assert load('unlock-unknown-payload')['differences'][0]['owner']=='unknown'
    assert load('unlock-unknown-payload')['unknown_differences']==1
    # The same records, corrupted: nothing may be smoothed over.
    good=(out/'unlock-header.bin').read_bytes();header_bytes=len(m.HEADER)*4
    def corrupted(at,value):
        bad=bytearray(good);struct.pack_into('<I',bad,at,value);return bytes(bad)
    index=m.HEADER.index
    cases=[(0,0),(4,1),(8,5064),(12,9),					# magic, version, bytes, stage
           (index('policy')*4,9),(index('refusal')*4,9),			# unknown policy, unknown refusal
           (index('durable')*4,2),(index('replay_refused')*4,1),		# flags, a replay flag without the stage
           (index('snapshot_bytes')*4,0x200),(index('snapshot_bytes')*4,0),	# bad image length, no image for a run engine
           (index('final_differences')*4,16),(index('listed')*4,16),		# counts that disagree with the list
           (index('header_differences')*4,3),(index('capability_differences')*4,14),
           (header_bytes+48*16,1),(header_bytes+48*16+4,1)]			# reserved tail fields
    for at,value in cases:
        try:m.decode(corrupted(at,value))
        except ValueError:pass
        else:raise AssertionError(f'Accepted corrupt unlock record at {at}')
    # A durable token needs a store that accepted it.
    clean_bytes=(out/'unlock-clean.bin').read_bytes()
    def clean_corrupted(at,value):
        bad=bytearray(clean_bytes);struct.pack_into('<I',bad,at,value);return bytes(bad)
    for name,value in (('command_final',0xffff),('cancelled',1),('aborted',1)):
        assert m.decode(clean_corrupted(index(name)*4,value))['configuration_unchanged']!='could not be read'
        assert m.decode(clean_corrupted(index(name)*4,value))['configuration_unchanged'] is not True
    try:m.decode(clean_corrupted(index('failed_observations')*4,4))
    except ValueError:pass
    else:raise AssertionError('Accepted more failed observations than observations')
    try:m.decode(clean_corrupted(index('marker_status')*4,0xc0000022))
    except ValueError:pass
    else:raise AssertionError('Accepted a durable token with both stores refusing')
    # Differences: the list is a prefix, ordered, unique, inside the image,
    # never the Command register, with a known owner.
    first=header_bytes;second=header_bytes+16;unused=header_bytes+17*16
    for at,value in ((unused,0x300),(second,0x00c),(first,0x004),(first+12,9),(first,0x2000),(first,0x002),(second,0x300)):
        try:m.decode(corrupted(at,value))
        except ValueError:pass
        else:raise AssertionError(f'Accepted an invalid difference list ({at:#x}={value:#x})')
    assert struct.unpack_from('<I',good,unused)[0]==0xffffffff
    # The header entry moved behind the capability ones is out of order.
    swapped=bytearray(good);swapped[first:first+16],swapped[second:second+16]=good[second:second+16],good[first:first+16]
    try:m.decode(bytes(swapped))
    except ValueError:pass
    else:raise AssertionError('Accepted differences out of order')
    try:m.decode(good[:-1])
    except ValueError:pass
    else:raise AssertionError('Accepted a truncated record')
    # The startup receipt of the same attempt, with the events of 0.10.2.
    spec2=importlib.util.spec_from_file_location('startup_decoder',windows/'decode_startup.py')
    d=importlib.util.module_from_spec(spec2);spec2.loader.exec_module(d)
    s=d.decode((out/'startup-unlock.bin').read_bytes())
    assert s['mode_selected']==4 and s['execution_state']=='unlock_attempt' and not s['consumed']
    names=[e['name'] for e in s['events']]
    for name in ('attempt_policy','attempt_marker','token_flush','attempt_consume','unlock_hook','unlock_snapshot','unlock_engine','unlock_observe','unlock_rewrite','attempt_later_flush'):
        assert name in names,name
    assert not any(e['name'] in ('trace_flush','unlock_restore') for e in s['events']),'mode 4 flushes nothing but its token and restores nothing'
    flushes=[e for e in s['events'] if e['name']=='token_flush']
    assert len(flushes)==1 and flushes[0]['status_hex']=='0xc000014d'
    markers=[e['status'] for e in s['events'] if e['name']=='attempt_marker']
    assert markers==[5,0]	# prepared slot, then consumed in place
    later=[e for e in s['events'] if e['name']=='attempt_later_flush']
    assert len(later)==1 and later[0]['status_hex']=='0x00000000'
    assert names.index('attempt_consume')<names.index('checkpoint')<names.index('unlock_hook')<names.index('unlock_engine')<names.index('unlock_observe')<names.index('cold_end')
    print('PASS: native unlock record (GULK v2) decoded offline: stage, token durability by hive or marker, policy and refusal, engine errno, selectors, differences by owner, command words, replay; corrupted, reordered, miscounted and truncated records rejected; startup receipt with the durability events')
    for name,value in (('durable',0),('consume_status',0xc0000022),('readback',4),
                       ('snapshot_status',0xc0000022),('final_differences',1),('final_differences',1024)):
        try:m.decode(clean_corrupted(index(name)*4,value))
        except ValueError:pass
        else:raise AssertionError('Accepted inconsistent engine evidence: '+name)
    bad=bytearray(good)
    before=struct.unpack_from('<I',bad,header_bytes+4)[0]
    struct.pack_into('<I',bad,header_bytes+8,before)
    try:m.decode(bad)
    except ValueError:pass
    else:raise AssertionError('Accepted equal before/after values in a difference')
    assert 'including Command' not in load('unlock-capabilities')['attempt_state']
    assert 'including Command' in load('unlock-command-changed')['attempt_state']
    assert load('unlock-vendor')['listed']==48 and load('unlock-vendor')['final_differences']==64
    assert load('unlock-removed')['final_differences']==m.UNUSED
    print('PASS: unlock decoder rejects impossible counts, incomplete lists, unchanged rows and engine stages without durable token or explicit override; Command wording follows evidence')
