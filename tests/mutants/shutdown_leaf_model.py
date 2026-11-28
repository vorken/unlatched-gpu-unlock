# SPDX-License-Identifier: GPL-2.0-only
"""Compile the actual read-only shutdown leaf with mocked NT registry calls."""
from pathlib import Path
import argparse
import subprocess
import sys

root=Path(__file__).resolve().parents[2]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--cc',type=Path,required=True)
parser.add_argument('--out',type=Path,required=True)
args=parser.parse_args()
out=args.out.resolve()
out.mkdir(parents=True,exist_ok=True)
source=(root/'windows/driver/pnp_os_kernel.c').read_text()
leaf=source[source.index('NTSTATUS GuOsLastShutdown('):source.index('void GuOsTimeIdentity(')]
prefix=r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>
typedef uint64_t u64,ULONGLONG;
typedef uint32_t ULONG;
typedef uint8_t UCHAR;
typedef int32_t NTSTATUS;
typedef void *HANDLE;
typedef struct {const wchar_t *Buffer;} UNICODE_STRING,*PUNICODE_STRING;
typedef struct {PUNICODE_STRING Name;ULONG Flags;} OBJECT_ATTRIBUTES;
typedef struct {ULONG TitleIndex,Type,DataLength;UCHAR Data[1];} KEY_VALUE_PARTIAL_INFORMATION,*PKEY_VALUE_PARTIAL_INFORMATION;
#define DECLARE_CONST_UNICODE_STRING(n,t) const UNICODE_STRING n={t}
#define FIELD_OFFSET(t,f) offsetof(t,f)
#define KEY_QUERY_VALUE 1u
#define OBJ_CASE_INSENSITIVE 0x40u
#define OBJ_KERNEL_HANDLE 0x200u
#define REG_BINARY 3u
#define KeyValuePartialInformation 2
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_DATA_ERROR ((NTSTATUS)0xc000003eu)
#define RtlZeroMemory(p,n) memset(p,0,n)
#define RtlCopyMemory(d,s,n) memcpy(d,s,n)
#define InitializeObjectAttributes(a,n,f,r,s) do {(a)->Name=(n);(a)->Flags=(f);}while(0)
static NTSTATUS open_status,query_status;
static unsigned closes,queries;
static ULONG value_type=3,value_length=8,result_length=20;
static u64 stamp=134000000000000000ull;
static NTSTATUS ZwOpenKey(HANDLE *key,ULONG access,OBJECT_ATTRIBUTES *a) {
    assert(access==KEY_QUERY_VALUE);
    assert(a->Flags==(OBJ_CASE_INSENSITIVE|OBJ_KERNEL_HANDLE));
    assert(!wcscmp(a->Name->Buffer,L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Windows"));
    *key=(HANDLE)1;return open_status;
}
static NTSTATUS ZwQueryValueKey(HANDLE key,PUNICODE_STRING name,int kind,void *buffer,ULONG length,ULONG *returned) {
    PKEY_VALUE_PARTIAL_INFORMATION value=buffer;++queries;
    assert(key==(HANDLE)1 && kind==KeyValuePartialInformation && length==20);
    assert(!wcscmp(name->Buffer,L"ShutdownTime"));
    value->Type=value_type;value->DataLength=value_length;
    memcpy(value->Data,&stamp,8);*returned=result_length;return query_status;
}
static void ZwClose(HANDLE key){assert(key==(HANDLE)1);++closes;}
'''
main=r'''
int main(void) {
    u64 value=0;
    assert(GuOsLastShutdown(&value)==0 && value==stamp && closes==1 && queries==1);
    open_status=(NTSTATUS)0xc0000022u;value=7;
    assert(GuOsLastShutdown(&value)==open_status && value==0 && closes==1 && queries==1);
    open_status=0;query_status=(NTSTATUS)0xc0000034u;
    assert(GuOsLastShutdown(&value)==query_status && value==0 && closes==2);
    query_status=0;value_type=4;
    assert(GuOsLastShutdown(&value)==STATUS_DATA_ERROR && value==0);
    value_type=3;value_length=7;
    assert(GuOsLastShutdown(&value)==STATUS_DATA_ERROR && value==0);
    value_length=8;result_length=19;
    assert(GuOsLastShutdown(&value)==STATUS_DATA_ERROR && value==0);
    result_length=21;
    assert(GuOsLastShutdown(&value)==STATUS_DATA_ERROR && value==0);
    result_length=20;stamp=0;
    assert(GuOsLastShutdown(&value)==STATUS_DATA_ERROR && value==0 && closes==queries && queries==7);
    puts("PASS: production shutdown leaf is query-only, width/type checked, rejects absent/error/zero data and closes every opened handle");
    return 0;
}
'''
path=out/'shutdown.c';path.write_text(prefix+leaf+main)
exe=out/'shutdown.exe'
subprocess.run([str(args.cc.resolve()),'-std=c11','-Wall','-Wextra','-Werror',str(path),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True,timeout=20)
