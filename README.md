# pico-usb-dac · 把 RP2040 变成 USB 声卡

插上 USB，电脑里就多出一个叫 **pico-usb-dac** 的播放设备，选它出声，音频从 I2S 送给
MAX98357A / PCM5102A。相当于一个 **48 kHz / 16 bit / 立体声的 USB DAC（UAC1）**。

> 姊妹工程：[pico-mp3](../pico-mp3)（SD 卡 MP3/WAV 播放器）。I2S 输出、引脚、DMA 约定完全一致，
> 只是把“SD 卡 + Helix 解码”换成“USB 音频类”。解码交给电脑，RP2040 只做搬运。

## 原理

```
PC ──USB 等时端点(48k/16bit/立体声，1ms 一包 192 B)──> pico-extras usb_device
      ──收包回调──> 音量/静音处理 ──> pico_audio_i2s 环形缓冲 ──I2S──> MAX98357A ──> 喇叭
```

- 协议栈用 **pico-extras 自带的 `usb_device`**（UAC1，仿 `pico-playground/apps/usb_sound_card`），
  Windows/macOS/Linux 免驱。
- 输入端点了 **同步（feedback）端点**：每 1 ms 回一个 10.14 定点的“我实际需要多少采样”，
  主机据此微调每包长度，吸收两边晶振误差，长时间播放不会越来越空或越来越满。
- I2S 由 `pico_audio_i2s`（PIO + DMA）驱动，双缓冲连续供数，CPU 占用很低。

延迟：USB 侧约 1–2 ms + I2S 环形缓冲若干毫秒，实测 20 s 长播时间轴无漂移。

## 接线

| I2S（MAX98357A / PCM5102A） | RP2040-Zero |
| --- | --- |
| DIN / SDIN | GP11 |
| BCLK / BCK | GP12 |
| LRCLK / LRCK | GP13 |
| VIN | 5 V（VBUS） |
| GND | GND |

调试串口若要用：UART0 的 TX=GP0、RX=GP1，115200。

### MAX98357A 细节

| 模块脚 | 接法 | 说明 |
| --- | --- | --- |
| VIN | 5 V（VBUS） | 别从 3V3 取电，响度差很多且容易削顶 |
| GND | GND | 与板子共地 |
| DIN | GP11 | 数据 |
| BCLK | GP12 | 位时钟 |
| LRC | GP13 | 左右声道时钟 |
| SD | 悬空 | 悬空 = 输出 (L+R)/2 单声道；接 VDD = 右声道；经 100 kΩ 接 VDD = 左声道；接 GND = 关断 |
| GAIN | 悬空 | 悬空 9 dB；接 GND 15 dB；接 VDD 3 dB；100 kΩ 到 VDD 6 dB；100 kΩ 到 GND 12 dB |

- 喇叭两个螺丝端子是 **差分输出**：两端都不许接地，也不要接耳机（D 类直推耳机容易烧）。
- **要真立体声必须两片**：共用 BCLK/LRC/DIN，一片 SD→VDD（右声道），另一片 SD 经 100 kΩ→VDD（左声道），GAIN 设成一样。单片悬空 SD 只能得到混成一声的 (L+R)/2。
- 供电去耦：VIN 就近并 100 µF 电解 + 100 nF 瓷片，电源线短而粗，地线单独回板子 GND —— 功放拉电流时 5 V 跌落会表现为“偶有杂音、播一会儿声音变大”。
- MAX98357A 不需要 MCLK，正好对上本工程只输出 BCLK/LRC/DIN 的 I2S。

## 构建与烧写

```bat
set PICO_SDK_PATH=E:\pico-sdk-2\pico-sdk
set PICO_EXTRAS_PATH=E:\pico-sdk-2\pico-extras
cmake -B build -DPICO_BOARD=waveshare_rp2040_zero -G Ninja
cmake --build build
```

产物 `build/usb_dac.uf2`。

烧写两种方式：

1. 冷启动（**目前唯一可靠的方式**）：按住 BOOTSEL 插 USB，出现 `RPI-RP2` 盘后排
   `picotool load -x build\usb_dac.uf2`（或把 uf2 拖进 `RPI-RP2`）。
2. 板子已经在跑固件时：`tools\enter_bootsel.ps1` 播一段“暗号音”想让板子自己进 BOOTSEL，
   **实测在 Windows 共享模式下不成立**，见下。

> 暗号音原理：收数回调里检测“连续 ≥3 个满幅平坦直流包（先 +满幅、后 −满幅）”，命中就
> `reset_usb_boot()`。判定本身没问题，但 WinMM/WASAPI 共享模式送进端点的流会先过 Windows
> 音频引擎（格式转换、限幅、混音），直流台阶到固件时已经不是平坦台阶，所以触发不了。
> 精确样本值版（8 帧 `0x7FFF` + 8 帧 `0x8000`）同样失败。要真正免手按，只有两条路：
> 接 UART 用串口命令，或改用 WASAPI 独占模式发暗号音（绕过音频引擎，数据位精确）。

## 电脑上怎么用

1. 插上板子，系统自动识别为 **pico-usb-dac**（UAC1，系统自带 `usbaudio.sys`）。
2. 右下角音量图标 → 输出设备选 **pico-usb-dac**。
3. 播放任意音乐/视频。系统音量滑块直接控制板子里的数字增益（-91…0 dB，1 dB 步进，走 UAC1 功能单元），
   静音键也有效。
4. 所有采样率由系统重采样到 48 kHz，44.1k 的歌照样能放。

自测脚本（WinMM 打 440 Hz 正弦）：

```powershell
.\tools\play_test.ps1 -Index 0 -Rate 48000 -Seconds 10 -Volume FFFFFFFF
```

返回 `播完=True … 实际用时 10.0s / 期望 10s` 就说明等时流跑满、没有被主机中途掐掉；
音量字段会回读，用来验证音量控制是否生效。

## 排障

**有设备但没声音**
- 先确认功放侧：MAX98357A 的 SD 脚悬空即开，GAIN 悬空 = 9 dB；
- 用 `play_test.ps1` 播 440 Hz，同时摸喇叭确认；
- 供电：功放 VIN 从 VBUS 取，并 100 µF + 100 nF，别从 3V3 取电。

**咔哒 / 爆音**
优先查供电与地线（同上），其次把 USB 直插主板口，别过扩展坞。

**设备掉了 / 认不到**
- 换一根能传数据的线；
- 本版固件没有自动回 BOOTSEL 的兜底（UAC1 版很稳定，不需要），若真刷坏，按住 BOOTSEL 插 USB 重刷。

## 目录

```
usb_dac.c         正式固件（UAC1 声卡，I2S 输出）
config.h          I2S 引脚
lufa/             LUFA 的 UAC1 描述符定义（编译期用，MIT）
tools/play_test.ps1      打测试音 + 读音量
tools/enter_bootsel.ps1  播“暗号音”让板子进 BOOTSEL
legacy/tinyusb/  早期 tinyusb UAC2 版（Windows 一开流就在 tud_task 里
                  panic("ep 01 was already available")），仅留档，不参与编译
```

## 许可

- `usb_dac.c` 基于 Raspberry Pi 官方示例 `pico-playground/apps/usb_sound_card`（BSD-3-Clause）改写；
- LUFA `AudioClassCommon.h` / `StdDescriptors.h`：MIT（见 `lufa/LICENSE.TXT`）；
- pico-extras `usb_device`、`pico_audio_i2s`：BSD-3-Clause；
- 本工程改动部分 MIT。
