# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved GpuUnlockResetProbe record; reads files only."""
from pathlib import Path
import argparse
import json
import struct

FIELDS = ('sequence cycle event power_state time_lo time_hi end_lo end_hi valid flags '
          'bus_status map_status identity command pci_status bar0 bar1 bar2 bar3 bar4 bar5 '
          'pm_offset pmcsr pcie_offset pcie_device_caps chip bar_skip read_failure_offset '
          'previous_write_status d0_epoch adapter_status dma_profile address_width dma_version max_length '
          'gfw_plm gfw_boot gfw_cpuctl feature_plm ss0 ss1 wpr2_hi gfw_result entry_assessment').split()
TRACE = ('flags gate outcome original_command requested_command enabled_command enable_bytes enable_status '
         'restore_before_command restore_requested_command restore_command restore_bytes restore_status '
         'poll_count mmio_reads first_gfw_plm first_gfw_boot first_gfw_cpuctl first_gfw_result '
         'wait_start_lo wait_start_hi wait_elapsed_lo wait_elapsed_hi last_poll_lo last_poll_hi '
         'reset_query_status reset_interface_size reset_interface_version supported_reset_types '
         'request_status completion_status completion_count wait_status request_lo request_hi '
         'completion_lo completion_hi return_lo return_hi reenable_bytes reenable_status reenable_command state_verify').split()
EVENTS = {1:'PrepareBeforeAdapter', 2:'PrepareAfterAdapter', 3:'D0Entry', 4:'FillBeforeWrite',
          5:'AfterEnable', 6:'EntryAssessment', 7:'AfterRestore', 8:'ProbeFinished',
          9:'LaterFill (no replay)', 10:'DMA Flush', 11:'D0Exit', 12:'SurpriseRemoval',
          13:'ReleaseHardware', 14:'QueryStop', 15:'QueryRemove', 16:'BeforeReset', 17:'AfterResetCompletion', 18:'PostResetEntry'}
GATES = {0:'passed', 1:'not requested', 2:'removed', 3:'outside D0 interval', 4:'invalid config',
         5:'memory decode off', 6:'PM unknown', 7:'PMCSR not D0', 8:'no BAR0 mapping',
         9:'BAR changed', 10:'repeated Fill', 11:'no adapter', 12:'cancelled',
         13:'not first prepare', 14:'pre-write record could not be saved', 15:'reset token absent, consumed or unavailable'}
ASSESS = {0:'not assessed', 1:'MMIO inaccessible', 2:'wrong chip', 3:'GFW timeout',
          4:'WPR2 already enabled', 5:'PLM/selectors already unlocked', 6:'candidate entry window',
          7:'FLR capability unconfirmed', 8:'entry cancelled', 9:'configuration changed'}
OUTCOMES = {0:'not completed', 1:'skipped', 2:'enable failed or unverified', 3:'entry blocked',
            4:'candidate entry observed', 5:'MSE restoration FAILED OR UNVERIFIED',
            6:'cancelled', 7:'other Command bits changed; review required',
            8:'reset interface unavailable', 9:'reset request or completion failed',
            10:'reset state verification failed', 11:'reset completed; sampled fields restored; NVIDIA handoff unverified',
            12:'reset token absent, consumed or unavailable; no reset issued'}


def signed(value):
    return struct.unpack('<i', struct.pack('<I', value))[0]


def decode(data):
    if len(data) < 36:
        raise ValueError('Short reset-probe header')
    magic, version, size, cap, count, dropped, seq, lo, hi = struct.unpack_from('<9I', data)
    if (magic, size, cap) != (0x53525547, 348, 32) or version != 1 or not 1 <= count <= cap:
        raise ValueError('Unsupported or invalid reset-probe header')
    if len(data) != 11520 or count != min(seq, cap) or dropped != seq-count:
        raise ValueError('Invalid reset-probe record length/counts')
    load = lo | hi << 32

    def sample(offset):
        values = struct.unpack_from('<87I', data, offset)
        s = dict(zip(FIELDS, values[:44]))
        t = dict(zip(TRACE, values[44:])); s['trace'] = t
        s['event_name'] = EVENTS.get(s['event'], 'unknown')
        s['gate_name'] = GATES.get(s['bar_skip'], 'unknown')
        s['assessment'] = ASSESS.get(s['entry_assessment'], 'unknown')
        t['outcome_name'] = OUTCOMES.get(t['outcome'], 'unknown')
        t['gate_name'] = GATES.get(t['gate'], 'unknown')
        s['gfw_result'] = signed(s['gfw_result']); t['first_gfw_result'] = signed(t['first_gfw_result'])
        s['chipset'] = (s['chip'] & 0x1ff00000) >> 20 if s['valid'] & 64 else None
        s['time_us'] = s['time_lo'] | s['time_hi'] << 32
        s['end_us'] = s['end_lo'] | s['end_hi'] << 32
        s['since_load_us'] = s['time_us'] - load
        s['sample_duration_us'] = s['end_us'] - s['time_us']
        t['wait_elapsed_us'] = t['wait_elapsed_lo'] | t['wait_elapsed_hi'] << 32
        t['finished'] = bool(t['flags'] & 256)
        if s['event'] not in EVENTS or s['sequence'] < 1 or s['time_us'] < load or s['end_us'] < s['time_us']:
            raise ValueError('Invalid reset-probe event/sequence/time')
        if t['flags'] & 8:
            if not t['flags'] & 1 or t['enabled_command'] != t['requested_command'] or t['enable_status'] != 0:
                raise ValueError('Inconsistent enable verification')
            if t['requested_command'] != t['original_command'] | 2:
                raise ValueError('Enable request changed bits other than MSE')
            if t['flags'] & 2 and (not t['flags'] & 4 or t['enable_bytes'] != 2):
                raise ValueError('Enable verification claimed after short write')
        if t['flags'] & 32:
            if not t['flags'] & (2|1024) or t['restore_status'] != 0 or t['restore_command'] != t['restore_requested_command']:
                raise ValueError('Inconsistent restoration verification')
            if t['restore_command'] & 2 != t['original_command'] & 2:
                raise ValueError('Original MSE not restored')
            if (t['restore_before_command'] ^ t['restore_requested_command']) & ~2:
                raise ValueError('Restoration request changed unrelated bits')
            if t['flags'] & 16 and t['restore_bytes'] != 2:
                raise ValueError('Restoration verified after short write')
        if s['entry_assessment'] == 6:
            if (s['event'] not in (6,18) or s['valid'] & 0x3fff != 0x3fff or s['valid'] & 0xc000 or
                    s['gfw_result'] or s['wpr2_hi'] >> 4 or not t['flags'] & 8):
                raise ValueError('Inconsistent candidate entry sample')
            if s['chipset']!=0x174:
                raise ValueError('Corrected candidate has a non-GA104 chipset')
        if t['flags'] & 4096 or t['outcome'] == 11:
            needed = 8|32|512|1024|2048|4096|8192
            if (t['flags'] & needed != needed or t['state_verify'] != 127 or
                    t['request_status'] not in (0,0x103) or t['completion_status'] or
                    t['wait_status'] or t['completion_count'] != 1 or t['reenable_status'] or
                    t['restore_command'] != t['original_command'] or t['flags'] & 64):
                raise ValueError('Inconsistent reset/state restoration success')
            if t['reenable_bytes'] not in (0,2) or t['reenable_command'] != t['original_command'] | 2:
                raise ValueError('Inconsistent post-reset MSE verification')
        return s

    latest = sample(36)
    samples = [sample(36+size*(i+1)) for i in range(count)]
    if latest['sequence'] != seq or [s['sequence'] for s in samples] != list(range(1,count+1)):
        raise ValueError('Inconsistent reset-probe history sequence')
    if count == seq and latest != samples[-1]:
        raise ValueError('Latest differs from retained history')
    t = latest['trace']
    if t['outcome'] == 11:
        pre = next((s for s in samples if s['event'] == 6), None)
        post = next((s for s in samples if s['event'] == 18), None)
        restored = next((s for s in samples if s['event'] == 7), None)
        if (not pre or not post or not restored or pre['entry_assessment'] != 6 or
                post['entry_assessment'] != 6 or pre['chip'] != post['chip'] or
                any(pre[k] != post[k] for k in ('ss0','ss1','feature_plm','wpr2_hi')) or
                restored['command'] != t['original_command']):
            raise ValueError('Reset success lacks matching before/after/restored samples')
    verdict = t['outcome_name'] if t['finished'] else 'INCOMPLETE: no finished probe record'
    return {'magic':magic, 'version':version, 'sample_bytes':size, 'capacity':cap, 'count':count,
            'dropped':dropped, 'sequence':seq, 'load_time_us':load, 'latest':latest, 'samples':samples,
            'verdict':verdict,
            # Retain the old key for saved-record consumers; its scope is only
            # the fixed GURS sample, never whole-device or NVIDIA restoration.
            'reset_and_restored':t['finished'] and t['outcome']==11,
            'sampled_fields_restored':t['finished'] and t['outcome']==11,
            'full_device_state_restored':False,
            'handoff_verified':False,
            'restoration_warning':bool(t['flags']&(2|1024)) and not bool(t['flags']&32)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('record', type=Path); p.add_argument('--json', action='store_true')
    a = p.parse_args()
    try:
        result = decode(a.record.read_bytes())
    except (OSError, ValueError) as e:
        p.error(str(e))
    if a.json:
        print(json.dumps(result,indent=2)); return
    print(f"Reset probe v{result['version']}: {result['count']} retained, {result['dropped']} omitted")
    print('One OS function-level reset; temporary MSE writes; no firmware, GPU DMA or MMIO writes.')
    print('The interface does not identify whether PCIe FLR or an ACPI override performed the reset.')
    samples = result['samples']
    if samples[-1]['sequence'] != result['sequence']:
        samples = [*samples,result['latest']]
    for s in samples:
        cmd = f"0x{s['command']:04x}" if s['valid'] & 2 else 'unknown'
        print(f"{s['sequence']:3} cycle={s['cycle']} epoch={s['d0_epoch']} +{s['since_load_us']}us "
              f"{s['event_name']}: Command={cmd}; {s['assessment']}")
        if s['event'] in (6,18):
            print(f"    Chip={s['chip']:08x} GFW={s['gfw_result']} PLM={s['feature_plm']:08x} "
                  f"SS0={s['ss0']:08x} SS1={s['ss1']:08x} WPR2={s['wpr2_hi']:08x}")
    t=result['latest']['trace']
    print(f"Probe result: {result['verdict']}")
    print(f"Reset query={t['reset_query_status']:08x} interface v{t['reset_interface_version']} "
          f"size={t['reset_interface_size']} types={t['supported_reset_types']:08x}")
    print(f"Request={t['request_status']:08x} completion={t['completion_status']:08x} "
          f"count={t['completion_count']} wait={t['wait_status']:08x} verify={t['state_verify']:02x}")
    print(f"Command original={t['original_command']:04x} enabled={t['enabled_command']:04x} "
          f"restored={t['restore_command']:04x}; flags={t['flags']:04x}")
    if result['restoration_warning']:
        print('WARNING: original MSE restoration was not verified. Stop and preserve the record.')
    print('Handoff requires separate current NVIDIA Status OK, problem 0, driver query and display checks.')


if __name__ == '__main__':
    main()
