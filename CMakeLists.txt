# pico-usb-dac —— 把 RP2040-Zero 变成 USB 声卡（UAC2 → I2S）
#
#   set PICO_SDK_PATH=C:\pico-sdk-2
#   set PICO_EXTRAS_PATH=C:\pico-extras
#   cmake -B build -DPICO_BOARD=waveshare_rp2040_zero -G Ninja
#   cmake --build build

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
  usb_dac.c
  usb_descriptors.c)

target_include_directories(usb_dac PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(usb_dac
  pico_stdlib
  pico_unique_id
  hardware_pio
  hardware_watchdog
  pico_audio_i2s
  tinyusb_device)

# 不用 SDK 自带的 stdio（避免和自建 CDC 抢 tinyusb），串口就是描述符里的 CDC
pico_enable_stdio_usb(usb_dac 0)
pico_enable_stdio_uart(usb_dac 0)
pico_add_extra_outputs(usb_dac)

# 软进 BOOTSEL：1200 波特率触发 + VENDOR 接口
target_compile_definitions(usb_dac PRIVATE
  PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=1
  PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=1)

pico_set_program_name(usb_dac "pico-usb-dac")
pico_set_program_version(usb_dac "1.0")
