# Modified for Unlatched, 2026-11-28: validate reviewed r5 and both portable SYSTEM actions.
# SPDX-License-Identifier: GPL-2.0-only
"""Portable offline verification. No deployment, signing, GPU or network work."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from check_publication import scan, source_files
from package_unsigned import package, unsigned_image

ROOT=Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang',type=Path,required=True)
    parser.add_argument('--wdk-root',type=Path,required=True)
    parser.add_argument('--output',type=Path,default=ROOT/'build/validation')
    parser.add_argument('--pwsh',type=Path,default=shutil.which('pwsh.exe'))
    args=parser.parse_args()
    out=args.output.resolve();logs=out/'logs';logs.mkdir(parents=True,exist_ok=True)
    clang=args.clang.resolve();wdk=args.wdk_root.resolve()
    if not args.pwsh or not args.pwsh.is_file():raise FileNotFoundError('PowerShell 7 required for timestamp regression; supply --pwsh')
    env=dict(os.environ)
    env['UNLATCHED_VALIDATION_DIR']=str(out)
    env['PSModulePath']=str(Path(os.environ['WINDIR'])/'System32/WindowsPowerShell/v1.0/Modules')
    before={p.relative_to(ROOT).as_posix():sha(p) for p in source_files(ROOT)}

    def run(name,command,timeout=240,expect_failure=False):
        print('Checking '+name,flush=True)
        result=subprocess.run([str(x) for x in command],cwd=ROOT,env=env,capture_output=True,
                              text=True,encoding='utf-8',errors='replace',timeout=timeout)
        text=result.stdout+result.stderr
        (logs/(name+'.log')).write_text(text,encoding='utf-8')
        if (result.returncode and not expect_failure) or (not result.returncode and expect_failure):
            raise RuntimeError(f'{name} failed ({result.returncode}); see {logs/(name+".log")}')
        return text

    source_scan=scan(ROOT)
    (out/'source-scan.json').write_text(json.dumps(source_scan,indent=2)+'\n')
    if not source_scan['source_checks_passed']:
        raise RuntimeError('Source content checks failed; see source-scan.json')
    provenance=json.loads((ROOT/'PROVENANCE.json').read_text())
    for name,digest in provenance['preserved_license_sha256'].items():
        if sha(ROOT/name)!=digest:raise RuntimeError('Preserved license changed: '+name)
    for name,digest in provenance['frozen_r5_driver_sources_without_publication_notices'].items():
        text='\n'.join(line for line in (ROOT/name).read_text().splitlines()
                       if not re.match(r'^(?:/\*|;)\s*(?:Modified for Unlatched,|SPDX-License-Identifier:)',line))+'\n'
        if hashlib.sha256(text.encode()).hexdigest()!=digest:
            raise RuntimeError('Frozen r5 driver behavior changed: '+name)
    host=run('host',[sys.executable,'-B',ROOT/'windows/tests/dma_lifecycle/run.py','--cc',clang,'--out',out/'host'])
    host_checks=len(re.findall(r'^PASS:',host,re.M))+len(re.findall(r': PASS$',host,re.M))
    suites=[p for p in (out/'host').glob('*.exe') if p.stem not in {'marker-padding','marker-io','legacy-dispatch'}]
    # The retired user-mode CLI's one dispatch check is intentionally omitted.
    if host_checks!=62 or len(suites)!=13:raise RuntimeError('Unexpected native suite/PASS count')
    ps=['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File']
    counts={}
    for name,expected,prefix in (
        ('test_operator',58,r'^PASS: (?!operator model)'),
        ('test_boot_policy',114,r'^PASS:'),
        ('test_boot_recovery',28,r'^PASS:'),
        ('test_boot_dispatch',10,r'^PASS: boot dispatch'),
        ('test_boot_diagnostics',3,r'^PASS:'),
        ('test_command_guards',12,r'^PASS:'),
        ('test_operator_config',15,r'^PASS:'),
        ('test_hidden_parent',8,r'^PASS:'),
        ('test_timestamp_hosts',22,r'^PASS:')):
        text=run(name,ps+[ROOT/'tests/operator'/(name+'.ps1')])
        count=len(re.findall(prefix,text,re.M))
        if count!=expected:raise RuntimeError(f'{name}: expected {expected}, got {count}')
        counts[name]=count
    pwsh=[args.pwsh,'-NoProfile','-File']
    text=run('timestamps-powershell7',pwsh+[ROOT/'tests/operator/test_timestamp_hosts.ps1'])
    if len(re.findall(r'^PASS:',text,re.M))!=22:raise RuntimeError('PowerShell 7 timestamp checks incomplete')
    counts['timestamp_powershell7']=22
    for test,expected in [('test_boot_watch',79),('test_status_viewer',40),('test_reviewfix',10),
                          ('test_retry_policy',41),('test_retry_monitor',17),('test_presign',12)]:
        shells=[('winps51',ps),('pwsh7',pwsh)] if test!='test_boot_watch' else [('winps51',ps)]
        for label,shell in shells:
            text=run(test+'-'+label,shell+[ROOT/'tests/operator'/(test+'.ps1')])
            count=len(re.findall(r'^PASS:',text,re.M))
            if count!=expected:raise RuntimeError(f'{test}/{label}: expected {expected}, got {count}')
            counts[test+'-'+label]=count
    for test,expected in [('test_boot_watch_mutants',8),('test_reviewfix_mutants',2)]:
        text=run(test,ps+[ROOT/'tests/operator'/(test+'.ps1')])
        if len(re.findall(r'^PASS:',text,re.M))!=expected:raise RuntimeError('Incomplete negative probes: '+test)
    regression=out/'operator-regression-mutants';regression.mkdir(exist_ok=True)
    policy=(ROOT/'windows/boot_policy.ps1').read_text()
    target='$parent=Get-Item -LiteralPath (Split-Path -Parent $bootInstallRoot) -Force'
    if policy.count(target)!=1:raise RuntimeError('Hidden-parent mutant target changed')
    old_parent=regression/'hidden-parent.ps1';old_parent.write_text(policy.replace(target,target.removesuffix(' -Force')))
    run('reject-hidden-parent',ps+[ROOT/'tests/operator/test_hidden_parent.ps1','-PolicySource',old_parent],expect_failure=True)
    helper=(ROOT/'windows/operator_helpers.ps1').read_text()
    target='(ConvertTo-ReviewedUtc $Install.installed_utc)'
    if helper.count(target)!=1:raise RuntimeError('Date mutant target changed')
    old_dates=regression/'date-parse.ps1';old_dates.write_text(helper.replace(target,'[datetimeoffset]::Parse($Install.installed_utc).UtcDateTime'))
    run('reject-date-parse',pwsh+[ROOT/'tests/operator/test_timestamp_hosts.ps1','-HelperSource',old_dates],expect_failure=True)
    policy_mutants=run('policy-mutants',ps+[ROOT/'tests/operator/test_boot_policy_mutants.ps1'])
    if len(re.findall(r'^PASS:',policy_mutants,re.M))!=6:raise RuntimeError('Policy mutant count')
    native_flags=[[],['--rewrite-uaf'],['--capture-without-engine'],['--capture-repeated'],
                  ['--auto-entry'],['--auto-runtime'],['--auto-shutdown'],['--auto-nonone'],['--auto-marker']]
    for flags in native_flags:
        name=flags[0][2:] if flags else 'msi'
        run('mutant-'+name,[sys.executable,'-B',ROOT/'tests/mutants/native_mutant.py','--cc',clang,'--out',out/'mutants',*flags],90)
    run('shutdown-leaf',[sys.executable,'-B',ROOT/'tests/mutants/shutdown_leaf_model.py','--cc',clang,'--out',out/'shutdown-leaf'])
    builds={}
    infverifs=sorted(wdk.glob('tools/*/x64/infverif.exe'))
    if not infverifs:raise FileNotFoundError('WDK tools/<version>/x64/infverif.exe')
    for name,flag in [('unlock','-UnlockAttempt'),('cold','-PnpDriver')]:
        target=out/name
        text=run('wdk-'+name,ps+[ROOT/'windows/build_driver.ps1','-WdkRoot',wdk,flag,'-Analyze','-OutputDirectory',target])
        banners=2 if name=='unlock' else 1 # Cold's single-file engine step emits no banner.
        if text.count('Running Code Analysis for C/C++...')!=banners or re.search(r'\b(?:warning|error)\s+[A-Z]+\d+',text,re.I):
            raise RuntimeError('WDK analysis did not pass cleanly: '+name)
        text=run('inf-'+name,[infverifs[-1],'-v',target/'gpuunlock_pnp.inf'])
        if 'INF is VALID' not in text:raise RuntimeError('INF validation incomplete: '+name)
        unsigned_image(target/'gpuunlock_pnp.sys')
        builds[name]={'sys_sha256':sha(target/'gpuunlock_pnp.sys'),'inf_sha256':sha(target/'gpuunlock_pnp.inf')}
    delivery=out/'unsigned-review'
    revision=2
    while delivery.exists() or delivery.with_suffix('.zip').exists():
        delivery=out/('unsigned-review-'+str(revision));revision+=1
    package(out/'unlock',delivery)
    run('verify-files',ps+[delivery/'UnlockAttempt-Control.ps1','-Action','VerifyFiles'])
    after={p.relative_to(ROOT).as_posix():sha(p) for p in source_files(ROOT)}
    if before!=after:raise RuntimeError('Source changed during validation')
    result={'offline_validation_passed':True,'version':'0.10.8','revision':5,'review_revision':'r5-reviewfix1','host_suites':13,
            'host_checks':host_checks,'model_checks':counts,'native_mutants_rejected':9,
            'policy_mutants_rejected':6,'watch_mutants_rejected':8,'reviewfix_mutants_rejected':2,
            'operator_regression_mutants_rejected':2,'shutdown_leaf_model_passed':True,
            'wdk_analysis_builds':2,'infs_valid':2,'unsigned_images':2,'builds':builds,
            'unsigned_review_delivery':str(delivery),'source_sha256':before,
            'source_unchanged_during_validation':True,'source_content_checks_passed':True,
            'frozen_r5_driver_sources_verified':len(provenance['frozen_r5_driver_sources_without_publication_notices']),
            'hardware_release_ready':False,'publication_allowed':False,'signed':False,
            'installed':False,'gpu_tested':False,'published':False,
            'verified_utc':datetime.now(timezone.utc).isoformat()}
    (out/'RESULT.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k!='source_sha256'},indent=2))


if __name__=='__main__':
    main()
