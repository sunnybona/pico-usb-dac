# pico-usb-dac —— 把 RP2040-Zero 变成 USB 声卡（UAC1 → I2S）
#
#   set PICO_SDK_PATH=E:\pico-sdk-2\pico-sdk
#   set PICO_EXTRAS_PATH=E:\pico-sdk-2\pico-extras
#   cmake -B build -DPICO_BOARD=waveshare_rp2040_zero -G Ninja
#   cmake --build build
#
# 说明：正式版走 pico-extras 自带的 usb_device 协议栈（UAC1）。
#       legacy/tinyusb/ 是早期用 tinyusb 写的那一版（Windows 上一开流就在
#       tud_task 里 panic("ep 01 was already available")），仅留作参考，不参与编译。

cmake_minimum_required(VERSION 3.13)

if (NOT DEFINED PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
  set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if (NOT DEFINED PICO_EXTRAS_PATH AND DEFINED ENV{PICO_EXTRAS_PATH})
  set(PICO_EXTRAS_PATH $ENV{PICO_EXTRAS_PATH})
endif()

set(PICO_BOARD waveshare_rp2040_zero CACHE STRING "Pico board")

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
include(${PICO_EXTRAS_PATH}/external/pico_extras_import.cmake)

project(pico_usb_dac C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(usb_dac
  usb_dac.c)

target_include_directories(usb_dac PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(usb_dac
  pico_stdlib
  usb_device
  pico_audio_i2s
  pico_multicore)

target_compile_definitions(usb_dac PRIVATE
  AUDIO_FREQ_MAX=48000
  PICO_USBDEV_USE_ZERO_BASED_INTERFACES=1        # 接口号从 0 起算
  PICO_USBDEV_MAX_DESCRIPTOR_SIZE=256            # 配置描述符比较长
  PICO_USBDEV_ISOCHRONOUS_BUFFER_STRIDE_TYPE=1   # 等时端点的数据缓冲排布
  PICO_AUDIO_I2S_MONO_OUTPUT=0
  PICO_AUDIO_I2S_MONO_INPUT=0)

pico_enable_stdio_usb(usb_dac 0)
pico_enable_stdio_uart(usb_dac 1)     # 调试信息走 UART（GP0/GP1），不影响 USB 音频
pico_add_extra_outputs(usb_dac)

pico_set_program_name(usb_dac "pico-usb-dac")
pico_set_program_version(usb_dac "2.0")
