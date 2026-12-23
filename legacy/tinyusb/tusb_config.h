#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "usb_descriptors.h"
#include "config.h"

//--------------------------------------------------------------------
// 通用
//--------------------------------------------------------------------
#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS           OPT_OS_NONE
#endif

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG        2     /* 临时：打开断言定位 */
#endif

#define CFG_TUD_ENABLED       1
#define CFG_TUD_MAX_SPEED     OPT_MODE_FULL_SPEED

#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif
#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN        __attribute__ ((aligned(4)))
#endif

//--------------------------------------------------------------------
// 设备
//--------------------------------------------------------------------
#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE    64
#endif

//------------- 类 -------------//
#define CFG_TUD_AUDIO             1
#define CFG_TUD_CDC               1     // 调试串口（同一根 USB 线）
#define CFG_TUD_MSC               0
#define CFG_TUD_HID               0
#define CFG_TUD_MIDI              0
#define CFG_TUD_VENDOR            0

#define CFG_TUD_CDC_RX_BUFSIZE    128
#define CFG_TUD_CDC_TX_BUFSIZE    512

//--------------------------------------------------------------------
// 音频类
//--------------------------------------------------------------------
#define CFG_TUD_AUDIO_FUNC_1_DESC_LEN                   TUD_AUDIO_SPEAKER_STEREO_FB_DESC_LEN

#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_FORMAT_CORRECTION 0

#define CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE            USB_AC_FS

#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX              USB_CHANNELS

// 16 bit 采样放在 16 bit 槽里
#define CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX      USB_BYTES_PER_SAMPLE
#define CFG_TUD_AUDIO_FUNC_1_RESOLUTION_RX              16

#define CFG_TUD_AUDIO_ENABLE_EP_OUT                     1

#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX   TUD_AUDIO_EP_SIZE(CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE, CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX, CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX)
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ  8 * CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX   // 8 ms 软件 FIFO

// 反馈端点（异步 sink，由类驱动按 FIFO 水位算速率）
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP                1

#define CFG_TUD_AUDIO_FUNC_1_N_AS_INT                   1

#define CFG_TUD_AUDIO_FUNC_1_CTRL_BUF_SZ                64

#ifdef __cplusplus
}
#endif

#endif
