# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved GpuUnlockMseProbe record; reads files only."""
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
         'wait_start_lo wait_start_hi wait_elapsed_lo wait_elapsed_hi last_poll_lo last_poll_hi').split()
EVENTS = {1:'PrepareBeforeAdapter', 2:'PrepareAfterAdapter', 3:'D0Entry', 4:'FillBeforeWrite',
          5:'AfterEnable', 6:'EntryAssessment', 7:'AfterRestore', 8:'ProbeFinished',
          9:'LaterFill (no replay)', 10:'DMA Flush', 11:'D0Exit', 12:'SurpriseRemoval',
          13:'ReleaseHardware', 14:'QueryStop', 15:'QueryRemove'}
GATES = {0:'passed', 1:'not requested', 2:'removed', 3:'outside D0 interval', 4:'invalid config',
         5:'memory decode off', 6:'PM unknown', 7:'PMCSR not D0', 8:'no BAR0 mapping',
         9:'BAR changed', 10:'repeated Fill', 11:'no adapter', 12:'cancelled',
         13:'not first prepare', 14:'pre-write record could not be saved'}
ASSESS = {0:'not assessed', 1:'MMIO inaccessible', 2:'wrong chip', 3:'GFW timeout',
          4:'WPR2 already enabled', 5:'PLM/selectors already unlocked', 6:'candidate entry window',
          7:'FLR capability unconfirmed', 8:'entry cancelled', 9:'configuration changed'}
OUTCOMES = {0:'not completed', 1:'skipped', 2:'enable failed or unverified', 3:'entry blocked',
            4:'candidate entry observed', 5:'MSE restoration FAILED OR UNVERIFIED',
            6:'cancelled', 7:'other Command bits changed; review required'}


def signed(value):
    return struct.unpack('<i', struct.pack('<I', value))[0]


def decode(data):
    if len(data) < 36:
        raise ValueError('Short MSE header')
    magic, version, size, cap, count, dropped, seq, lo, hi = struct.unpack_from('<9I', data)
    if (magic, size, cap) != (0x534d5547, 276, 32) or version not in (1,2) or not 1 <= count <= cap:
        raise ValueError('Unsupported or invalid MSE header')
    if len(data) != 9144 or count != min(seq, cap) or dropped != seq-count:
        raise ValueError('Invalid MSE record length/counts')
    load = lo | hi << 32

    def sample(offset):
        values = struct.unpack_from('<69I', data, offset)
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
            raise ValueError('Invalid MSE event/sequence/time')
        if t['flags'] & 8:
            if not t['flags'] & 1 or t['enabled_command'] != t['requested_command'] or t['enable_status'] != 0:
                raise ValueError('Inconsistent enable verification')
            if t['requested_command'] != t['original_command'] | 2:
                raise ValueError('Enable request changed bits other than MSE')
            if t['flags'] & 2 and (not t['flags'] & 4 or t['enable_bytes'] != 2):
                raise ValueError('Enable verification claimed after short write')
        if t['flags'] & 32:
            if not t['flags'] & 2 or t['restore_status'] != 0 or t['restore_command'] != t['restore_requested_command']:
                raise ValueError('Inconsistent restoration verification')
            if t['restore_command'] & 2 != t['original_command'] & 2:
                raise ValueError('Original MSE not restored')
            if (t['restore_before_command'] ^ t['restore_requested_command']) & ~2:
                raise ValueError('Restoration request changed unrelated bits')
            if t['flags'] & 16 and t['restore_bytes'] != 2:
                raise ValueError('Restoration verified after short write')
        if s['entry_assessment'] == 6:
            if (s['event'] != 6 or s['valid'] & 0x3fff != 0x3fff or s['valid'] & 0xc000 or
                    s['gfw_result'] or s['wpr2_hi'] >> 4 or not t['flags'] & 8):
                raise ValueError('Inconsistent candidate entry sample')
            if version==2 and s['chipset']!=0x174:
                raise ValueError('Corrected candidate has a non-GA104 chipset')
        if t['finished'] and t['outcome'] == 4 and (not t['flags'] & 8 or
                t['flags'] & 2 and not t['flags'] & 32):
            raise ValueError('Completed candidate without verified enable/restoration')
        return s

    latest = sample(36)
    samples = [sample(36+size*(i+1)) for i in range(count)]
    if latest['sequence'] != seq or [s['sequence'] for s in samples] != list(range(1,count+1)):
        raise ValueError('Inconsistent MSE history sequence')
    if count == seq and latest != samples[-1]:
        raise ValueError('Latest differs from retained history')
    t = latest['trace']
    verdict = t['outcome_name'] if t['finished'] else 'INCOMPLETE: no finished probe record'
    return {'magic':magic, 'version':version, 'sample_bytes':size, 'capacity':cap, 'count':count,
            'dropped':dropped, 'sequence':seq, 'load_time_us':load, 'latest':latest, 'samples':samples,
            'verdict':verdict, 'candidate_and_restored':t['finished'] and t['outcome']==4,
            'restoration_warning':bool(t['flags']&2) and not bool(t['flags']&32)}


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
    print(f"MSE probe v{result['version']}: {result['count']} retained, {result['dropped']} omitted; latest sequence {result['sequence']}")
    if result['version']==1:
        print('LEGACY record: driver 0.7 had an incorrect chipset guard. This is not a corrected 0.7.1 result.')
    print('Temporary 16-bit PCI Command writes. No reset, firmware, GPU DMA or MMIO writes.')
    print('Sticky summary describes the first startup experiment, not current GPU readiness or an unlock.')
    samples = result['samples']
    if samples[-1]['sequence'] != result['sequence']:
        samples = [*samples,result['latest']]
    for s in samples:
        cmd = f"0x{s['command']:04x}" if s['valid']&2 else 'unknown'
        print(f"{s['sequence']:3} cycle={s['cycle']} epoch={s['d0_epoch']} +{s['since_load_us']}us "
              f"{s['event_name']}: Command={cmd}; {s['assessment']}; valid=0x{s['valid']:04x}")
        if s['event']==6:
            chip = f"0x{s['chip']:08x}" if s['valid']&64 else 'not sampled'
            chipset = f"0x{s['chipset']:03x}" if s['chipset'] is not None else 'not sampled'
            print(f"    Chip={chip}; chipset={chipset} (GA104 expects 0x174)")
            if s['valid']&256:
                print(f"    GFW={s['gfw_result']} PLM=0x{s['gfw_plm']:08x} "
                      f"BOOT=0x{s['gfw_boot']:08x} CPUCTL=0x{s['gfw_cpuctl']:08x}")
            else:
                print('    No complete GFW sample; see raw JSON for partial reads.')
            if s['valid']&2048:
                print(f"    feature-PLM=0x{s['feature_plm']:08x} SS0=0x{s['ss0']:08x} "
                      f"SS1=0x{s['ss1']:08x} WPR2-HI=0x{s['wpr2_hi']:08x}")
            else:
                print('    No complete feature/WPR2 sample; see raw JSON for partial reads.')
    t=result['latest']['trace']
    print(f"Probe result: {result['verdict']}; gate={t['gate_name']}")
    print(f"Enable: original=0x{t['original_command']:08x} requested=0x{t['requested_command']:08x} "
          f"readback=0x{t['enabled_command']:08x} bytes={t['enable_bytes']} status=0x{t['enable_status']:08x}")
    if t['flags']&2:
        print(f"Restore: requested=0x{t['restore_requested_command']:08x} readback=0x{t['restore_command']:08x} "
              f"bytes={t['restore_bytes']} status=0x{t['restore_status']:08x} flags=0x{t['flags']:03x}")
    else:
        print(f"Restore: not required (no Command write attempted); flags=0x{t['flags']:03x}")
    print(f"GFW polls={t['poll_count']} elapsed={t['wait_elapsed_us']}us; actual MMIO reads={t['mmio_reads']}")
    if result['restoration_warning']:
        print('WARNING: the driver attempted a PCI write and did not verify MSE restoration. Stop further tests and report the record.')


if __name__ == '__main__':
    main()
