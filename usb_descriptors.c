/* USB 描述符实现：UAC2 扬声器 + CDC 串口 */

#include <string.h>
#include "tusb.h"
#include "pico/unique_id.h"
#include "usb_descriptors.h"
#include "config.h"

//--------------------------------------------------------------------+
// 设备描述符
//--------------------------------------------------------------------+
#define USB_VID 0x2E8A
#define USB_PID 0x4010  /* 用树莓派 VID，方便各类 USB 直通/过滤规则识别 */

tusb_desc_device_t const desc_device =
{
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,

    // 复合设备用 IAD：MISC/COMMON/IAD
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

uint8_t const * tud_descriptor_device_cb(void)
{
  return (uint8_t const *) &desc_device;
}

//--------------------------------------------------------------------+
// 配置描述符
//--------------------------------------------------------------------+
#define CONFIG_TOTAL_LEN  (TUD_CONFIG_DESC_LEN + TUD_AUDIO_SPEAKER_STEREO_FB_DESC_LEN + TUD_CDC_DESC_LEN)

#define EPNUM_AUDIO_OUT   0x01
#define EPNUM_AUDIO_FB    0x01
#define EPNUM_CDC_NOTIF   0x02
#define EPNUM_CDC_OUT     0x03
#define EPNUM_CDC_IN      0x03

uint8_t const desc_configuration[] =
{
  TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 250),

  // CDC：接口 0/1，通知 EP 0x82，数据 EP 0x03/0x83
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 0, EPNUM_CDC_NOTIF | 0x80, 8,
                     EPNUM_CDC_OUT, EPNUM_CDC_IN | 0x80, 64),

  // UAC2 扬声器：接口 2/3，数据 EP 0x01，反馈 EP 0x81
  TUD_AUDIO_SPEAKER_STEREO_FB_DESCRIPTOR(ITF_NUM_AUDIO_CONTROL, 4,
                                         CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX,
                                         CFG_TUD_AUDIO_FUNC_1_RESOLUTION_RX,
                                         EPNUM_AUDIO_OUT,
                                         CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX,
                                         EPNUM_AUDIO_FB | 0x80, 4),
};

uint8_t const * tud_descriptor_configuration_cb(uint8_t index)
{
  (void) index;
  return desc_configuration;
}

//--------------------------------------------------------------------+
// 字符串描述符
//--------------------------------------------------------------------+
enum {
  STRID_LANGID = 0,
  STRID_MANUFACTURER,
  STRID_PRODUCT,
  STRID_SERIAL,
};

char const *string_desc_arr[] =
{
  (const char[]) { 0x09, 0x04 },     // 0: en-US
  "sunnybona",                       // 1: 制造商
  "pico-usb-dac",                    // 2: 产品名（Windows 里显示的名字）
  NULL,                              // 3: 序列号，用芯片唯一 ID 生成
  "pico-usb-dac Speakers",           // 4: 音频接口名
};

static uint16_t _desc_str[32 + 1];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
  (void) langid;
  size_t chr_count;

  switch (index) {
    case STRID_LANGID:
      memcpy(&_desc_str[1], string_desc_arr[0], 2);
      chr_count = 1;
      break;

    case STRID_SERIAL: {
      char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
      pico_get_unique_board_id_string(serial, sizeof(serial));
      chr_count = strlen(serial);
      if (chr_count > 32) chr_count = 32;
      for (size_t i = 0; i < chr_count; i++) _desc_str[1 + i] = (uint8_t) serial[i];
      break;
    }

    default: {
      if (!(index < sizeof(string_desc_arr) / sizeof(string_desc_arr[0]))) return NULL;
      const char *str = string_desc_arr[index];
      chr_count = strlen(str);
      if (chr_count > 32) chr_count = 32;
      for (size_t i = 0; i < chr_count; i++) _desc_str[1 + i] = (uint8_t) str[i];
      break;
    }
  }

  _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
  return _desc_str;
}
