# SPDX-License-Identifier: GPL-2.0-only
"""Generate exact comparison arrays from three local, hash-pinned A15 PE images.

No download, flash, firmware-variable access, profile bypass or deployment.
Generated proprietary comparison bytes stay local and are excluded from source archives.
"""
import argparse,hashlib,json,struct
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def generate(paths,output):
    if output.exists():raise FileExistsError('Preserve existing generated fingerprints; use a new output')
    profile=json.loads((ROOT/'BIOS-PROFILE.json').read_text())
    pieces=['/* Generated locally from hash-pinned A15 inputs; do not redistribute. */','#pragma once']
    for pin,path in zip(profile['modules'],paths):
        data=path.read_bytes()
        if hashlib.sha256(data).hexdigest()!=pin['pe_sha256']:raise ValueError('Wrong BIOS module: '+pin['module'])
        def u16(n):return struct.unpack_from('<H',data,n)[0]
        def u32(n):return struct.unpack_from('<I',data,n)[0]
        if data[:2]!=b'MZ':raise ValueError('Expected PE image')
        pe=u32(0x3c)
        if data[pe:pe+4]!=b'PE\0\0' or u16(pe+4)!=0x8664:raise ValueError('Expected x64 PE')
        opt=pe+24;count=u16(pe+6);sections=opt+u16(pe+20)
        if not 0<count<=64 or u16(opt)!=0x20b or u32(opt+56)!=pin['image_size']:raise ValueError('Wrong PE geometry')
        matches=[]
        for i in range(count):
            at=sections+40*i
            if data[at:at+8].rstrip(b'\0')==b'.text':matches.append((u32(at+8),u32(at+12),u32(at+16),u32(at+20)))
        if len(matches)!=1:raise ValueError('Expected one text section')
        size,rva,raw_size,raw=matches[0]
        if size!=pin['code_bytes'] or rva!=pin['code_rva'] or raw_size<size or raw+size>len(data):raise ValueError('Wrong code geometry')
        code=data[raw:raw+size]
        if hashlib.sha256(code).hexdigest()!=pin['code_sha256']:raise ValueError('Code fingerprint differs')
        pieces.extend([f"#define {pin['prefix']}_RVA {rva:#x}",f"#define {pin['prefix']}_IMAGE_SIZE {pin['image_size']:#x}",f"static const UINT8 {pin['array']}[]={{"])
        pieces.extend(','.join(f'0x{x:02x}' for x in code[j:j+24])+',' for j in range(0,len(code),24))
        pieces.append('};')
    output.parent.mkdir(parents=True,exist_ok=True)
    with output.open('x',encoding='utf-8',newline='\n') as f:f.write('\n'.join(pieces)+'\n')
if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pci-bus',required=True,type=Path);ap.add_argument('--iommu',required=True,type=Path);ap.add_argument('--root-bridge',required=True,type=Path)
    ap.add_argument('--output',type=Path,default=ROOT/'source/observer/bios_fingerprints.h')
    a=ap.parse_args();generate([a.pci_bus,a.iommu,a.root_bridge],a.output)
    print('Generated local exact A15 code comparisons. No firmware or boot settings changed.')
