# SPDX-License-Identifier: GPL-2.0-only
"""File-only source-release regressions. Never access a device or boot setting."""
from pathlib import Path
import importlib.util,json,shutil,tempfile,hashlib
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('publication',ROOT/'tools/check_publication.py')
checker=importlib.util.module_from_spec(spec);spec.loader.exec_module(checker)
with tempfile.TemporaryDirectory(prefix='unlatched-uefi-gate-') as tmp:
    tree=Path(tmp).resolve()
    assert tree.parent == Path(tempfile.gettempdir()).resolve() and tree.name.startswith('unlatched-uefi-gate-')
    probe=tree/'line-endings.json';lf=b'{\n  "value": 1\n}\n';crlf=lf.replace(b'\n',b'\r\n')
    for stored in [lf,crlf]:
        expected=hashlib.sha256(stored).hexdigest()
        for checkout in [lf,crlf]:
            probe.write_bytes(checkout);assert checker.json_evidence_matches(probe,expected)
        probe.write_bytes(lf.replace(b'1',b'2'));assert not checker.json_evidence_matches(probe,expected)
    probe.unlink()
    # Exercise gate metadata with its actual bound evidence; full source scanning
    # is a separate package check, so no need to copy hundreds of EDK2 headers.
    inputs={'RELEASE-GATE.json','uefi/RELEASE-GATE.json'}
    for name in list(inputs):
        inputs.update(x['path'] for x in json.loads((ROOT/name).read_text())['sanitized_evidence'])
    for name in sorted(inputs):
        src=ROOT/name;dest=tree/name;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(src,dest)
    path=tree/'uefi/RELEASE-GATE.json';good=json.loads(path.read_text())
    assert checker.scan(tree)['publication_ready']
    variants=[]
    for key,value in [('final_source_review_passed',False),('synthetic_storage_profile',False),('public_deployment_enabled',True),('windows_publication_waivers_reused',True),('scope','turnkey_installer')]:
        item=json.loads(json.dumps(good));item[key]=value;variants.append((key,item))
    item=json.loads(json.dumps(good));item['sanitized_evidence'][0]['sha256']='0'*64;variants.append(('changed-evidence',item))
    item=json.loads(json.dumps(good));item['sanitized_evidence'][0]['path']='README.md';variants.append(('evidence-path-escape',item))
    item=json.loads(json.dumps(good));item['sanitized_evidence']=[];variants.append(('missing-evidence',item))
    item=json.loads(json.dumps(good));item['software_checks'][next(iter(item['software_checks']))]=False;variants.append(('failed-software-check',item))
    item=json.loads(json.dumps(good));del item['software_checks'][next(iter(item['software_checks']))];variants.append(('missing-required-software-check',item))
    for name,item in variants:
        path.write_text(json.dumps(item));report=checker.scan(tree)
        assert not report['publication_ready'] and not report['uefi_source_review_passed'],name
    path.write_text(json.dumps(good));assert checker.scan(tree)['publication_ready']
print('PASS: LF/CRLF-only evidence checks; baseline, ten unsafe UEFI source-gate variants rejected, restored baseline.')
