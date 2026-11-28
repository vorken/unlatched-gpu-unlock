# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Decode a saved GpuUnlockObserver Record blob offline; never accesses a device."""
from pathlib import Path
import argparse
import json
import struct

EVENTS = {
    1: 'PrepareHardware', 2: 'D0Entry', 3: 'D0EntryPostInterruptsEnabled',
    4: 'SelfManagedIoInit', 5: 'SelfManagedIoRestart', 6: 'D0Exit',
    7: 'SurpriseRemoval', 8: 'ReleaseHardware', 9: 'QueryStop', 10: 'QueryRemove',
    11: 'Delayed100ms', 12: 'Delayed1s', 13: 'Delayed5s',
    14: 'SelfManagedIoSuspend', 15: 'SelfManagedIoFlush', 16: 'SelfManagedIoCleanup',
}
SKIPS = {0: 'sampled', 1: 'not requested', 2: 'removed', 3: 'not in D0 callback interval',
         4: 'invalid configuration/capabilities', 5: 'memory decoding disabled',
         6: 'PM state unknown', 7: 'PMCSR not D0', 8: 'no BAR0 mapping', 9: 'BAR0 changed',
         10: 'delayed configuration-only snapshot; no MMIO power hold'}
FIELDS = ('sequence cycle event power_state time_lo time_hi end_lo end_hi valid flags '
          'bus_status map_status identity command pci_status bar0 bar1 bar2 bar3 bar4 bar5 '
          'pm_offset pmcsr pcie_offset pcie_device_caps chip bar_skip read_failure_offset '
          'previous_write_status').split()
V2_FIELDS = FIELDS + 'd0_epoch async_due_ms async_elapsed_lo async_elapsed_hi async_status'.split()


def decode(data):
    if len(data) < 32:
        raise ValueError('Observer record is shorter than its header')
    version, size, capacity, count, dropped, sequence, lo, hi = struct.unpack_from('<8I', data)
    layouts = {1: (116, FIELDS), 2: (136, V2_FIELDS)}
    if version not in layouts or size != layouts[version][0] or capacity != 32 or not 1 <= count <= capacity:
        raise ValueError('Unsupported or invalid observer record header')
    expected = 32 + size * (capacity + 1)
    if len(data) != expected:
        raise ValueError(f'Expected {expected} bytes for version {version}; received {len(data)}')
    fields = layouts[version][1]
    load_time = lo | hi << 32

    def sample(offset):
        result = dict(zip(fields, struct.unpack_from(f'<{len(fields)}I', data, offset)))
        result['event_name'] = EVENTS.get(result['event'], 'unknown')
        result['bar_action'] = SKIPS.get(result['bar_skip'], 'unknown')
        result['time_us'] = result['time_lo'] | result['time_hi'] << 32
        result['end_us'] = result['end_lo'] | result['end_hi'] << 32
        result['since_load_us'] = result['time_us'] - load_time
        result['sample_duration_us'] = result['end_us'] - result['time_us']
        if version == 2:
            result['async_elapsed_us'] = result['async_elapsed_lo'] | result['async_elapsed_hi'] << 32
        return result

    latest = sample(32)
    if latest['sequence'] != sequence:
        raise ValueError('Latest sample does not match header sequence')
    return {'version': version, 'sample_bytes': size, 'capacity': capacity, 'count': count,
            'dropped': dropped, 'sequence': sequence, 'load_time_us': load_time,
            'latest': latest, 'samples': [sample(32 + size * (i + 1)) for i in range(count)]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('record', type=Path, help='Raw bytes exported from the Record REG_BINARY value')
    parser.add_argument('--json', action='store_true', help='Show all fields as JSON')
    args = parser.parse_args()
    try:
        result = decode(args.record.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    if args.json:
        print(json.dumps(result, indent=2))
        return
    print(f"Observer v{result['version']}: {result['count']} retained, {result['dropped']} omitted; latest sequence {result['sequence']}")
    print('Times are monotonic microseconds since observer context creation. Capture end excludes registry persistence.')
    print('Callbacks belong to this lower filter; none proves NVIDIA has completed initialization.')
    if result['version'] == 2:
        print('Delayed samples read PCI configuration only. Due times are relative to self-managed I/O start; actual elapsed time is recorded.')
    samples = result['samples']
    if samples[-1]['sequence'] != result['latest']['sequence']:
        samples = [*samples, result['latest']]
    for s in samples:
        valid = s['valid']
        command = f"0x{s['command']:04x}" if valid & 2 else 'unavailable'
        pm = f"0x{s['pmcsr']:04x}" if valid & 16 else 'unavailable'
        bar = f"0x{s['bar0']:08x}" if valid & 8 else 'unavailable'
        chip = f"0x{s['chip']:08x}" if valid & 64 else 'not sampled'
        timing = (f" epoch={s['d0_epoch']} due={s['async_due_ms']}ms actual={s['async_elapsed_us']}us "
                  f"async-status=0x{s['async_status']:08x}" if result['version'] == 2 else '')
        print(f"{s['sequence']:4} cycle={s['cycle']} +{s['since_load_us']}us {s['event_name']}: "
              f"Command={command} PMCSR={pm} BAR0={bar} Chip={chip} ({s['bar_action']}); "
              f"valid=0x{valid:02x} flags=0x{s['flags']:02x} previous-write=0x{s['previous_write_status']:08x}{timing}")


if __name__ == '__main__':
    main()
