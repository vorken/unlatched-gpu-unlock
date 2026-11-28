# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved GULK v2 unlock-attempt record; no registry/device access.

The record is what the driver observed around its one unlock attempt (mode 4):
how far it got, how its token was made durable, what the engine returned, and
what final configuration differences remain, with their owners. Optional MSI
replay is described by the separate same-attempt GPHF record. Neither proves
the complete result: whether
the display driver started afterwards and whether the rate cap is gone are
separate observations.
"""
from pathlib import Path
import argparse
import json
import struct
from datetime import datetime, timedelta, timezone

MAGIC=0x4b4c5547	# GULK
VERSION=2
DIFFS=48
LOG=4096
HEADER=('magic version bytes stage attempt_lo attempt_hi arm_lo arm_hi arm_age_seconds policy consume_status '
        'readback_status readback flush_status marker_status durable undurable_accepted replay_refused '
        'later_flush_status refusal snapshot_status snapshot_bytes engine_result engine_lo engine_hi ss0_before '
        'ss1_before ss0_after ss1_after plm_after wpr2_hi_after exposed resets reset_failures retained aborted '
        'cancelled command_original command_after_engine command_final observations failed_observations '
        'final_differences listed header_differences capability_differences vendor_differences').split()
TAIL=('reserved0 reserved1 reserved2 reserved3').split()
BYTES=len(HEADER)*4+DIFFS*16+len(TAIL)*4+LOG
STAGES=('not_reached','hook','snapshot','engine','engine_done','observed','token_not_durable','replay_refused','skipped')
OWNERS=('unknown','header','capability','vendor')
# Listing order: header first, then capability, then the vendor's space, then
# whatever could not be classified.
RANK=(3,0,1,2)
POLICIES=('require_durable','accept_undurable','next_boot_require_durable',None,'five_boot_registry_journal')
REFUSALS=('none','not_durable','replay_unruled')
UNUSED=0xffffffff
SS0_UNLOCK=0x88888888

def _status(value):
    return f"0x{value:08x}"

def _signed(value):
    return value-0x100000000 if value&0x80000000 else value

def decode(data):
    if len(data)!=BYTES:raise ValueError(f'Unlock record must be exactly {BYTES} bytes')
    s=dict(zip(HEADER,struct.unpack(f'<{len(HEADER)}I',data[:len(HEADER)*4])))
    s.update(zip(TAIL,struct.unpack_from(f'<{len(TAIL)}I',data,len(HEADER)*4+DIFFS*16)))
    if (s['magic'],s['version'],s['bytes'])!=(MAGIC,VERSION,BYTES):raise ValueError('Unsupported unlock record ABI')
    if s['stage']>=len(STAGES):raise ValueError('Unknown unlock stage')
    s['stage_name']=STAGES[s['stage']]
    if any(s[k] for k in TAIL):raise ValueError('Reserved fields are not zero')
    if any(s[k]>1 for k in ('durable','undurable_accepted','replay_refused','retained','aborted','cancelled','exposed')):
        raise ValueError('Flags must be 0 or 1')
    if s['policy']>=len(POLICIES) or s['policy']==3 or s['refusal']>=len(REFUSALS):raise ValueError('Unknown policy or refusal')
    s['policy_name']=POLICIES[s['policy']];s['refusal_name']=REFUSALS[s['refusal']]
    if s['snapshot_bytes'] not in (0,0x100,0x1000):raise ValueError('Invalid image length')
    if s['snapshot_bytes']==0 and s['stage_name'] not in ('not_reached','hook','snapshot','token_not_durable','replay_refused','skipped'):
        raise ValueError('An attempt without an image cannot have run the engine')
    if s['durable'] and s['flush_status']!=0 and s['marker_status']!=0:
        raise ValueError('Durable token without a store that accepted it')
    # Policy 1 also accepts uncertain prior-marker history, even if the new
    # token write becomes durable. The legacy flag covers both replay risks.
    if s['undurable_accepted'] and s['policy_name']!='accept_undurable':raise ValueError('Override recorded inconsistently')
    # A refusal is recorded only when the token kept the engine from running.
    if s['refusal_name']=='not_durable' and s['durable']:raise ValueError('Refusal recorded inconsistently')
    if (s['refusal_name']!='none') != (s['stage_name']=='token_not_durable'):raise ValueError('Refusal and stage disagree')
    if bool(s['replay_refused']) != (s['stage_name']=='replay_refused'):raise ValueError('Replay flag and stage disagree')
    if s['stage_name'] in ('engine','engine_done','observed'):
        if s['consume_status'] or s['readback_status'] or s['readback']:
            raise ValueError('Engine stage without a consumed/read-back token')
        if not (s['durable'] or s['undurable_accepted']):
            raise ValueError('Engine stage without durability or explicit override')
        if s['snapshot_status']:raise ValueError('Engine stage with a failed configuration snapshot')
    for k in ('readback_status','snapshot_status','consume_status','flush_status','marker_status','later_flush_status'):s[k+'_hex']=_status(s[k])
    s['engine_errno']=_signed(s['engine_result'])
    s['engine_seconds']=(s['engine_lo']|(s['engine_hi']<<32))/1e6
    s['attempt_id']=f"{s['attempt_hi']:08x}{s['attempt_lo']:08x}"
    arm=s['arm_lo']|(s['arm_hi']<<32)
    s['armed_utc']=None
    if arm:
        try:s['armed_utc']=(datetime(1601,1,1,tzinfo=timezone.utc)+timedelta(microseconds=arm//10)).isoformat()
        except OverflowError as e:raise ValueError('Invalid arming time') from e
    for k in ('command_original','command_after_engine','command_final'):
        s[k+'_hex']=f"0x{s[k]&0xffff:04x}"
    s['ss0_after_hex']=f"0x{s['ss0_after']:08x}";s['ss1_after_hex']=f"0x{s['ss1_after']&0xf:x}"
    # Differences fill the list from the front, in the documented order; an
    # unused entry ends it. The per-owner counts must match what is listed.
    diffs=[];closed=False;seen=set();counts={'header':0,'capability':0,'vendor':0,'unknown':0}
    for i in range(DIFFS):
        offset,before,after,owner=struct.unpack_from('<4I',data,len(HEADER)*4+i*16)
        if offset==UNUSED:
            closed=True;continue
        if closed:raise ValueError('Difference after an unused entry')
        if offset>=s['snapshot_bytes'] or offset&3:raise ValueError('Invalid difference list')
        if offset==0x04:raise ValueError('The Command register has its own fields and is never a difference')
        if owner>=len(OWNERS):raise ValueError('Unknown owner of a difference')
        if before==after:raise ValueError('Listed difference has identical values')
        if offset in seen:raise ValueError('Duplicate difference offset')
        seen.add(offset);counts[OWNERS[owner]]+=1
        diffs.append({'offset':f"0x{offset:03x}",'before':f"0x{before:08x}",'after':f"0x{after:08x}",'owner':OWNERS[owner]})
    keyed=[(RANK[OWNERS.index(d['owner'])],int(d['offset'],16)) for d in diffs]
    if keyed!=sorted(keyed):raise ValueError('Differences out of order')
    s['differences']=diffs
    s['unknown_differences']=counts['unknown']
    if len(diffs)!=s['listed']:raise ValueError('Listed count differs from the list')
    # The list is cut at GU_UNLOCK_DIFFS; the count of the last comparison can
    # only exceed it, or be unknown when that comparison could not read.
    if s['final_differences']!=UNUSED and s['final_differences']<len(diffs):raise ValueError('Fewer differences counted than listed')
    if s['final_differences']!=UNUSED:
        maximum=max(0,s['snapshot_bytes']//4-1)  # the Command dword is separate
        if s['final_differences']>maximum:raise ValueError('Difference count exceeds the configuration image')
        if len(diffs)!=min(s['final_differences'],DIFFS):raise ValueError('Incomplete difference list without truncation')
    # The record counts three owners; what could not be classified is the rest.
    for name in ('header','capability','vendor'):
        if counts[name]!=s[f'{name}_differences']:raise ValueError(f'{name} difference count differs from the list')
    log=data[-LOG:]
    s['log']=log.split(b'\0',1)[0].decode('ascii','replace')
    # What the record says, in order of strength. Nothing is inferred for an
    # attempt that never reached the engine.
    engine_done=s['stage_name'] in ('engine_done','observed')
    selectors=s['ss0_after']==SS0_UNLOCK and (s['ss1_after']&0xf)==8
    s['selectors_show_unlock']=selectors if engine_done else None
    s['engine_reported_success']=s['engine_errno']==0 if engine_done else None
    # Mode=0 written and read back is one thing; the driver treating the token
    # as spent (which requires that) is another. The two refusal stages come
    # after the write too, so there the read-back must have succeeded.
    s['mode_written']=s['consume_status']==0 or s['stage_name'] in ('token_not_durable','replay_refused')
    if s['stage_name'] in ('token_not_durable','replay_refused') and (s['readback_status'] or s['readback']):
        raise ValueError('A refusal after the token write needs its read-back')
    s['token_consumed']=s['consume_status']==0
    s['token_durable']=True if s['durable'] else (False if s['mode_written'] else None)
    if s['failed_observations']>s['observations']:raise ValueError('More failed observations than observations')
    if s['stage_name']!='observed':s['configuration_unchanged']=None
    elif (s['final_differences']==UNUSED or s['observations']==0 or
          s['observations']==s['failed_observations']):s['configuration_unchanged']='could not be read'
    elif s['command_final']>=0xffff or s['command_original']>=0xffff:s['configuration_unchanged']='could not be verified'
    elif s['final_differences'] or s['command_final']!=s['command_original']:s['configuration_unchanged']=False
    elif s['cancelled'] or s['aborted'] or s['retained']:s['configuration_unchanged']='could not be verified'
    else:s['configuration_unchanged']=True
    if s['stage_name']=='replay_refused':s['attempt_state']='the marker says this attempt already ran: not repeated'
    elif s['stage_name']=='token_not_durable':s['attempt_state']=('Mode=0 is written but no store made it durable; the engine did not run'
        if s['refusal_name']=='not_durable' else 'a marker that could not be read leaves a replay unruled out; the engine did not run')
    elif s['stage_name'] in ('not_reached','skipped'):s['attempt_state']='engine not reached'
    elif s['stage_name']=='hook':s['attempt_state']='stopped while saving the configuration image'
    elif s['stage_name']=='snapshot':s['attempt_state']=('no configuration image; the engine did not run' if s['snapshot_status'] else 'stopped before the engine')
    elif s['stage_name']=='engine':s['attempt_state']='engine was running when the record was last written'
    elif s['stage_name']=='engine_done':s['attempt_state']='engine returned; configuration not yet compared'
    else:s['attempt_state']=('engine returned '+('success' if s['engine_errno']==0 else f'error {-s["engine_errno"]}'))+\
        (f'; configuration unchanged at the last of {s["observations"]} comparisons' if s['configuration_unchanged'] is True else
         ('; final configuration differs'+(' (including Command)' if s['command_final']!=s['command_original'] else '')+
          '; see the separate same-attempt PCI/MSI handoff record for restoration') if s['configuration_unchanged'] is False else
         '; final configuration could not be verified')
    s['nvidia_start_verified']=False
    s['rate_cap_removed_verified']=False
    s['scope']=('Driver observations of one unlock attempt. The display driver starting afterwards and the rate cap being '
                'gone are separate observations of the same boot.')
    return s

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('record',type=Path);p.add_argument('--json',action='store_true');a=p.parse_args()
    try:s=decode(a.record.read_bytes())
    except (OSError,ValueError) as e:p.error(str(e))
    if a.json:print(json.dumps(s,indent=2));return
    print(f"Stage {s['stage']}: {s['stage_name']}; {s['attempt_state']}")
    print(f"Attempt {s['attempt_id']}, armed {s['armed_utc'] or 'not recorded'} ({s['arm_age_seconds']} s before the driver loaded), policy {s['policy_name']}")
    print(f"Mode=0 written: {s['mode_written']} (consume {s['consume_status_hex']}, readback {s['readback_status_hex']} = {s['readback']})")
    print(f"Token durable: {s['token_durable']} (hive flush {s['flush_status_hex']}, marker {s['marker_status_hex']}, later flush {s['later_flush_status_hex']})"
          + (f"; replay-risk override accepted by the arm" if s['undurable_accepted'] else ''))
    print(f"Image: {s['snapshot_status_hex']}, {s['snapshot_bytes']:#x} bytes")
    print(f"Engine: errno {s['engine_errno']} after {s['engine_seconds']:.3f} s; selectors after {s['ss0_after_hex']}/{s['ss1_after_hex']}, "
          f"PLM {s['plm_after']:#010x}, WPR2 high {s['wpr2_hi_after']:#010x}")
    print(f"Resets {s['resets']} (failed {s['reset_failures']}), exposed {s['exposed']}, retained {s['retained']}, "
          f"aborted {s['aborted']}, cancelled {s['cancelled']}")
    print(f"Command register: OS had {s['command_original_hex']}, after the engine {s['command_after_engine_hex']}, final {s['command_final_hex']}")
    print(f"Configuration: {s['observations']} comparisons ({s['failed_observations']} unreadable); {s['final_differences']} dwords differ at the last one, "
          f"{s['listed']} listed: {s['header_differences']} header, {s['capability_differences']} capability, {s['vendor_differences']} vendor. Restoration is described by the separate same-attempt PCI/MSI handoff record.")
    for d in s['differences']:
        print(f"  {d['offset']} {d['before']} -> {d['after']}   {d['owner']}")
    print(f"Configuration unchanged: {s['configuration_unchanged']}; selectors show the unlock values: {s['selectors_show_unlock']}")
    print('--- engine messages:')
    print(s['log'].rstrip())
    print(s['scope'])

if __name__=='__main__':main()
