# SPDX-License-Identifier: GPL-2.0-only
"""Portable local asset preparation. Offline by default; never install assets."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

ROOT=Path(__file__).resolve().parents[1]


def module(name):
    spec=importlib.util.spec_from_file_location(name,ROOT/'firmware'/(name+'.py'))
    result=importlib.util.module_from_spec(spec);spec.loader.exec_module(result);return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inputs',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--installer',type=Path,help='Use the pinned local NVIDIA no-compat32 installer as an alternative to the nvidia-utils package; never execute it')
    parser.add_argument('--download',action='store_true',help='Explicitly allow the two pinned HTTPS input downloads')
    args=parser.parse_args();output=args.output.resolve()
    if output.exists():raise FileExistsError('Use a new output directory; no reviewed assets are overwritten')
    fetch=module('fetch_artifacts');extract=module('extract_boot_assets')
    manifest=json.loads(fetch.MANIFEST.read_text())
    entries=fetch.inputs(manifest)
    source=fetch.fetch(entries[0],args.inputs.resolve(),offline=not args.download)
    package=None
    if args.installer:
        installer=args.installer.resolve()
        pin=json.loads((ROOT/'firmware/installer-input.json').read_text())
        with installer.open('rb') as stream:
            if hashlib.file_digest(stream,'sha256').hexdigest()!=pin['sha256']:
                raise ValueError('Installer differs from the pinned local extraction input')
    else:
        package=fetch.fetch(entries[1],args.inputs.resolve(),offline=not args.download)
    output.parent.mkdir(parents=True,exist_ok=True)
    # Read only the two pinned generated C files; never execute/extract an
    # archive tree or follow its links. Keep the small reviewed source cache.
    cache=Path(tempfile.mkdtemp(prefix='unlatched-source-',dir=output.parent)).resolve()
    if cache.parent!=output.parent.resolve():raise RuntimeError('Source cache escaped output parent')
    prefix='NVIDIA-kernel-module-source-610.43.03/src/nvidia/generated/'
    with tarfile.open(source,'r:xz') as archive:
        for name,digest in extract.PINNED.items():
            matches=[m for m in archive.getmembers() if m.name==prefix+name]
            if len(matches)!=1 or not matches[0].isfile() or matches[0].size>32*1024*1024:
                raise ValueError('Unsupported generated-source archive member: '+name)
            data=archive.extractfile(matches[0]).read()
            if hashlib.sha256(data).hexdigest()!=digest:raise ValueError('Pinned source mismatch: '+name)
            destination=cache/'src/nvidia/generated'/name
            destination.parent.mkdir(parents=True,exist_ok=True);destination.write_bytes(data)
    if args.installer:
        reader=module('extract_gsp');generator=module('generate_v67')
        members=reader.extract_members(installer,(pin['gsp_member'],pin['license_member']))
        gsp=members[pin['gsp_member']];license_text=members[pin['license_member']]
        if hashlib.sha256(gsp).hexdigest()!=pin['gsp_sha256'] or hashlib.sha256(license_text).hexdigest()!=pin['license_sha256']:
            raise ValueError('Installer firmware/license differs from pinned output')
        payload=generator.build_payload()
        if hashlib.sha256(payload).hexdigest()!=generator.PAYLOAD_SHA256:raise ValueError('V67 output mismatch')
        output.mkdir()
        for name,data in [('gsp_ga10x.bin',gsp),('NVIDIA-LICENSE',license_text),('v67-ga102-610.43.03.bin',payload)]:
            (output/name).write_bytes(data)
    else:
        subprocess.run([sys.executable,ROOT/'firmware/generate_v67.py',package,output],check=True)
    extract.extract_assets(cache,output)
    expected=json.loads((ROOT/'firmware/expected-assets.json').read_text())
    for entry in expected:
        path=output/entry['name']
        if path.stat().st_size!=entry['bytes'] or hashlib.sha256(path.read_bytes()).hexdigest()!=entry['sha256']:
            raise ValueError('Output differs from pinned asset: '+entry['name'])
    print('Prepared five local pinned assets and NVIDIA-LICENSE. Nothing installed or redistributed.')


if __name__=='__main__':
    main()
