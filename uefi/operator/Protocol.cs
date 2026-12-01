// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
using System;
using System.IO;
using System.Text;
namespace Ur4R3 {
 public sealed class Bank {
  public uint Enabled,Used,Outcome,Flags;public ulong Epoch,Attempt,LastAckBoot,LastAckAttempt;
  public Guid Session;public int Engine;
 }
 public sealed class Proof {public Bank Bank;public ulong Attempt,Epoch;public string LogHash;public ulong LogBytes;}
 public static class Protocol {
  public const string Global="{8be4df61-93ca-11d2-aa0d-00e098032b8c}";
  public const string Vendor="{fc20f435-1582-49a2-93a5-f1d7540837f4}";
  public const string FilePath="\\EFI\\GA104\\UR4\\AUTO-BOOT.efi";
  public static readonly Guid Source=new Guid("11111111-1111-4111-8111-111111111111"),Target=new Guid("22222222-2222-4222-8222-222222222222");
  public static bool Same(byte[] a,byte[] b){if(a==null||b==null||a.Length!=b.Length)return false;for(int i=0;i<a.Length;i++)if(a[i]!=b[i])return false;return true;}
  public static uint Crc(byte[] data){uint c=0xffffffff;foreach(byte v in data){c^=v;for(int j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(uint)-(int)(c&1));}return ~c;}
  static uint U32(byte[] d,int n){return BitConverter.ToUInt32(d,n);}static ulong U64(byte[] d,int n){return BitConverter.ToUInt64(d,n);}
  static Guid G(byte[] d,int n){byte[] b=new byte[16];Buffer.BlockCopy(d,n,b,0,16);return new Guid(b);}
  static void W(byte[] d,int n,uint v){Buffer.BlockCopy(BitConverter.GetBytes(v),0,d,n,4);}
  static void Q(byte[] d,int n,ulong v){Buffer.BlockCopy(BitConverter.GetBytes(v),0,d,n,8);}
  static byte[] Seal(byte[] d,int offset){Array.Clear(d,offset,4);W(d,offset,Crc(d));return d;}
  static void Header(byte[] d,int size,uint magic,int crc){
   if(d==null||d.Length!=size||U32(d,0)!=magic||BitConverter.ToUInt16(d,4)!=1||BitConverter.ToUInt16(d,6)!=size)throw new InvalidDataException("Firmware schema/length mismatch");
   byte[] b=(byte[])d.Clone();uint expected=U32(b,crc);Array.Clear(b,crc,4);if(Crc(b)!=expected)throw new InvalidDataException("Firmware CRC mismatch");
  }
  public static Bank ReadBank(byte[] d){
   Header(d,96,0x34425547,88);
   Bank b=new Bank();b.Enabled=U32(d,8);b.Used=U32(d,16);b.Outcome=U32(d,20);b.Epoch=U64(d,24);b.Session=G(d,32);
   b.Attempt=U64(d,48);b.Engine=BitConverter.ToInt32(d,56);b.Flags=U32(d,60);b.LastAckBoot=U64(d,64);b.LastAckAttempt=U64(d,72);
   if(b.Enabled>1||U32(d,12)!=7||b.Used>7||b.Epoch==0||b.Epoch>(UInt64.MaxValue>>3)||b.Session==Guid.Empty||U64(d,80)!=0||U32(d,92)!=0)throw new InvalidDataException("Invalid policy fields");
   bool valid=false;
   if(b.Outcome==0||b.Outcome==4)valid=b.Used==0&&b.Attempt==0&&b.Engine==-1&&b.Flags==0;
   if(b.Outcome==1)valid=b.Used>0&&b.Attempt==(b.Epoch<<3)+b.Used&&b.Engine==-1&&b.Flags==0;
   if(b.Outcome==2)valid=b.Used>0&&b.Attempt==(b.Epoch<<3)+b.Used&&b.Engine==0&&b.Flags==31;
   if(b.Outcome==3)valid=b.Enabled==0&&b.Used>0&&b.Attempt==(b.Epoch<<3)+b.Used;
   if(!valid)throw new InvalidDataException("Invalid policy lifecycle");return b;
  }
  public static byte[] NewBank(Guid session){
   if(session==Guid.Empty)throw new ArgumentException("Session required");byte[] d=new byte[96];W(d,0,0x34425547);d[4]=1;d[6]=96;
   W(d,8,1);W(d,12,7);Q(d,24,1);Buffer.BlockCopy(session.ToByteArray(),0,d,32,16);W(d,56,0xffffffff);Seal(d,88);ReadBank(d);return d;
  }
  public static byte[] Disable(byte[] old){ReadBank(old);byte[] d=(byte[])old.Clone();W(d,8,0);Seal(d,88);ReadBank(d);return d;}
  public static byte[] UpgradeUnspentBlueprint(byte[] old,Guid session){
   // Only a saved, never-enrolled initial blueprint may be upgraded. The
   // resume controller separately requires the LIVE firmware policy absent.
   Header(old,96,0x34425547,88);byte[] seven=NewBank(session),five=(byte[])seven.Clone();W(five,12,5);Seal(five,88);
   if(!Same(old,five))throw new InvalidDataException("Not the exact unspent five-attempt installation blueprint");
   return seven;
  }
  public static byte[] Acknowledge(byte[] old,ulong boot,ulong attempt){
   Bank b=ReadBank(old);if(b.Enabled!=1||b.Outcome!=2||b.Attempt!=attempt||boot==0||boot<=b.LastAckBoot||b.Epoch==(UInt64.MaxValue>>3))throw new InvalidDataException("Ack has no current eligible success");
   byte[] d=(byte[])old.Clone();W(d,16,0);W(d,20,4);Q(d,24,b.Epoch+1);Q(d,48,0);W(d,56,0xffffffff);W(d,60,0);Q(d,64,boot);Q(d,72,attempt);Seal(d,88);ReadBank(d);return d;
  }
  public static Proof ValidateProof(byte[] bank,byte[] guard,byte[] receipt,Guid session){
   Bank b=ReadBank(bank),g=ReadBank(guard);Header(receipt,176,0x34525547,168);
   if(b.Enabled!=1||b.Outcome!=2||g.Outcome!=2||b.Session!=session||!Same(bank,guard)||
    U32(receipt,8)!=4||U32(receipt,12)!=31||G(receipt,16)!=session||U64(receipt,32)!=b.Epoch||U64(receipt,40)!=b.Attempt||
    G(receipt,48)!=Source||G(receipt,64)!=Target||U64(receipt,80)!=0||BitConverter.ToInt32(receipt,88)!=0||U32(receipt,92)!=1||
    U32(receipt,96)!=49||U32(receipt,100)!=511||U32(receipt,104)!=1||U32(receipt,108)!=0||U32(receipt,172)!=0)
    throw new InvalidDataException("No matching current-boot engine and cleanup success");
   byte[] digest=new byte[32];Buffer.BlockCopy(receipt,120,digest,0,32);
   Proof p=new Proof();p.Bank=b;p.Epoch=b.Epoch;p.Attempt=b.Attempt;p.LogBytes=U64(receipt,112);p.LogHash=BitConverter.ToString(digest).Replace("-","").ToLowerInvariant();return p;
  }
  public static byte[] LoadOption(Guid session,uint number){
   return OptionPath(session,number,FilePath);
  }
  public static byte[] EngineOption(Guid session,uint number){return OptionPath(session,number,"\\EFI\\GA104\\UR4\\GA104-UR4.efi");}
  static byte[] OptionPath(Guid session,uint number,string file){
   if(session==Guid.Empty||number==0)throw new ArgumentException("Session/current partition number required");
   byte[] path=Encoding.Unicode.GetBytes(file+"\0"),desc=Encoding.Unicode.GetBytes("GA104 UR4 automatic unlock\0");
   using(MemoryStream s=new MemoryStream())using(BinaryWriter w=new BinaryWriter(s)){
    w.Write((uint)1);w.Write((ushort)(42+4+path.Length+4));w.Write(desc);
    w.Write((byte)4);w.Write((byte)1);w.Write((ushort)42);w.Write(number);w.Write((ulong)(321332969472L/512));w.Write((ulong)(805306368L/512));w.Write(Source.ToByteArray());w.Write((byte)2);w.Write((byte)2);
    w.Write((byte)4);w.Write((byte)4);w.Write((ushort)(4+path.Length));w.Write(path);w.Write(new byte[]{0x7f,0xff,4,0});
    w.Write((uint)0x344f5547);w.Write((ushort)1);w.Write((ushort)24);w.Write(session.ToByteArray());return s.ToArray();
   }
  }
  public static bool SameBootOption(byte[] actual,byte[] expected,uint currentNumber){
   if(actual==null||expected==null||actual.Length!=expected.Length||currentNumber==0)return false;
   int n=6;while(n+1<expected.Length&&(expected[n]!=0||expected[n+1]!=0))n+=2;n+=2;
   if(n+42>expected.Length||expected[n]!=4||expected[n+1]!=1)return false;
   uint got=U32(actual,n+4),old=U32(expected,n+4);if(got!=old&&got!=currentNumber)return false;
   byte[] copy=(byte[])actual.Clone();W(copy,n+4,old);return Same(copy,expected);
  }
  public static string LogName(Bank b){ulong key=b.Attempt;foreach(byte v in b.Session.ToByteArray())key=(key<<5)^(key>>59)^v;return "R"+key.ToString("x16");}
 }
}
