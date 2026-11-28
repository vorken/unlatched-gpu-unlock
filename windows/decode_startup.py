# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved service-scoped GSTP v1 startup receipt; no registry/device access."""
from pathlib import Path
import argparse
import json
import struct
from datetime import datetime, timedelta, timezone

HEADER=('magic version bytes sequence total count dropped trial_lo trial_hi budget_before index remaining consumed '
        'load_lo load_hi boot_lo boot_hi persist_status flush_status sequence_status mode_initial mode_selected reserved0 reserved1').split()
CODES=('load mode_query sequence_query sequence_write budget_read trial_lo_read trial_hi_read mode_selected '
       'device_add device_create target_ids target_bus target_address target_result owner_context owner_lock '
       'owner_memory owner_init provider_context provider_init prepare provider_prepare owner_prepare d0_entry '
       'd0_exit cancel release fill eligible token_open token_mode token_budget token_lo token_hi budget_write '
       'mode_write token_flush budget_verify mode_verify token_end checkpoint cold_end skip trace_flush '
       # Appended for the single unlock attempt (mode 4); the GSTP v1 layout is unchanged.
       'attempt_id attempt_arm attempt_consume unlock_hook unlock_snapshot unlock_engine unlock_restore unlock_rewrite '
       # Appended in 0.10.2 for the token's durability. unlock_restore is no
       # longer emitted; the configuration space is observed, never written.
       'attempt_policy attempt_marker attempt_replay attempt_later_flush unlock_observe auto_shutdown retry_admit retry_spend consume_step').split()

def decode(data):
    if len(data)!=2176:raise ValueError('Startup receipt must be exactly 2176 bytes')
    s=dict(zip(HEADER,struct.unpack('<24I',data[:96])))
    if (s['magic'],s['version'],s['bytes'])!=(0x50545347,1,2176):raise ValueError('Unsupported startup ABI')
    if s['count']>64 or s['total']<s['count'] or s['reserved0'] or s['reserved1']:raise ValueError('Invalid startup counters/reserved fields')
    if s['consumed'] not in (0,1) or s['mode_selected'] not in (0,1,2,3,4):raise ValueError('Invalid startup state')
    if s['consumed'] and (s['index'] not in (1,2) or s['remaining']!=2-s['index'] or not(s['trial_lo']|s['trial_hi'])):
        raise ValueError('Invalid consumed budget/identity')
    if s['total']>64 and not s['dropped']:raise ValueError('Overflow without dropped-event disclosure')
    def event(at):
        e=dict(zip(('code','status','a','b','c','d','time_lo','time_hi'),struct.unpack_from('<8I',data,at)))
        if not 1<=e['code']<=len(CODES):raise ValueError('Unknown startup event')
        e['name']=CODES[e['code']-1];e['time_us']=e['time_lo']|(e['time_hi']<<32)
        e['status_hex']=f"0x{e['status']:08x}"
        return e
    s['events']=[event(96+i*32) for i in range(s['count'])]
    s['latest']=event(2144) if s['total'] else None
    if s['total']<=64 and s['count'] and s['events'][-1]!=s['latest']:raise ValueError('Inconsistent latest event')
    s['trial_id']=f"{s['trial_hi']:08x}{s['trial_lo']:08x}"
    for key in ('load','boot'):
        value=s[key+'_lo']|(s[key+'_hi']<<32)
        try:s[key+'_utc']=(datetime(1601,1,1,tzinfo=timezone.utc)+timedelta(microseconds=value//10)).isoformat()
        except OverflowError as e:raise ValueError('Invalid timestamp') from e
    s['boot_time_is_estimate']=True
    s['budget_consumption_verified']=bool(s['consumed'])
    events=s['events']
    fill=next((i for i,e in enumerate(events) if e['name']=='fill'),len(events))
    entry_end=next((i for i,e in enumerate(events) if e['name']=='device_add'),fill)
    s['entry_flush_failures']=[e['status_hex'] for e in events[:entry_end] if e['name']=='trace_flush' and e['status']]
    s['fill_trace_flushes']=[e['status_hex'] for e in events[fill:] if e['name']=='trace_flush']
    writes=[e for e in events if e['name']=='budget_write' and e['status']==0]
    s['written_remaining']=writes[-1]['b'] if writes else None
    s['remaining_semantics']=('verified after token flush/readback' if s['consumed'] else
        'latched at entry; partial token writes may have changed the live registry')
    end=next((e for e in reversed(events) if e['name']=='cold_end'),None)
    s['gpu_access_recorded']=bool(end['c'] or end['d']) if end else None
    s['execution_state']=('incomplete_trace' if s['dropped'] else
        'unlock_attempt' if s['mode_selected']==4 and s['gpu_access_recorded'] else
        'probe_executed' if s['gpu_access_recorded'] else
        'fill_blocked_before_gpu_access' if end else
        'fill_incomplete' if fill<len(events) else
        'inert_before_fill' if s['mode_selected']==0 else 'pre_fill_skip')
    s['nvidia_handoff_verified']=False
    s['gpu_dma_verified']=False
    s['scope']=('Startup/token telemetry. Cold readiness/restoration require the separate trial record; handoff requires matching-boot health.'
        if s['mode_selected']!=4 else
        'Startup/token telemetry of the single unlock attempt. The attempt itself is in the separate UnlockRecord '
        '(decode_unlock_attempt.py); handoff requires matching-boot health.')
    return s

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('receipt',type=Path);p.add_argument('--json',action='store_true');a=p.parse_args()
    try:s=decode(a.receipt.read_bytes())
    except (OSError,ValueError) as e:p.error(str(e))
    if a.json:print(json.dumps(s,indent=2));return
    print(f"Startup sequence {s['sequence']}; trial {s['trial_id']}; consumed={s['consumed']}, remaining={s['remaining']}, dropped={s['dropped']}")
    for e in s['events']:print(f"{e['time_us']:>12} {e['name']:<20} {e['status_hex']} {e['a']:08x} {e['b']:08x} {e['c']:08x} {e['d']:08x}")
    if s['dropped']:print('Latest:',s['latest'])
    print(s['scope'])

if __name__=='__main__':main()
