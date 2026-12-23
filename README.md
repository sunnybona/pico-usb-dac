# pico-usb-dac · 把 RP2040 变成 USB 声卡

插上 USB，电脑里就多出一个叫 **pico-usb-dac** 的播放设备，选它出声，音频从 I2S 送到
MAX98357A / PCM5102A。相当于一个 48 kHz / 16 bit / 立体声的 USB DAC。

> 本工程是从 [pico-mp3](../pico-mp3)（SD 卡播放器）拆出来的姊妹工程：
> I2S 输出、引脚、DMA 约定完全一致，只是把"SD 卡 + Helix 解码"换成了"USB 音频类"。
> 解码交给电脑，RP2040 只做搬运，CPU 占用很低，不会再有解码余量问题。

## 原理

```
PC ──USB 等时端点(48k/16bit/立体声)──> tinyusb FIFO
      ──按 I2S 节奏取数──> pico-extras audio_i2s ──I2S──> MAX98357A ──> 喇叭
```

三个关键设计：

1. **取数节奏由 I2S 决定**。每次要装一个 128 样本的音频缓冲时才去 USB 取，
   消费速率就是真实输出速率，主机的反馈值才准。
2. **异步端点 + 反馈**（`AUDIO_FEEDBACK_METHOD_FIFO_COUNT`）。主机按反馈调整每帧发送量，
   吸收晶振误差，长放几小时也不会越放越空/越放越满。
3. **数据不够就补静音**，绝不阻塞。欠载次数在状态行里能看到。

延迟：6 个缓冲 × 128 样本 ≈ 16 ms + USB 侧约 8 ms ≈ **25 ms 左右**。

## 接线

与 pico-mp3 完全一致：

| I2S（MAX98357A / PCM5102A） | RP2040 |
| --- | --- |
| DIN / SDIN | GP11 |
| BCLK / BCK | GP12 |
| LRCLK / LRCK | GP13 |
| VIN | 5 V（VBUS） |
| GND | GND |

## 构建

```bat
set PICO_SDK_PATH=C:\pico-sdk-2
set PICO_EXTRAS_PATH=C:\pico-extras
cmake -B build -DPICO_BOARD=waveshare_rp2040_zero -G Ninja
cmake --build build
```

产物 `build/usb_dac.uf2`。首次烧写：按住 BOOTSEL 插 USB，把 uf2 拖到 `RPI-RP2`。
之后固件在跑时可以直接 `picotool load -f -x build/usb_dac.uf2`。

## 电脑上怎么用

1. 插上板子，Windows 会自己装好（UAC2 是系统自带 `usbaudio2.sys`，不用驱动）。
2. 右下角音量图标 → 选择输出设备 **pico-usb-dac**。
3. 播放任意音乐/视频即可。系统音量滑块直接控制板子上的数字增益（-50…0 dB，1 dB 步进），
   静音键也有效——这是描述符里做了 UAC2 功能单元。
4. 所有采样率都由系统重采样到 48 kHz，所以你放 44.1k 的歌也没问题。

## 调试串口（同一根 USB 线）

板子同时枚举一个 CDC 串口，115200 打开能看到：

```
[boot] usb-dac ready: 48000 Hz / 16 bit / stereo
[usb] mounted
[usb] stream start 48k/16bit/stereo
[stat] stream  buf=1502  in=24000 f  under=0  silence=0 f  vol=0.0 dB  fifo=336 B
```

每 2 秒一行。看三个数就够：

| 字段 | 含义 |
| --- | --- |
| `in=NNNN f` | 这 2 秒从 USB 取到的帧数，48 kHz 时应约 96000 |
| `under=` | 取数时数据不足的次数，正常应恒为 0 |
| `fifo=` | 软件 FIFO 里的字节数，稳定在某几百字节说明时钟跟得上 |

发一个 `b` 字母可以让板子进 BOOTSEL。

## 排障

**电脑里看不到设备**
- 确认数据线不是"只充电"线；
- 固件有兜底：15 s 内主机没认到设备就当启动失败重启，连续 3 次自动进 BOOTSEL（出现 `RPI-RP2` 盘），
  所以描述符写错也不会把板子锁死。

**有设备但没声音**
- 先确认喇叭那侧：把音量调到 50%，播放系统提示音；
- MAX98357A 的 SD 脚要拉高（默认就是高），GAIN 脚悬空是 9 dB；
- 用状态行验证数据到底有没有进来：`in=` 在涨、`under=0` 就说明音频数据是通的，问题在功放/供电。

**咔哒声 / 偶发爆音**
和 pico-mp3 一样优先查供电：功放 VIN 并 470 µF + 100 nF，别从 3V3 取电，SPI/USB 线远离喇叭线。

**声音一卡一卡**
看 `under=` 是否在涨。在涨说明主机没按反馈发够数据（多发生在 USB 集线器/扩展坞后面），
直插主板 USB 口再试。

## 许可

- TinyUSB（MIT）：UAC2 描述符与回调结构参考其 `uac2_speaker_fb` 示例；
- pico-extras `pico_audio_i2s`：I2S 输出；
- 本工程代码 MIT。
