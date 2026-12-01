# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import os,json,re,subprocess,hashlib,shutil
S=Path(__file__).resolve().parent;K=S.parent;R=K.parent;T=Path(os.environ['UNLATCHED_TOOLCHAIN'])
O=K/'verification/auto-review';O.mkdir(exist_ok=True)
env=os.environ.copy();env['PATH']=str(T/'bin')+os.pathsep+env.get('PATH','');env['ASAN_OPTIONS']='detect_leaks=0'
flags=['-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-Wno-macro-redefined','-D__KERNEL__','-fshort-wchar',
 '-I',S/'compat','-I',S,'-I',S/'deps/edk2/MdePkg/Include','-I',S/'deps/edk2/MdePkg/Include/X64']
records=[]
def run(name,args,negative=False):
 p=subprocess.run(list(map(str,args)),capture_output=True,cwd=S,env=env,timeout=60);data=p.stdout+p.stderr;(O/(name+'.log')).write_bytes(data)
 assert b'ERROR: AddressSanitizer' not in data,(name,data[-2000:])
 assert (p.returncode!=0 and (b'line' in data or b'ASSERTION FAILED' in data)) if negative else p.returncode==0,(name,p.returncode,data[-2500:])
 records.append({'name':name,'exit':p.returncode,'expected_assertion_rejection':negative,'sha256':hashlib.sha256(data).hexdigest()});return data
for opt in ['-Os','-O1']:
 for case in ['policy','application','route']:
  exe=O/(case+opt+'.exe');run(case+opt+'-build',[T/'bin/clang.exe',*flags,opt,'-g','-fsanitize=address','-fno-omit-frame-pointer',S/'tests'/('test_auto_'+case+'.c'),'-o',exe]);data=run(case+opt,[exe])
  if case=='policy':
   for key in ['BANK','GUARD','RECEIPT']:
    b=bytes.fromhex(re.search((key+'_HEX=([0-9a-f]+)').encode(),data)[1].decode());(O/(key+'.bin')).write_bytes(b)
core=[S/n for n in ['port.c','compat.c','vendor/unlock_610.c','vendor/prep_610.c','vendor/layout_610.c','vendor/vbios_610.c','vendor/gfw_eval.c']]
exe=O/'integration.exe'
run('integration-build',[T/'bin/clang.exe',*flags,'-DGU_UEFI_PORT','-O1','-g','-fsanitize=address',S/'tests/test_integration.c',*core,'-o',exe])
run('integration',[exe,K/'verification/PROM-fixture.bin',K/'payload/ASSETS'])
exe=O/'io.exe'
run('io-build',[T/'bin/clang.exe',*flags,'-DGU_AUTO_BUILD','-O1','-g','-fsanitize=address',S/'tests/test_auto_io.c',S/'format.c',S/'sha256.c','-o',exe])
run('io',[exe,K/'payload/ASSETS'])
# Mutate the real policy/app/routing source and demand a behavioral assertion,
# rather than count a compiler rejection as a successful guard test.
mutants=[
 ('budget-limit','auto_protocol.h','old->used>=UA_MAX','FALSE','policy'),
 ('same-boot','auto_policy.c','if(found!=EFI_NOT_FOUND)return EFI_ALREADY_STARTED;','if(found!=EFI_NOT_FOUND && FALSE)return EFI_ALREADY_STARTED;','policy'),
 ('spend-readback','auto_policy.c','a==attrs && n==size && !memcmp(data,check,size)','a==attrs && n==size','policy'),
 ('pre-spend-engine','app.c','status=UaConsume();spent=UaWasSpent();','status=EFI_SUCCESS;spent=TRUE;','application'),
 ('unsafe-return','app.c','HaltUnsafe();\n }\n if(UaGuardUnsafe())','/* incorrectly return */;\n }\n if(UaGuardUnsafe())','application'),
 ('handoff-proof','app.c','if(UaHandoff()!=EFI_SUCCESS)HaltUnsafe();','if(FALSE)HaltUnsafe();','application'),
 ('wrong-loaded-child','native_route.c','child->DeviceHandle!=UaTargetPart.handle','FALSE','route'),
]
for name,file,before,after,case in mutants:
 d=O/'mutants'/name;(d/'tests').mkdir(parents=True,exist_ok=True)
 # Keep relative includes identical to the production model.
 for source in ['auto_protocol.h','auto_policy.c','auto_policy.h','native_route.c','native_route.h','app.c','port.h','root_transport.h','app_io.h','runtime.h']:
  shutil.copyfile(S/source,d/source)
 for directory in ['compat','vendor']:shutil.copytree(S/directory,d/directory,dirs_exist_ok=True)
 shutil.copyfile(S/'tests'/('test_auto_'+case+'.c'),d/'tests'/('test_auto_'+case+'.c'))
 data=(d/file).read_text();assert data.count(before)==1,(name,data.count(before));(d/file).write_text(data.replace(before,after))
 exe=d/'model.exe';run(name+'-build',[T/'bin/clang.exe','-I',d/'compat','-I',d,*flags,'-O1',d/'tests'/('test_auto_'+case+'.c'),'-o',exe]);run(name,[exe],True)
summary={'passed':True,'all_platform_calls_mocked':True,'asan_executions':8,'native_guard_mutants_rejected':len(mutants),'records':records}
(O/'RESULT.json').write_text(json.dumps(summary,indent=2)+'\n');print(json.dumps({k:v for k,v in summary.items() if k!='records'},indent=2))
