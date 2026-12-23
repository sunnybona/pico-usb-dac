# 向 pico-usb-dac 播放测试音（WinMM waveOut，指定设备索引）
#   .\play_test.ps1 -Index 0 -Rate 48000 -Seconds 10 [-Volume 0xFFFFFFFF] [-Freq 440]
param(
    [int]$Index = 0,
    [int]$Rate = 48000,
    [int]$Seconds = 5,
    [double]$Freq = 440,
    [string]$Volume = "FFFFFFFF"
)

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Threading;
public class PicoDacPlay {
  [StructLayout(LayoutKind.Sequential)] public struct WFX { public ushort tag; public ushort ch; public uint rate; public uint avg; public ushort align; public ushort bits; public ushort cb; }
  [StructLayout(LayoutKind.Sequential)] public struct HDR { public IntPtr data; public uint len; public uint rec; public IntPtr user; public uint flags; public uint loops; public IntPtr next; public IntPtr res; }
  [DllImport("winmm.dll")] public static extern uint waveOutOpen(out IntPtr h, IntPtr id, ref WFX f, IntPtr cb, IntPtr inst, uint fl);
  [DllImport("winmm.dll")] public static extern uint waveOutPrepareHeader(IntPtr h, ref HDR d, int sz);
  [DllImport("winmm.dll")] public static extern uint waveOutWrite(IntPtr h, ref HDR d, int sz);
  [DllImport("winmm.dll")] public static extern uint waveOutUnprepareHeader(IntPtr h, ref HDR d, int sz);
  [DllImport("winmm.dll")] public static extern uint waveOutClose(IntPtr h);
  [DllImport("winmm.dll")] public static extern uint waveOutSetVolume(IntPtr h, uint v);
  [DllImport("winmm.dll")] public static extern uint waveOutGetVolume(IntPtr h, out uint v);
  static byte[] keep;
  public static string Play(int idx,int rate,int sec,double freq,uint vol){
    int n=rate*sec; keep=new byte[n*4];
    for(int i=0;i<n;i++){ short s=(short)(9000*Math.Sin(2*Math.PI*freq*i/rate)); keep[i*4]=(byte)(s&0xFF); keep[i*4+1]=(byte)((s>>8)&0xFF); keep[i*4+2]=keep[i*4]; keep[i*4+3]=keep[i*4+1]; }
    WFX f=new WFX(); f.tag=1; f.ch=2; f.rate=(uint)rate; f.bits=16; f.align=4; f.avg=(uint)(rate*4);
    IntPtr h; uint r=waveOutOpen(out h,(IntPtr)idx,ref f,IntPtr.Zero,IntPtr.Zero,0); if(r!=0) return "waveOutOpen 失败 "+r;
    uint setr=waveOutSetVolume(h,vol); uint got; waveOutGetVolume(h,out got);
    IntPtr buf=Marshal.AllocHGlobal(keep.Length); Marshal.Copy(keep,0,buf,keep.Length);
    HDR d=new HDR(); d.data=buf; d.len=(uint)keep.Length; waveOutPrepareHeader(h,ref d,Marshal.SizeOf(typeof(HDR)));
    r=waveOutWrite(h,ref d,Marshal.SizeOf(typeof(HDR))); if(r!=0){ waveOutClose(h); return "waveOutWrite 失败 "+r; }
    DateTime t0=DateTime.Now;
    while(((d.flags & 1)==0) && (DateTime.Now-t0).TotalSeconds < sec+10) Thread.Sleep(50);
    bool done=(d.flags & 1)!=0;
    waveOutUnprepareHeader(h,ref d,Marshal.SizeOf(typeof(HDR))); waveOutClose(h); Marshal.FreeHGlobal(buf);
    return "播完="+done+"  音量(设 0x"+vol.ToString("X8")+" setrc="+setr+" 回读 0x"+got.ToString("X8")+")  实际用时 "+((DateTime.Now-t0).TotalSeconds).ToString("0.00")+"s / 期望 "+sec+"s";
  }
}
'@

$v = [Convert]::ToUInt32($Volume, 16)
[PicoDacPlay]::Play($Index, $Rate, $Seconds, $Freq, $v)
