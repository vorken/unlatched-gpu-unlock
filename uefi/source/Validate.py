# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
"""Host validation only; output confined to this candidate's verification/."""
from pathlib import Path
import subprocess,sys,json,hashlib,os
S=Path(__file__).resolve().parent; KIT=S.parent; ROOT=KIT.parent
CLANG=Path(os.environ['UNLATCHED_TOOLCHAIN'])/'bin/clang.exe'
OUT=KIT/'verification'; OUT.mkdir(exist_ok=True)
# The saved nvflash file is an NVGI container, not NV_PROM_DATA. This is a
# HOST-ONLY fixture extraction; production always reads the board's PROM.
rom=Path(os.environ['UNLATCHED_VBIOS']).read_bytes()
assert hashlib.sha256(rom).hexdigest()=='5662f40527e90201c24d88316af57fbb47df84f423596dab2a95e356672c26ac'
assert rom[:4]==b'NVGI' and rom[0x9400:0x9402]==b'\x55\xaa'
prom=rom[0x9400:]
assert len(prom)<=1024*1024
fixture=OUT/'PROM-fixture.bin'
fixture.write_bytes(prom+bytes(1024*1024-len(prom)))
def run(name,cmd):
    p=subprocess.run(list(map(str,cmd)),cwd=S,capture_output=True,text=True)
    (OUT/(name+'.log')).write_text(p.stdout+p.stderr,encoding='utf-8')
    print(p.stdout+p.stderr,end='',flush=True)
    if p.returncode:raise SystemExit(f'{name}: exit {p.returncode}')
flags=['-std=c11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-Wno-macro-redefined',
       '-I','deps/edk2/MdePkg/Include','-I','deps/edk2/MdePkg/Include/X64']
core=['port.c','compat.c','vendor/unlock_610.c','vendor/prep_610.c','vendor/layout_610.c','vendor/vbios_610.c','vendor/gfw_eval.c']
exe=OUT/'test_integration.exe'
run('integration-build',[CLANG,*flags,'-D__KERNEL__','-DGU_UEFI_PORT','-I','compat','tests/test_integration.c',*core,'-o',exe])
run('integration',[exe,fixture,KIT/'payload/ASSETS'])
app=OUT/'test_application.exe'
run('application-build',[CLANG,*flags,'-D__KERNEL__','-I','compat','tests/test_auto_application.c','-o',app])
run('application',[app])
io=OUT/'test_io.exe'
run('io-build',[CLANG,*flags,'-D__KERNEL__','-DGU_AUTO_BUILD','-I','compat','tests/test_auto_io.c','format.c','sha256.c','-o',io])
run('io',[io,KIT/'payload/ASSETS'])
for name in ['test_permission','test_root_bridge']:
    exe=OUT/(name+'.exe')
    run(name+'-build',[CLANG,*flags,'-I','observer','tests/observer/'+name+'.c','-o',exe])
    run(name,[exe])
print('Production integration, automatic application/I/O and observer models passed.')
