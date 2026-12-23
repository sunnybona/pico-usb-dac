# 让 pico-usb-dac 自己滚进 ROM BOOTSEL（不用手按按键）
#   原理：固件在 UAC1 收数回调里找“直流台阶”：先 ≥3 个包全是 +满幅平坦直流，
#         紧接着 ≥3 个包全是 -满幅平坦直流 → reset_usb_boot()
#   用法：.\enter_bootsel.ps1 [-Index 0]
param(
    [int]$Index = 0
)

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public class PicoDacBootsel {
  [StructLayout(LayoutKind.Sequential)] public struct WFX { public ushort tag; public ushort ch; public uint rate; public uint avg; public ushort align; public ushort bits; public ushort cb; }
  [StructLayout(LayoutKind.Sequential)] public struct HDR { public IntPtr data; public uint len; public uint rec; public IntPtr user; public uint flags; public uint loops; public IntPtr next; public IntPtr res; }
  [DllImport("winmm.dll")] public static extern uint waveOutOpen(out IntPtr h, IntPtr id, ref WFX f, IntPtr cb, IntPtr inst, uint fl);
  [DllImport("winmm.dll")] public static extern uint waveOutPrepareHeader(IntPtr h, ref HDR d, int sz);
  [DllImport("winmm.dll")] public static extern uint waveOutWrite(IntPtr h, ref HDR d, int sz);
  [DllImport("winmm.dll")] public static extern uint waveOutClose(IntPtr h);
  [DllImport("winmm.dll")] public static extern uint waveOutSetVolume(IntPtr h, uint v);
  public static uint Send(int idx){
    // 48kHz/16bit/stereo：60ms 静音 → 30ms +满幅直流 → 30ms -满幅直流 → 60ms 静音
    int frames = 8640;              // 180 ms
    byte[] buf = new byte[frames*4];
    int a = 2880;                   // 60 ms
    for (int f = a; f < a + 1440; f++) {           // 30 ms  +32767
      buf[f*4] = 0xFF; buf[f*4+1] = 0x7F; buf[f*4+2] = 0xFF; buf[f*4+3] = 0x7F; }
    for (int f = a + 1440; f < a + 2880; f++) {    // 30 ms  -32768
      buf[f*4] = 0x00; buf[f*4+1] = 0x80; buf[f*4+2] = 0x00; buf[f*4+3] = 0x80; }
    WFX fmt = new WFX(); fmt.tag=1; fmt.ch=2; fmt.rate=48000; fmt.bits=16; fmt.align=4; fmt.avg=48000*4;
    IntPtr h; uint r = waveOutOpen(out h,(IntPtr)idx,ref fmt,IntPtr.Zero,IntPtr.Zero,0);
    if (r != 0) return r;
    waveOutSetVolume(h, 0xFFFFFFFFu);               // 音量拉满，保证直流不被软件音量压低
    IntPtr p = Marshal.AllocHGlobal(buf.Length); Marshal.Copy(buf,0,p,buf.Length);
    HDR hd = new HDR(); hd.data=p; hd.len=(uint)buf.Length;
    waveOutPrepareHeader(h,ref hd,Marshal.SizeOf(typeof(HDR)));
    r = waveOutWrite(h,ref hd,Marshal.SizeOf(typeof(HDR)));
    System.Threading.Thread.Sleep(500);
    waveOutClose(h); Marshal.FreeHGlobal(p);
    return r;
  }
}
'@

$rc = [PicoDacBootsel]::Send($Index)
if ($rc -ne 0) { "waveOut 返回 $rc（设备索引可能不对）"; exit 1 }

for ($i = 0; $i -lt 60; $i++) {
    $v = (Get-Volume | Where-Object FileSystemLabel -eq 'RPI-RP2').DriveLetter
    if ($v) { "已进入 BOOTSEL，盘符 $v" ; exit 0 }
    Start-Sleep -Milliseconds 250
}
"没等到 RPI-RP2 —— 请手按 BOOTSEL"
exit 1
