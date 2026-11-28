# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode GCLD v1 cold-entry evidence, distinguishing admission-only and engine hooks."""
from pathlib import Path
import argparse
import json
import struct
from datetime import datetime, timedelta, timezone
FIELDS=('magic version bytes flags result original_command enabled_command restored_command '
        'enable_bytes enable_status restore_bytes restore_status journal_status chip gfw_plm '
        'gfw_boot gfw_cpuctl gfw_result feature_plm ss0 ss1 wpr2_hi polls mmio_reads elapsed_lo elapsed_hi').split()
RESULTS=['pending','cold admission ready; MSE restored','skipped (not first prepare)',
         'configuration/power admission failed','MSE enable failed','wrong chip','register inaccessible',
         'GFW timeout','WPR2 already enabled','feature/selectors already open','cancelled',
         'MSE restoration unverified','other Command bits changed','record persistence failed']
ENGINE_HOOK_CALLED=0x200

def decode(data):
    if len(data)!=104: raise ValueError('ColdRecord must be exactly 104 bytes')
    s=dict(zip(FIELDS,struct.unpack('<26I',data)));f=s['flags']
    if (s['magic'],s['version'],s['bytes'])!=(0x444c4347,1,104): raise ValueError('Unsupported ColdRecord ABI')
    if s['result']>=len(RESULTS) or f&~0x3ff: raise ValueError('Unknown cold result/flags')
    engine_hook=bool(f&ENGINE_HOOK_CALLED)
    if engine_hook and f&0x115!=0x115:
        raise ValueError('Engine hook without cold-entry admission evidence')
    if s['polls']>2051: raise ValueError('Invalid poll count')
    if f&4 and s['original_command']>=0xffff: raise ValueError('Invalid original Command')
    if f&16:
        if not f&4 or s['enable_status'] or s['enabled_command']!=(s['original_command']|2):
            raise ValueError('Inconsistent MSE enable verification')
        if f&8 and s['enable_bytes']!=2: raise ValueError('Enable verified after a short write')
    if f&64:
        if not f&4 or s['restore_status'] or (s['restored_command']^s['original_command'])&2:
            raise ValueError('Inconsistent MSE restoration')
        if f&32 and s['restore_bytes']!=2: raise ValueError('Restoration verified after a short write')
    if s['result']==1:
        if f&0x157!=0x157 or f&128 or s['journal_status'] or s['restored_command']!=s['original_command']:
            raise ValueError('Admission ready without completed journal/enable/restoration')
    if s['result']==1 or f&0x100:
        if (s['chip']&0x1ff00000)>>20!=0x174 or s['gfw_result'] or s['wpr2_hi']>>4:
            raise ValueError('Admission ready without GA104/GFW/WPR2 evidence')
        if s['feature_plm']==0xffffffff or (s['ss0']==0x88888888 and s['ss1']==8):
            raise ValueError('Already open state claimed cold')
        if s['mmio_reads']!=1+3*s['polls']+4 or not s['polls']:
            raise ValueError('Inconsistent ready-state reads')
    s['result_name']=RESULTS[s['result']]
    if s['result']==1 and engine_hook:
        s['result_name']='cold entry ready; engine hook called; MSE restored'
    s['record_scope']='engine_hook' if engine_hook else 'admission_only'
    s['engine_hook_called']=engine_hook
    s['cold_entry_ready']=bool(f&0x100)
    # A hook can fail before the actual engine runs. ColdRecord proves
    # neither engine success, firmware launch nor mapping authorization.
    s['admission_ready']=s['result']==1 and not engine_hook
    s['entry_reset_attempted']=False
    s['gpu_mapping_or_publication_allowed']=None if engine_hook else False
    s['nvidia_handoff_verified']=False
    s['elapsed_us']=s['elapsed_lo']|s['elapsed_hi']<<32
    return s

def decode_trial(data):
    if len(data)!=168: raise ValueError('Trial must be exactly 168 bytes')
    names=('magic version bytes trial_lo trial_hi index remaining load_lo load_hi boot_lo boot_hi '
           'stage entry_reset_attempted resets exposed publication_blocked').split()
    s=dict(zip(names,struct.unpack('<16I',data[:64])))
    if (s['magic'],s['version'],s['bytes'])!=(0x4c544347,1,168): raise ValueError('Unsupported trial ABI')
    if s['index'] not in (1,2) or s['remaining']!=2-s['index'] or not (s['trial_lo']|s['trial_hi']):
        raise ValueError('Invalid trial identity/budget')
    if s['entry_reset_attempted'] or s['resets'] or s['exposed'] or s['publication_blocked']!=1:
        raise ValueError('Trial violated cold-only scope')
    s['cold']=decode(data[64:])
    if s['cold']['engine_hook_called']: raise ValueError('Engine hook in admission-only trial')
    s['admission_ready']=s['cold']['admission_ready']
    if s['admission_ready'] and s['stage']!=8: raise ValueError('Ready trial has wrong stage')
    s['trial_id']=f"{s['trial_hi']:08x}{s['trial_lo']:08x}"
    s['load_filetime']=s['load_lo']|(s['load_hi']<<32)
    s['boot_filetime']=s['boot_lo']|(s['boot_hi']<<32)
    if not s['boot_filetime'] or s['load_filetime']<s['boot_filetime']: raise ValueError('Invalid trial times')
    for key in ('load','boot'):
        try:s[key+'_utc']=(datetime(1601,1,1,tzinfo=timezone.utc)+timedelta(microseconds=s[key+'_filetime']//10)).isoformat()
        except OverflowError as e:raise ValueError('Invalid trial time range') from e
    s['boot_time_is_estimate']=True
    s['result_name']=s['cold']['result_name']
    s['nvidia_handoff_verified']=False
    s['gpu_mapping_or_publication_allowed']=False
    return s

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('record',type=Path);p.add_argument('--json',action='store_true');a=p.parse_args()
    try:
        data=a.record.read_bytes();s=decode_trial(data) if len(data)==168 else decode(data)
    except (OSError,ValueError) as e:p.error(str(e))
    if a.json:print(json.dumps(s,indent=2));return
    print(s['result_name'])
    c=s.get('cold',s)
    if 'trial_id' in s:print(f"Trial {s['trial_id']}, load {s['index']}/2, remaining {s['remaining']}; boot estimate {s['boot_utc']}")
    print(f"Command {c['original_command']:04x} -> {c['enabled_command']:04x} -> {c['restored_command']:04x}; flags={c['flags']:03x}")
    if c['engine_hook_called']:
        print('Engine hook called: use UnlockRecord and engine log for engine/firmware outcome; no mapping authorization or NVIDIA-handoff proof here.')
    else:
        print('Admission only: no entry reset, GPU mappings/publication, firmware or NVIDIA-handoff proof.')

if __name__=='__main__':main()
