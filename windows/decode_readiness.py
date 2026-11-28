# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved reset-free GpuUnlockReadiness record; file access only."""
from pathlib import Path
import argparse
import json
import struct

FIELDS = ('sequence cycle event power_state time_lo time_hi end_lo end_hi valid flags '
          'bus_status map_status identity command pci_status bar0 bar1 bar2 bar3 bar4 bar5 '
          'pm_offset pmcsr pcie_offset pcie_device_caps chip bar_skip read_failure_offset '
          'previous_write_status d0_epoch adapter_status dma_profile address_width dma_version max_length '
          'gfw_plm gfw_boot gfw_cpuctl feature_plm ss0 ss1 wpr2_hi gfw_result entry_assessment').split()
EVENTS = {1: 'PrepareBeforeAdapter', 2: 'PrepareAfterAdapter', 3: 'D0Entry', 4: 'DMA Fill entry',
          5: 'DMA Flush', 6: 'D0Exit', 7: 'SurpriseRemoval', 8: 'ReleaseHardware',
          9: 'QueryStop', 10: 'QueryRemove'}
SKIPS = {0: 'sampled', 1: 'not requested', 2: 'removed', 3: 'outside D0 interval',
         4: 'invalid config', 5: 'memory decode off', 6: 'PM state unknown',
         7: 'PMCSR not D0', 8: 'no usable BAR0 mapping', 9: 'BAR0 changed',
         10: 'repeated Fill; first observation retained', 11: 'no adapter'}
ASSESSMENTS = {0: 'not assessed', 1: 'MMIO inaccessible', 2: 'unexpected chip',
               3: 'GFW not ready at this instant', 4: 'WPR2 already enabled',
               5: 'selectors already unlocked', 6: 'candidate entry window observed',
               7: 'PCIe FLR capability unconfirmed'}


def decode(data):
    if len(data) < 36:
        raise ValueError('Short readiness header')
    magic, version, size, cap, count, dropped, seq, lo, hi = struct.unpack_from('<9I', data)
    if (magic, version, size, cap) != (0x44525547, 1, 176, 32) or not 1 <= count <= cap:
        raise ValueError('Unsupported or invalid readiness header')
    if len(data) != 36 + size * (cap + 1):
        raise ValueError('Invalid readiness record length')
    if count != min(seq, cap) or dropped != seq - count:
        raise ValueError('Inconsistent readiness history counts')
    load = lo | hi << 32

    def sample(offset):
        s = dict(zip(FIELDS, struct.unpack_from('<44I', data, offset)))
        s['event_name'] = EVENTS.get(s['event'], 'unknown')
        s['bar_action'] = SKIPS.get(s['bar_skip'], 'unknown')
        s['assessment'] = ASSESSMENTS.get(s['entry_assessment'], 'unknown')
        s['gfw_result'] = struct.unpack('<i', struct.pack('<I', s['gfw_result']))[0]
        s['time_us'] = s['time_lo'] | s['time_hi'] << 32
        s['end_us'] = s['end_lo'] | s['end_hi'] << 32
        s['since_load_us'] = s['time_us'] - load
        s['sample_duration_us'] = s['end_us'] - s['time_us']
        if s['sequence'] < 1 or s['time_us'] < load or s['end_us'] < s['time_us']:
            raise ValueError('Invalid sample sequence/time')
        if s['entry_assessment'] == 6 and (s['event'] != 4 or s['bar_skip'] != 0 or
                                         s['valid'] & 0xfff != 0xfff or s['gfw_result'] != 0 or
                                         s['wpr2_hi'] >> 4 or s['valid'] & 4096):
            raise ValueError('Inconsistent candidate observation')
        return s

    latest = sample(36)
    samples = [sample(36 + size * (i + 1)) for i in range(count)]
    if latest['sequence'] != seq or [s['sequence'] for s in samples] != list(range(1, count + 1)):
        raise ValueError('Inconsistent sample sequence')
    if seq == count and latest != samples[-1]:
        raise ValueError('Latest sample does not match retained history')
    return {'magic': magic, 'version': version, 'sample_bytes': size, 'count': count,
            'capacity': cap, 'dropped': dropped, 'sequence': seq, 'load_time_us': load,
            'latest': latest, 'samples': samples}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('record', type=Path)
    p.add_argument('--json', action='store_true')
    a = p.parse_args()
    try:
        result = decode(a.record.read_bytes())
    except (OSError, ValueError) as e:
        p.error(str(e))
    if a.json:
        print(json.dumps(result, indent=2))
        return
    print(f"Readiness v1: {result['count']} retained, {result['dropped']} omitted; latest sequence {result['sequence']}")
    print('Adapter acquisition only. No reset, buffers, GPU DMA, firmware or device writes.')
    print('Times are monotonic since context creation; capture duration excludes registry persistence.')
    print('A candidate is entry evidence only; actual cold power-cycle provenance must be supplied separately.')
    samples = result['samples']
    if samples[-1]['sequence'] != result['sequence']:
        samples = [*samples, result['latest']]
    for s in samples:
        cmd = f"0x{s['command']:04x}" if s['valid'] & 2 else 'unknown'
        pm = f"0x{s['pmcsr']:04x}" if s['valid'] & 16 else 'unknown'
        print(f"{s['sequence']:3} cycle={s['cycle']} epoch={s['d0_epoch']} +{s['since_load_us']}us "
              f"{s['event_name']}: Command={cmd} PMCSR={pm} adapter=0x{s['adapter_status']:08x}; "
              f"MMIO={s['bar_action']}; {s['assessment']}; valid=0x{s['valid']:04x}")
        if s['valid'] & 64:
            print(f"    chip=0x{s['chip']:08x} GFW={s['gfw_result']} PLM=0x{s['gfw_plm']:08x} "
                  f"BOOT=0x{s['gfw_boot']:08x} CPUCTL=0x{s['gfw_cpuctl']:08x}")
        if s['valid'] & 256:
            print(f"    feature-PLM=0x{s['feature_plm']:08x} SS0=0x{s['ss0']:08x} "
                  f"SS1=0x{s['ss1']:08x} WPR2-HI=0x{s['wpr2_hi']:08x}")


if __name__ == '__main__':
    main()
