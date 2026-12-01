// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
using System;
using System.IO;
using System.Text;
using System.Runtime.InteropServices;
using System.ComponentModel;
namespace Ur4R3 {
public sealed class Variable { public bool Exists; public uint Attributes; public byte[] Data; public Variable(bool e,uint a,byte[] d){Exists=e;Attributes=a;Data=d;} }
 // This class is never constructed by offline tests. Privilege is scoped to
 // the current process token and restored to its previous state on Dispose.
 public sealed class FirmwareSession : IDisposable {
  [StructLayout(LayoutKind.Sequential)] struct Luid{public uint Low;public int High;}
  [StructLayout(LayoutKind.Sequential)] struct Privileges{public uint Count;public Luid Luid;public uint Attributes;}
  [DllImport("advapi32.dll",SetLastError=true)]static extern bool OpenProcessToken(IntPtr process,uint access,out IntPtr token);
  [DllImport("advapi32.dll",CharSet=CharSet.Unicode,SetLastError=true)]static extern bool LookupPrivilegeValue(string system,string name,out Luid luid);
  [DllImport("advapi32.dll",SetLastError=true)]static extern bool AdjustTokenPrivileges(IntPtr token,bool disable,ref Privileges state,uint length,out Privileges previous,out uint returned);
  [DllImport("kernel32.dll")]static extern IntPtr GetCurrentProcess();
  [DllImport("kernel32.dll",SetLastError=true)]static extern bool CloseHandle(IntPtr handle);
  [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]static extern uint GetFirmwareEnvironmentVariableExW(string name,string guid,[Out]byte[] data,uint size,out uint attributes);
  [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]static extern bool SetFirmwareEnvironmentVariableExW(string name,string guid,byte[] data,uint size,uint attributes);
  IntPtr token;Privileges previous;bool disposed;
  public FirmwareSession() {
   if(!OpenProcessToken(GetCurrentProcess(),0x28,out token))throw new Win32Exception(Marshal.GetLastWin32Error());
   try {
    Luid luid;if(!LookupPrivilegeValue(null,"SeSystemEnvironmentPrivilege",out luid))throw new Win32Exception(Marshal.GetLastWin32Error());
    Privileges state=new Privileges();state.Count=1;state.Luid=luid;state.Attributes=2;uint returned;
    if(!AdjustTokenPrivileges(token,false,ref state,(uint)Marshal.SizeOf(typeof(Privileges)),out previous,out returned))throw new Win32Exception(Marshal.GetLastWin32Error());
    int error=Marshal.GetLastWin32Error();if(error!=0)throw new Win32Exception(error);
   }catch{CloseHandle(token);token=IntPtr.Zero;throw;}
  }
  public Variable Read(string name,string guid) {
   if(disposed)throw new ObjectDisposedException("FirmwareSession");
   byte[] data=new byte[65536];uint attrs;uint size=GetFirmwareEnvironmentVariableExW(name,guid,data,(uint)data.Length,out attrs);
   if(size==0){int error=Marshal.GetLastWin32Error();if(error==203)return new Variable(false,0,new byte[0]);throw new Win32Exception(error,"Read "+name);}
   if(size>data.Length)throw new InvalidDataException("Oversized firmware value");
   Array.Resize(ref data,(int)size);return new Variable(true,attrs,data);
  }
  public void Write(string name,string guid,byte[] data,uint attrs) {
   if(disposed)throw new ObjectDisposedException("FirmwareSession");
   if(data==null||data.Length==0)throw new ArgumentException("Write requires data");
   if(!SetFirmwareEnvironmentVariableExW(name,guid,data,(uint)data.Length,attrs))throw new Win32Exception(Marshal.GetLastWin32Error(),"Write "+name);
   Variable read=Read(name,guid);if(!read.Exists||read.Attributes!=attrs||!Protocol.Same(read.Data,data))throw new InvalidDataException("Firmware write readback differs: "+name);
  }
  public void Delete(string name,string guid) {
   if(disposed)throw new ObjectDisposedException("FirmwareSession");
   if(!SetFirmwareEnvironmentVariableExW(name,guid,null,0,0))throw new Win32Exception(Marshal.GetLastWin32Error(),"Delete "+name);
   if(Read(name,guid).Exists)throw new InvalidDataException("Firmware delete readback differs: "+name);
  }
  public void Dispose() {
   if(disposed)return;disposed=true;
   if(token!=IntPtr.Zero){if(previous.Count!=0){Privileges ignored;uint n;AdjustTokenPrivileges(token,false,ref previous,(uint)Marshal.SizeOf(typeof(Privileges)),out ignored,out n);}CloseHandle(token);token=IntPtr.Zero;}
  }
 }
}
