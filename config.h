// 引脚与常量（与 pico-mp3 的 sd_player 保持一致）
#pragma once

/* I2S 输出 */
#define PICO_AUDIO_I2S_DATA_PIN       11   /* DIN  */
#define PICO_AUDIO_I2S_CLOCK_PIN_BASE 12   /* BCLK, +1 = LRCLK */

/* USB 音频固定 48 kHz（主机负责重采样，避免 RP2040 上来回切时钟） */
#define USB_AC_FS        48000
#define USB_CHANNELS     2
#define USB_BYTES_PER_SAMPLE 2
