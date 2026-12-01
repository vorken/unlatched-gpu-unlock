# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
"""Verify a later Windows copy against length/SHA256 taken from the EFI screen.

Read-only. The reference MUST come from the final screen, not from the file
being checked. A match is a recording check, not a tensor-rate measurement.
"""
from pathlib import Path
import argparse,hashlib,json,re
CAPACITY=1024*1024
LOGCHECK_END='UR3 LOGCHECK terminal: CPU/filesystem only; no GPU unlock; immutable source.'.ljust(85,'.')+'\n'
UNLOCK_END='UR3 final-pre-close status=0 attempted=1 engine=0 cleanup=1; final file checks remain\n'

def verify(path,expected_bytes,expected_sha256,kind):
    digest=expected_sha256.strip().lower()
    if not re.fullmatch('[0-9a-f]{64}',digest):raise ValueError('Expected SHA256 must be 64 hex digits from the final screen')
    if not 0<expected_bytes<=CAPACITY:raise ValueError('Expected byte count is outside the bounded transcript size')
    path=Path(path)
    if path.stat().st_size!=expected_bytes:raise ValueError('File size differs from the final screen')
    data=path.read_bytes()
    if len(data)!=expected_bytes or hashlib.sha256(data).hexdigest()!=digest:raise ValueError('File bytes differ from the final screen SHA256')
    if any(c not in (9,10,13) and not 32<=c<=126 for c in data):raise ValueError('Non-text bytes in recording')
    text=data.decode('ascii');lines=text.splitlines()
    if kind=='logcheck':
        if not text.startswith('UR3 LOGGING-ONLY diagnostic; no GPU unlock or DMA.\nRUN'):raise ValueError('Missing log-only identity')
        if 'LOGCHECK allocated CPU buffers=5 status=0; these are not DMA mappings.' not in lines:raise ValueError('CPU buffer diagnostic did not complete')
        seq=[int(m.group(1)) for line in lines if (m:=re.fullmatch(r'LOGCHECK sequence=(\d{3}) payload=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef',line))]
        if seq!=list(range(420)) or not text.endswith(LOGCHECK_END):raise ValueError('Incomplete logging-only sequence or final record')
        engine=False
    elif kind=='unlock':
        if lines.count('GA104 UEFI ROOT UNLOCK UR3 - experimental manual candidate')!=1:raise ValueError('Missing or duplicate UR3 identity')
        if not text.endswith(UNLOCK_END) or text.count('UR3 final-pre-close ')!=1:raise ValueError('Final engine/cleanup record is absent, failed or duplicated')
        reports=[line for line in lines if re.fullmatch(r'engine result=0 flrs=1 mmio_writes=[1-9][0-9]* live_suballocations=0 fault=0 retained=0 quiesced=1',line)]
        if len(reports)!=1 or lines.count('cleanup status=0 confirmed=1')!=1:raise ValueError('Recorded engine/cleanup conditions did not pass')
        # The unchanged UR2 transport intentionally retains its native labels.
        for name in ['granted and verified','revoked and verified','unmapped and absence verified']:
            seq=[int(m.group(1)) for line in lines if (m:=re.fullmatch('UR2 '+name+r' piece (\d+)/49',line))]
            if seq!=list(range(1,50)):raise ValueError('Incomplete '+name+' sequence')
        engine=True
    else:raise ValueError('Unknown capture kind')
    return {'passed':True,'kind':kind,'bytes':len(data),'sha256':digest,'recorded_engine_cleanup_success':engine,
            'reference_requires_final_screen':True,'windows_handoff_or_tensor_rate_proven':False}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture');parser.add_argument('--kind',required=True,choices=['logcheck','unlock'])
    parser.add_argument('--expected-bytes',required=True,type=int)
    parser.add_argument('--expected-sha256',required=True,help='Copy this from the final EFI screen')
    args=parser.parse_args()
    try:result=verify(args.capture,args.expected_bytes,args.expected_sha256,args.kind)
    except (OSError,ValueError) as error:
        print(json.dumps({'passed':False,'reason':str(error)}));return 1
    print(json.dumps(result,indent=2));return 0
if __name__=='__main__':raise SystemExit(main())
