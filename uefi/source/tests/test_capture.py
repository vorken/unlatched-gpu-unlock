# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
"""Host-only recording-format tests; synthetic files are not hardware evidence."""
from pathlib import Path
import hashlib,importlib.util,json
S=Path(__file__).resolve().parents[1];O=S.parent/'verification/capture-check';O.mkdir(exist_ok=True)
spec=importlib.util.spec_from_file_location('capture',S/'Check-Capture.py');module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
good=('UR3 LOGGING-ONLY diagnostic; no GPU unlock or DMA.\nRUN00\nsynthetic fixture, no hardware evidence\n'
      'LOGCHECK allocated CPU buffers=5 status=0; these are not DMA mappings.\n'+
      ''.join(f'LOGCHECK sequence={i:03} payload='+'0123456789abcdef'*4+'\n' for i in range(420))+module.LOGCHECK_END).encode()
full=('GA104 UEFI ROOT UNLOCK UR3 - experimental manual candidate\nsynthetic host fixture\n'+
      ''.join(f'UR2 granted and verified piece {i}/49\n' for i in range(1,50))+
      'engine result=0 flrs=1 mmio_writes=1440 live_suballocations=0 fault=0 retained=0 quiesced=1\n'+
      ''.join(f'UR2 revoked and verified piece {i}/49\n' for i in range(1,50))+
      ''.join(f'UR2 unmapped and absence verified piece {i}/49\n' for i in range(1,50))+
      'cleanup status=0 confirmed=1\n'+module.UNLOCK_END).encode()
cases=[]
for name,data,reference,kind,accept in [
 ('logcheck',good,good,'logcheck',True),('unlock',full,full,'unlock',True),
 ('wrong-hash',good,full,'logcheck',False),('truncated',good[:-1],good,'logcheck',False),
 ('extra',good+b'x',good,'logcheck',False),('binary-tail',good[:-86]+bytes([0xa5])*86,good,'logcheck',False),
 ('binary-own-hash',good[:-86]+bytes([0xa5])*86,good[:-86]+bytes([0xa5])*86,'logcheck',False),
 ('missing-sequence',good.replace(b'sequence=010',b'sequence=011'),good.replace(b'sequence=010',b'sequence=011'),'logcheck',False),
 ('failed-engine',full.replace(b'engine result=0',b'engine result=5'),full.replace(b'engine result=0',b'engine result=5'),'unlock',False),
 ('missing-revoke',full.replace(b'revoked and verified piece 7/49',b'revoked and verified piece 8/49'),full.replace(b'revoked and verified piece 7/49',b'revoked and verified piece 8/49'),'unlock',False),
]:
 p=O/(name+'.txt');p.write_bytes(data)
 try:result=module.verify(p,len(reference),hashlib.sha256(reference).hexdigest(),kind);passed=True
 except ValueError:passed=False
 assert passed==accept,name;cases.append({'case':name,'expected_accept':accept,'matched':True})
for count,digest in [(0,'0'*64),(1024*1024+1,'0'*64),(len(good),'z'*64)]:
 try:module.verify(O/'logcheck.txt',count,digest,'logcheck')
 except ValueError:cases.append({'invalid_reference':True,'matched':True})
 else:raise AssertionError('invalid reference admitted')
(O/'RESULT.json').write_text(json.dumps({'passed':True,'synthetic_only':True,'cases':cases},indent=2)+'\n')
print('UR3 offline screen-reference checker: 13 synthetic positive/negative cases PASS.')
