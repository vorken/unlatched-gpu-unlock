# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the exact production marker leaves with user-mode native file I/O.

Only the marker path, OBJ_KERNEL_HANDLE and syscall aliases are adapted. This
checks file semantics on an isolated real file, not kernel IRQL/boot behavior.
"""
import json
import subprocess


def run(cc, driver, out):
    kernel=(driver/'pnp_os_kernel.c').read_text(encoding='utf-8')
    start=kernel.index('NTSTATUS GuOsLeafMarkerWrite(')
    end=kernel.index('NTSTATUS GuOsLeafBar0Map(', start)
    leaves=kernel[start:end]
    path=out/'native-marker-slot.bin'
    native='\\??\\'+str(path)
    header=r'''
#include <windows.h>
#include <winternl.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifndef NT_SUCCESS
#define NT_SUCCESS(x) ((NTSTATUS)(x)>=0)
#endif
#define STATUS_DATA_ERROR ((NTSTATUS)0xc000003e)
#undef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0
#define GU_MARKER_BYTES 64u
NTSTATUS NTAPI NtReadFile(HANDLE,HANDLE,PVOID,PVOID,PIO_STATUS_BLOCK,PVOID,ULONG,PLARGE_INTEGER,PULONG);
NTSTATUS NTAPI NtWriteFile(HANDLE,HANDLE,PVOID,PVOID,PIO_STATUS_BLOCK,PVOID,ULONG,PLARGE_INTEGER,PULONG);
NTSTATUS NTAPI NtFlushBuffersFile(HANDLE,PIO_STATUS_BLOCK);
static int short_write,flush_fail; static unsigned creates,flushes;
static NTSTATUS ProbeCreate(PHANDLE h,ACCESS_MASK a,POBJECT_ATTRIBUTES o,PIO_STATUS_BLOCK io,
    PLARGE_INTEGER n,ULONG f,ULONG share,ULONG disposition,ULONG options,PVOID ea,ULONG ealen) {
    assert(disposition==FILE_OPEN && (options&FILE_NON_DIRECTORY_FILE) && !(options&FILE_DIRECTORY_FILE));
    ++creates; return NtCreateFile(h,a,o,io,n,f,share,disposition,options,ea,ealen);
}
static NTSTATUS ProbeWrite(HANDLE h,HANDLE e,PVOID apc,PVOID ctx,PIO_STATUS_BLOCK io,PVOID data,
    ULONG bytes,PLARGE_INTEGER at,PULONG key) {
    assert(bytes==64 && at && at->QuadPart==0);
    if(short_write) { io->Information=63; return 0; }
    return NtWriteFile(h,e,apc,ctx,io,data,bytes,at,key);
}
static NTSTATUS ProbeFlush(HANDLE h,PIO_STATUS_BLOCK io) {
    ++flushes; if(flush_fail) return (NTSTATUS)0xc0000022; return NtFlushBuffersFile(h,io);
}
#define ZwCreateFile ProbeCreate
#define ZwQueryInformationFile NtQueryInformationFile
#define ZwReadFile NtReadFile
#define ZwWriteFile ProbeWrite
#define ZwFlushBuffersFile ProbeFlush
#define ZwClose NtClose
'''
    native_declaration='static const WCHAR *const GuOsMarkerPath=L'+json.dumps(native)+';\n'
    win32_declaration='static const WCHAR *const ProbePath=L'+json.dumps(str(path))+';\n'
    main=r'''
static void Fixture(const char *data,ULONG bytes) {
    DWORD n; HANDLE h=CreateFileW(ProbePath,GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,NULL);
    assert(h!=INVALID_HANDLE_VALUE && WriteFile(h,data,bytes,&n,NULL) && n==bytes && FlushFileBuffers(h));
    assert(CloseHandle(h));
}
int main(void) {
    char consumed[65]={0},prepared[65]={0},readback[64]; NTSTATUS s;
    memcpy(consumed,"gpuunlock consumed 8642ace013572468123456789abcdef0",51);
    memcpy(prepared,consumed,64);memcpy(prepared+10,"prepared",8);
    DeleteFileW(ProbePath); s=GuOsLeafMarkerWrite(consumed); assert(!NT_SUCCESS(s));
    assert(GetFileAttributesW(ProbePath)==INVALID_FILE_ATTRIBUTES); /* boot does not create */
    Fixture(prepared,64); assert(GuOsLeafMarkerWrite(consumed)==0 && flushes==1);
    assert(GuOsLeafMarkerRead(readback)==0 && !memcmp(readback,consumed,64));
    assert(GuOsLeafMarkerWrite(consumed)==STATUS_DATA_ERROR); /* consumed slot is not prepared */
    Fixture(prepared,63); assert(GuOsLeafMarkerWrite(consumed)==STATUS_DATA_ERROR);
    assert(GuOsLeafMarkerRead(readback)==STATUS_DATA_ERROR);
    Fixture(prepared,65); assert(GuOsLeafMarkerWrite(consumed)==STATUS_DATA_ERROR);
    assert(GuOsLeafMarkerRead(readback)==STATUS_DATA_ERROR);
    prepared[20]^=1; Fixture(prepared,64); assert(GuOsLeafMarkerWrite(consumed)==STATUS_DATA_ERROR); prepared[20]^=1;
    Fixture(prepared,64); short_write=1; assert(GuOsLeafMarkerWrite(consumed)==STATUS_DATA_ERROR); short_write=0;
    assert(flushes==1); /* short writes never count as committed */
    Fixture(prepared,64); flush_fail=1; assert(!NT_SUCCESS(GuOsLeafMarkerWrite(consumed))); flush_fail=0;
    Fixture(prepared,64); assert(GuOsLeafMarkerWrite(consumed)==0);
    assert(GuOsLeafMarkerRead(readback)==0 && !memcmp(readback,consumed,64));
    assert(creates>8); DeleteFileW(ProbePath);
    puts("PASS: production marker file leaves on native filesystem I/O: open-only 64-byte prepared slot, in-place write/flush/readback, no directory operation, missing/foreign/size/short-write/flush refusals");
    return 0;
}
'''
    source=out/'marker-io.c';source.write_text(header+native_declaration+win32_declaration+leaves+main,encoding='utf-8')
    exe=out/'marker-io.exe'
    subprocess.run([cc,'-std=c11','-O1','-Wall','-Wextra','-Werror',str(source),'-lntdll','-o',str(exe)],check=True)
    p=subprocess.run([str(exe)],capture_output=True,text=True)
    (out/'marker-io.log').write_text(p.stdout+p.stderr,encoding='utf-8')
    print(p.stdout,end='');print(p.stderr,end='');p.check_returncode()
