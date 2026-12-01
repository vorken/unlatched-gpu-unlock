# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import os, subprocess, hashlib, json, re, shutil
S=Path(__file__).resolve().parent; K=S.parent; R=K.parent; T=Path(os.environ['UNLATCHED_TOOLCHAIN'])
O=K/'verification/bootstrap-review-final';O.mkdir(exist_ok=True)
env=os.environ.copy();env['PATH']=str(T/'bin')+os.pathsep+env.get('PATH','');env['ASAN_OPTIONS']='detect_leaks=0'
flags=['-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-Wno-macro-redefined','-D__KERNEL__','-fshort-wchar',
 '-I',S/'compat','-I',S,'-I',S/'deps/edk2/MdePkg/Include','-I',S/'deps/edk2/MdePkg/Include/X64']
records=[]
def run(name,args,negative=False):
 p=subprocess.run(list(map(str,args)),capture_output=True,env=env,timeout=60);data=p.stdout+p.stderr;(O/(name+'.log')).write_bytes(data)
 assert b'ERROR: AddressSanitizer' not in data,(name,data[-2000:])
 assert (p.returncode!=0 and b'line' in data) if negative else p.returncode==0,(name,p.returncode,data[-2000:])
 records.append(dict(name=name,exit=p.returncode,behavioral_rejection=negative,sha256=hashlib.sha256(data).hexdigest()));return data
for opt in ['-Os','-O1']:
 exe=O/('bootstrap'+opt+'.exe')
 run(opt+'-build',[T/'bin/clang.exe',*flags,opt,'-g','-fsanitize=address','-fno-omit-frame-pointer',S/'tests/test_bootstrap.c','-o',exe])
 data=run(opt,[exe]);(O/'OPTION.bin').write_bytes(bytes.fromhex(re.search(b'OPTION_HEX=([0-9a-f]+)',data)[1].decode()))
mutants=[
 ('last-budget-retry','bank.used+1<UA_MAX','TRUE'),
 ('budget-bypass','if(!bank.enabled || bank.used>=UA_MAX || bank.outcome==UA_FAILED)','if(FALSE)'),
 ('foreign-next','if(s==EFI_SUCCESS && next!=BootId)return EFI_ACCESS_DENIED;','if(FALSE)return EFI_ACCESS_DENIED;'),
 ('wrong-child','loaded->DeviceHandle!=source.handle','FALSE'),
 ('wrong-session-option','return !memcmp(b+at+4,options,24);','return TRUE;'),
 ('queue-before-handoff','s=BootQueue(bank.used+1<UA_MAX);','s=EFI_SUCCESS;'),
 ('queue-readback','return s!=EFI_SUCCESS?s:(!memcmp(check,data,size)?EFI_SUCCESS:EFI_COMPROMISED_DATA);','return EFI_SUCCESS;'),
]
for name,before,after in mutants:
 d=O/'mutants'/name;(d/'tests').mkdir(parents=True)
 text=(S/'bootstrap.c').read_text();assert text.count(before)==1,(name,text.count(before))
 (d/'bootstrap.c').write_text(text.replace(before,after));shutil.copyfile(S/'tests/test_bootstrap.c',d/'tests/test_bootstrap.c')
 exe=d/'model.exe';run(name+'-build',[T/'bin/clang.exe','-I',d,*flags,'-O1',d/'tests/test_bootstrap.c','-o',exe]);run(name,[exe],True)
result=dict(passed=True,asan_executions=2,native_behavioral_mutants_rejected=len(mutants),all_platform_calls_mocked=True,records=records)
(O/'RESULT.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({k:v for k,v in result.items() if k!='records'},indent=2))
