# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Check the production marker formatter against dirty output-buffer padding."""
import subprocess


def run(flags, driver, out):
    common = (driver / 'pnp_os_common.c').read_text(encoding='utf-8')
    start = common.index('static void GuAttemptText(')
    end = common.index('\n}', start) + 2
    formatter = common[start:end]
    source = out / 'marker-padding.c'
    source.write_text('#include "pnp_os.h"\n#include <stdio.h>\n' + formatter + r'''
int main(void) {
    struct gu_attempt a={0}; char text[GU_MARKER_BYTES]; unsigned i;
    a.IdHi=0x8642ace0u; a.IdLo=0x13572468u;
    a.ArmHi=0x12345678u; a.ArmLo=0x9abcdef0u;
    memset(text,0xa5,sizeof(text)); GuAttemptText(text,&a);
    assert(!strcmp(text,"gpuunlock consumed 8642ace013572468123456789abcdef0"));
    for(i=GU_ATTEMPT_TEXT;i<GU_MARKER_BYTES;i++) assert(text[i]==0);
    memset(text,0xcc,sizeof(text)); a.IdLo=1; GuAttemptText(text,&a);
    for(i=GU_ATTEMPT_TEXT;i<GU_MARKER_BYTES;i++) assert(text[i]==0);
    puts("PASS: production marker serialization zeroes all 64 bytes across dirty buffers and distinct attempt identities");
    return 0;
}
''', encoding='utf-8')
    exe = out / 'marker-padding.exe'
    subprocess.run([*flags, '-I'+str(driver), str(source), '-o', str(exe)], check=True)
    p = subprocess.run([str(exe)], text=True, capture_output=True)
    (out / 'marker-padding.log').write_text(p.stdout+p.stderr, encoding='utf-8')
    print(p.stdout, end=''); print(p.stderr, end='')
    p.check_returncode()
