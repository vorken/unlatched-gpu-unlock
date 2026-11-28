# SPDX-License-Identifier: GPL-2.0-only
# Added 2026-11-28: publication-only waiver models; no hardware/remote actions.
"""Exercise explicit operator hardware waivers without bypassing unwaived gates or evidence."""
from pathlib import Path
import copy,hashlib,json,sys,uuid
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools'))
from check_publication import scan
OUT=ROOT/'build'/('publication-waivers-'+uuid.uuid4().hex)
OUT.mkdir(parents=True)
assert OUT.resolve().is_relative_to((ROOT/'build').resolve())
REQUIRED=('multiple_normal_boots','unexpected_restart_fallback','shutdown_timestamp_behavior',
          'recovery_and_reenrollment','system_task_and_acl_deployment','five_attempt_budget',
          'manual_replenishment','idle_post_ack_monitor','interactive_login_status')
PAIR=('unexpected_restart_fallback','five_attempt_budget','recovery_and_reenrollment','shutdown_timestamp_behavior')
WAIVER={'status':'waived_untested','operator_authorized':True,'scope':'publication_only','not_tested':True,
        'recorded_on':'2026-11-28','reason':'Explicit operator publication waiver; hardware behavior remains untested.'}
checks=0
def check(value,name):
    global checks
    assert value,name;checks+=1;print('PASS: '+name)
def model(name,gate):
    tree=OUT/name;(tree/'docs/evidence').mkdir(parents=True)
    payload=b'{"modeled_only":true}\n';(tree/'docs/evidence/proof.json').write_bytes(payload)
    gate=copy.deepcopy(gate)
    gate.setdefault('sanitized_evidence',[{'path':'docs/evidence/proof.json','sha256':hashlib.sha256(payload).hexdigest()}])
    (tree/'RELEASE-GATE.json').write_text(json.dumps(gate))
    return scan(tree)
base={'publication_allowed':True,'final_review_passed':True,'hardware_tests':{n:True for n in REQUIRED}}
check(model('legacy-all-pass',base)['publication_ready'],'existing no-waiver all-pass metadata remains compatible')
waived=copy.deepcopy(base)
for name in PAIR:waived['hardware_tests'][name]=False
waived['publication_waivers']={name:copy.deepcopy(WAIVER) for name in PAIR}
r=model('explicit-pair',waived)
check(r['publication_ready'] and r['publication_waivers_valid'],'four explicit operator waivers omit only their publication requirements')
check(set(r['waived_untested_hardware_tests'])==set(PAIR),'waived cases are surfaced as untested')
check(all(waived['hardware_tests'][n] is False for n in PAIR),'waivers do not rewrite actual hardware pass flags')
for name in PAIR:
    g=copy.deepcopy(waived);del g['publication_waivers'][name]
    check(not model('missing-'+name,g)['publication_ready'],'missing waiver leaves '+name+' required')
for name in ('publication_allowed','final_review_passed'):
    g=copy.deepcopy(waived);g[name]=False
    check(not model('gate-'+name,g)['publication_ready'],name+' cannot be bypassed by waivers')
for name in REQUIRED:
    if name in PAIR:continue
    g=copy.deepcopy(waived);g['hardware_tests'][name]=False
    check(not model('other-'+name,g)['publication_ready'],'unwaived '+name+' still required')
g=copy.deepcopy(waived);g['publication_waivers']['system_task_and_acl_deployment']=copy.deepcopy(WAIVER)
check(not model('unknown-waiver',g)['publication_ready'],'non-allowlisted SYSTEM-task waiver refuses even with other pass flags')
for field,value in (('operator_authorized',False),('operator_authorized','true'),('scope','native_driver'),
                    ('not_tested',False),('status','passed'),('reason',' '),('reason',42),('recorded_on','28/11/2026')):
    g=copy.deepcopy(waived);g['publication_waivers'][PAIR[0]][field]=value
    r=model('bad-'+str(checks),g)
    check(not r['publication_ready'] and not r['publication_waivers_valid'],'invalid waiver '+field+'='+repr(value)+' refuses')
g=copy.deepcopy(waived);g['publication_waivers']=[]
check(not model('waiver-list',g)['publication_ready'],'non-object waiver collection refuses')
g=copy.deepcopy(waived);g['publication_waivers'][PAIR[0]]=True
check(not model('waiver-bool',g)['publication_ready'],'boolean waiver entry refuses')
g=copy.deepcopy(waived);g['sanitized_evidence']=[]
check(not model('missing-evidence',g)['publication_ready'],'waivers cannot replace evidence')
g=copy.deepcopy(waived);g['sanitized_evidence']=[{'path':'docs/evidence/proof.json','sha256':'0'*64}]
check(not model('wrong-evidence',g)['publication_ready'],'wrong evidence hash still refuses')
actual=scan(ROOT)
actual_gate=json.loads((ROOT/'RELEASE-GATE.json').read_text())
approval_hold=(actual_gate.get('publication_allowed') is not True or actual_gate.get('final_review_passed') is not True)
check(actual['source_checks_passed'] and actual['publication_waivers_valid'] and (not approval_hold or not actual['publication_ready']),'actual candidate obeys publication/final-review holds with valid waiver metadata')
check(set(actual['waived_untested_hardware_tests'])==set(PAIR),'actual candidate has exactly the four operator-authorized cases')
expected_remaining={n for n in REQUIRED if n not in PAIR and actual_gate.get('hardware_tests',{}).get(n) is not True}
check(set(actual['required_hardware_tests_remaining'])==expected_remaining,'actual remaining hardware cases follow progress and exclude only explicitly waived cases')
print(f'Publication waiver models: {checks} passed; no native driver, task, registry, GPU or remote action.')
