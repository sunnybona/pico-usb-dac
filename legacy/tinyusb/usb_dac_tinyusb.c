/* usb_dac.c —— 把 RP2040 变成一个 USB 声卡（UAC2 扬声器），声音从 I2S 送出
 *
 * 数据流：PC → USB 等时端点(48 kHz/16 bit/立体声) → tinyusb FIFO
 *        → 本文件按 I2S 的节奏取数 → pico-extras audio_i2s → MAX98357A / PCM5102A
 *
 * 关键点
 *  - 取数节奏由 I2S 决定（不是由 USB 决定）：每次要装一个 audio_buffer 时才去 USB 取，
 *    这样"消费速率"就是真实输出速率，类驱动据此算出的反馈值才是准的。
 *  - 异步端点 + 反馈（AUDIO_FEEDBACK_METHOD_FIFO_COUNT）：主机按反馈调整每帧发送量，
 *    吸收晶振误差，长时间播放不会累积漂移。
 *  - USB 数据不够时补静音并计数，不阻塞、不死等。
 *
 * 同一根 USB 线还带一个 CDC 串口，用来打印状态（收到多少字节、欠载次数、音量）。
 *
 * 许可：TinyUSB (MIT) 的 UAC2 描述符与回调结构，pico-extras 的 I2S 驱动。
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

#include "config.h"          /* 必须先于 audio_i2s.h：它只在未定义时才给默认引脚 */

#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"
#include "hardware/pio.h"
#include "pico/audio_i2s.h"

#include "tusb.h"
#include "usb_descriptors.h"

/* ---------------- 音频参数 ---------------- */
#define SAMPLES_PER_BUFFER 128                    /* 2.67 ms @48k */
#define POOL_BUFFERS       6                      /* 约 16 ms 队列 */
#define FRAME_BYTES        (USB_CHANNELS * USB_BYTES_PER_SAMPLE)

static struct audio_buffer_pool *ap = NULL;
static audio_format_t *g_fmt = NULL;

/* ---------------- 状态统计 ---------------- */
static volatile uint32_t frames_in = 0;       /* 从 USB 取到的帧数 */
static volatile uint32_t buffers_out = 0;     /* 已交给 I2S 的缓冲数 */
static volatile uint32_t underruns = 0;       /* 取数时数据不足的次数 */
static volatile uint32_t silence_frames = 0;  /* 补静音的帧数 */
static volatile bool streaming = false;       /* 主机是否已切到 alt=1 */
static uint32_t g_last_bc = 0, g_boots = 0;   /* 临时定位用 */
static volatile uint8_t g_itf_msg = 0;        /* 1=stream start 2=stream stop */

/* ---------------- 临时定位：用看门狗 scratch 记"死在哪一步" ---------------- */
#define BC(x)  (watchdog_hw->scratch[1] = (uint32_t)(x))

/* 硬故障抓现场（naked：不能在进函数前压栈，否则栈帧偏移就错了）
   scratch[3] = 0xF0000000|PC  scratch[4] = LR  scratch[5] = xPSR */
void __attribute__((naked)) isr_hardfault(void)
{
    __asm volatile (
        "movs r0, #4            \n"
        "mov  r1, lr            \n"
        "tst  r0, r1            \n"
        "beq  1f                \n"
        "mrs  r0, psp           \n"
        "b    2f                \n"
        "1: mrs  r0, msp        \n"
        "2: ldr  r1, =0x40058000 \n"
        "ldr  r2, [r0, #24]     \n"
        "ldr  r3, =0xF0000000   \n"
        "orr  r2, r3            \n"
        "str  r2, [r1, #0x18]   \n"
        "ldr  r2, [r0, #20]     \n"
        "str  r2, [r1, #0x1C]   \n"
        "ldr  r2, [r0, #28]     \n"
        "str  r2, [r1, #0x20]   \n"
        "ldr  r1, =0xE000ED0C   \n"
        "ldr  r2, =0x05FA0004   \n"
        "str  r2, [r1]          \n"
        "3: b 3b                \n");
}

/* 事件轨迹：放在 .uninitialized_data，软复位后内容还在，用来复盘"死前发生了什么" */
__attribute__((section(".uninitialized_data"))) static volatile uint32_t g_tr[16];
__attribute__((section(".uninitialized_data"))) static volatile uint32_t g_tr_n;
#define TR(v) do { g_tr[g_tr_n & 15u] = (uint32_t)(v); g_tr_n = g_tr_n + 1u; } while (0)

/* 抓 panic 的调用者（靠 -Wl,--wrap=panic 拦截） */
void __attribute__((noreturn)) __wrap_panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    uint32_t ep = (uint32_t) va_arg(ap, int);
    va_end(ap);
    TR(0xEE00u | (ep & 0xFFu));
    watchdog_hw->scratch[6] = (uint32_t)(uintptr_t) __builtin_return_address(0);
    watchdog_hw->scratch[5] = (uint32_t)(uintptr_t) fmt;
    watchdog_hw->scratch[4] = ep;
    watchdog_hw->scratch[7] = 0xBEEF0000u;
    *(volatile uint32_t *) 0xE000ED0Cu = 0x05FA0004u;
    while (true) { }
}

/* 抓 _exit 的调用者（谁在自杀）：返回地址进 scratch，然后复位 */
void __attribute__((noreturn)) _exit(int status)
{
    watchdog_hw->scratch[6] = (uint32_t)(uintptr_t) __builtin_return_address(0);
    watchdog_hw->scratch[5] = (uint32_t)(uintptr_t) __builtin_return_address(1);
    watchdog_hw->scratch[7] = 0xDEAD0000u | ((uint32_t) status & 0xFFFFu);
    *(volatile uint32_t *) 0xE000ED0Cu = 0x05FA0004u;
    while (true) { }
}

/* ---------------- 音量 / 静音（UAC2 功能单元） ---------------- */
static volatile int16_t volume_q8[USB_CHANNELS + 1];   /* 1/256 dB，下标 0 = master */
static volatile bool mute_on[USB_CHANNELS + 1];
static float gain_now = 1.0f;
static float gain_cached = -1.0f;

static void gain_update(void)
{
    int16_t v = volume_q8[0];
    bool m = mute_on[0];
    float g = m ? 0.0f : powf(10.0f, ((float) v / 256.0f) / 20.0f);
    if (g > 1.0f) g = 1.0f;      /* 描述符里最大 0 dB，保险起见再限一次 */
    gain_cached = g;
}

/* ---------------- CDC 打印 ---------------- */
static void dbg(const char *fmt, ...)
{
    if (!tud_cdc_connected()) return;
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        tud_cdc_write(buf, (uint32_t) n);
        tud_cdc_write_flush();
    }
}

/* ---------------- I2S ---------------- */
static struct audio_buffer_pool *init_audio(uint32_t fs_hz)
{
    static audio_format_t audio_format;
    static struct audio_buffer_format producer_format;
    static struct audio_i2s_config config;

    audio_format.format        = AUDIO_BUFFER_FORMAT_PCM_S16;
    audio_format.sample_freq   = fs_hz;
    audio_format.channel_count = USB_CHANNELS;
    g_fmt = &audio_format;

    producer_format.format        = &audio_format;
    producer_format.sample_stride = FRAME_BYTES;

    struct audio_buffer_pool *pp = audio_new_producer_pool(&producer_format, POOL_BUFFERS, SAMPLES_PER_BUFFER);
    if (!pp) return NULL;

    config.data_pin       = PICO_AUDIO_I2S_DATA_PIN;
    config.clock_pin_base = PICO_AUDIO_I2S_CLOCK_PIN_BASE;
    config.dma_channel    = 0;
    config.pio_sm         = 0;

    if (!audio_i2s_setup(&audio_format, &config)) return NULL;
    if (!audio_i2s_connect(pp)) return NULL;
    audio_i2s_set_enabled(true);
    return pp;
}

/* ====================================================================
 * TinyUSB 回调
 * ==================================================================== */

/* 时钟源：只对外报一个固定 48 kHz */
static bool clk_get_req(uint8_t rhport, audio_control_request_t const *request)
{
    if (request->bControlSelector == AUDIO_CS_CTRL_SAM_FREQ) {
        if (request->bRequest == AUDIO_CS_REQ_CUR) {
            audio_control_cur_4_t cur = { (int32_t) tu_htole32(USB_AC_FS) };
            return tud_audio_buffer_and_schedule_control_xfer(rhport,
                       (tusb_control_request_t const *) request, &cur, sizeof(cur));
        }
        if (request->bRequest == AUDIO_CS_REQ_RANGE) {
            audio_control_range_4_n_t(1) range = { .wNumSubRanges = tu_htole16(1) };
            range.subrange[0].bMin = (int32_t) USB_AC_FS;
            range.subrange[0].bMax = (int32_t) USB_AC_FS;
            range.subrange[0].bRes = 0;
            return tud_audio_buffer_and_schedule_control_xfer(rhport,
                       (tusb_control_request_t const *) request, &range, sizeof(range));
        }
    } else if (request->bControlSelector == AUDIO_CS_CTRL_CLK_VALID &&
               request->bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_1_t valid = { .bCur = 1 };
        return tud_audio_buffer_and_schedule_control_xfer(rhport,
                   (tusb_control_request_t const *) request, &valid, sizeof(valid));
    }
    return false;
}

static bool fu_get_req(uint8_t rhport, audio_control_request_t const *request)
{
    uint8_t ch = request->bChannelNumber;
    if (ch > USB_CHANNELS) ch = 0;

    if (request->bControlSelector == AUDIO_FU_CTRL_MUTE && request->bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_1_t cur = { .bCur = (uint8_t) mute_on[ch] };
        return tud_audio_buffer_and_schedule_control_xfer(rhport,
                   (tusb_control_request_t const *) request, &cur, sizeof(cur));
    }
    if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
        if (request->bRequest == AUDIO_CS_REQ_RANGE) {
            /* -50 dB .. 0 dB，步进 1 dB（单位 1/256 dB） */
            audio_control_range_2_n_t(1) range = { .wNumSubRanges = tu_htole16(1) };
            range.subrange[0].bMin = tu_htole16(-50 * 256);
            range.subrange[0].bMax = tu_htole16(0);
            range.subrange[0].bRes = tu_htole16(256);
            return tud_audio_buffer_and_schedule_control_xfer(rhport,
                       (tusb_control_request_t const *) request, &range, sizeof(range));
        }
        if (request->bRequest == AUDIO_CS_REQ_CUR) {
            audio_control_cur_2_t cur = { .bCur = tu_htole16(volume_q8[ch]) };
            return tud_audio_buffer_and_schedule_control_xfer(rhport,
                       (tusb_control_request_t const *) request, &cur, sizeof(cur));
        }
    }
    return false;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    audio_control_request_t const *request = (audio_control_request_t const *) p_request;
    if (request->bEntityID == UAC2_ENTITY_CLOCK) return clk_get_req(rhport, request);
    if (request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) return fu_get_req(rhport, request);
    return false;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *buf)
{
    (void) rhport;
    audio_control_request_t const *request = (audio_control_request_t const *) p_request;
    if (request->bRequest != AUDIO_CS_REQ_CUR) return false;

    uint8_t ch = request->bChannelNumber;
    if (ch > USB_CHANNELS) ch = 0;

    if (request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) {
        if (request->bControlSelector == AUDIO_FU_CTRL_MUTE) {
            if (request->wLength != sizeof(audio_control_cur_1_t)) return false;
            mute_on[ch] = ((audio_control_cur_1_t const *) buf)->bCur != 0;
            gain_update();
            return true;
        }
        if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
            if (request->wLength != sizeof(audio_control_cur_2_t)) return false;
            volume_q8[ch] = ((audio_control_cur_2_t const *) buf)->bCur;
            gain_update();
            return true;
        }
    }
    if (request->bEntityID == UAC2_ENTITY_CLOCK &&
        request->bControlSelector == AUDIO_CS_CTRL_SAM_FREQ) {
        /* 只有一个采样率，接受就好 */
        return true;
    }
    return false;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    (void) rhport;
    uint8_t const itf = tu_u16_low(tu_le16toh(p_request->wIndex));
    uint8_t const alt = tu_u16_low(tu_le16toh(p_request->wValue));

    if (itf == ITF_NUM_AUDIO_STREAMING) {
        streaming = (alt != 0);
        g_itf_msg = streaming ? 1 : 2;   /* 由主循环打印：不在控制传输回调里写 CDC */
        TR(0x1100u | alt);
    }
    return true;
}

bool tud_audio_set_itf_close_EP_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    (void) rhport;
    (void) p_request;
    streaming = false;
    TR(0x2200);
    return true;
}

/* 反馈方式：按 FIFO 水位自动算（消费速率由 I2S 决定，见主循环） */
void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t *feedback_param)
{
    (void) func_id;
    (void) alt_itf;
    TR(0x3300u | alt_itf);
    feedback_param->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
    feedback_param->sample_freq = USB_AC_FS;
}

void tud_mount_cb(void)    { dbg("[usb] mounted\n"); }
void tud_umount_cb(void)   { streaming = false; }
void tud_suspend_cb(bool remote_wakeup_en) { (void) remote_wakeup_en; streaming = false; }
void tud_resume_cb(void)   { }

/* ====================================================================
 * 主循环
 * ==================================================================== */
int main(void)
{
    /* 连续 3 次都没能正常起来（USB 主机没认到）→ 自动进 BOOTSEL，省得拔插按键 */
    if (watchdog_hw->scratch[0] >= 3) {
        watchdog_hw->scratch[0] = 0;
        reset_usb_boot(0, 0);
    }
    watchdog_hw->scratch[0] = watchdog_hw->scratch[0] + 1;
    g_last_bc = watchdog_hw->scratch[1];
    g_boots = watchdog_hw->scratch[2] + 1;
    watchdog_hw->scratch[2] = g_boots;
    watchdog_hw->scratch[1] = 100;
    watchdog_enable(8000, 1);

    volume_q8[0] = 0;
    volume_q8[1] = 0;
    volume_q8[2] = 0;
    gain_update();

    tusb_rhport_init_t dev_init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    tusb_init(0, &dev_init);

#ifdef USB_DAC_NO_I2S
    /* 自检固件：只跑 USB，不初始化 I2S / 不建音频缓冲池 */
    {
        uint32_t t0 = to_ms_since_boot(get_absolute_time());
        while (!tud_mounted()) {
            tud_task();
            watchdog_update();
            sleep_ms(1);
            if (to_ms_since_boot(get_absolute_time()) - t0 > 15000) watchdog_reboot(0, 0, 0);
        }
        watchdog_hw->scratch[0] = 0;
        dbg("[boot] usb-only self test  fault=0x%08lx  bc=%lu\n",
            (unsigned long) watchdog_hw->scratch[3], (unsigned long) g_last_bc);

        static uint8_t sink[SAMPLES_PER_BUFFER * FRAME_BYTES];
        uint32_t last = 0;
        while (true) {
            BC(1);
            tud_task();
            BC(2);
            watchdog_update();
            BC(3);
            if (tud_cdc_available()) {
                char c;
                if (tud_cdc_read(&c, 1) == 1 && (c == 'b' || c == 'B')) { sleep_ms(50); reset_usb_boot(0, 0); }
            }
            if (g_itf_msg) {
                uint8_t m = g_itf_msg; g_itf_msg = 0;
                dbg(m == 1 ? "[usb] stream start 48k/16bit/stereo\n" : "[usb] stream stop\n");
            }
            uint16_t avail = tud_audio_available();
            if (avail) {
                uint16_t n = avail > sizeof(sink) ? (uint16_t) sizeof(sink) : avail;
                n = (uint16_t) (n - (n % FRAME_BYTES));
                if (n) { tud_audio_read(sink, n); frames_in += n / FRAME_BYTES; }
            }
            BC(4);
            uint32_t now = to_ms_since_boot(get_absolute_time());
            if (now - last >= 2000) {
                dbg("[stat] %s  in=%lu f  fifo=%u B  bc=%lu  fault=0x%08lx lr=0x%08lx ra0=0x%08lx ra1=0x%08lx exit=0x%08lx\n", streaming ? "stream" : "idle  ",
                    (unsigned long) frames_in, tud_audio_available(), (unsigned long) g_last_bc,
                    (unsigned long) watchdog_hw->scratch[3], (unsigned long) watchdog_hw->scratch[4],
                    (unsigned long) watchdog_hw->scratch[6], (unsigned long) watchdog_hw->scratch[5],
                    (unsigned long) watchdog_hw->scratch[7]);
                {
                    uint32_t n = g_tr_n;
                    dbg("[tr] n=%lu %04lx %04lx %04lx %04lx %04lx %04lx %04lx %04lx\n", (unsigned long) n,
                        (unsigned long) g_tr[(n - 8u) & 15u], (unsigned long) g_tr[(n - 7u) & 15u],
                        (unsigned long) g_tr[(n - 6u) & 15u], (unsigned long) g_tr[(n - 5u) & 15u],
                        (unsigned long) g_tr[(n - 4u) & 15u], (unsigned long) g_tr[(n - 3u) & 15u],
                        (unsigned long) g_tr[(n - 2u) & 15u], (unsigned long) g_tr[(n - 1u) & 15u]);
                }
                last = now;
            }
            sleep_us(100);
        }
    }
#endif

    ap = init_audio(USB_AC_FS);
    if (!ap) {
        /* I2S 起不来就不喂狗，让它自然重启，3 次后自动进 BOOTSEL */
        while (true) sleep_ms(1000);
    }

    /* 15 s 内主机没认到设备（描述符有问题 / USB 没通）→ 当作启动失败重启，
       3 次之后上面的 scratch 判断会把板子送进 BOOTSEL。 */
    uint32_t t0 = to_ms_since_boot(get_absolute_time());
    while (!tud_mounted()) {
        tud_task();
        watchdog_update();
        sleep_ms(1);
        if (to_ms_since_boot(get_absolute_time()) - t0 > 15000) {
            watchdog_reboot(0, 0, 0);
        }
    }

    watchdog_hw->scratch[0] = 0;    /* 启动成功 */
    dbg("[boot] usb-dac ready: 48000 Hz / 16 bit / stereo  (last_bc=%lu boots=%lu fault=0x%08lx)\n",
        (unsigned long) g_last_bc, (unsigned long) g_boots, (unsigned long) watchdog_hw->scratch[3]);

    uint32_t hb_last = to_ms_since_boot(get_absolute_time());
    uint32_t f_last = 0, u_last = 0;

    while (true) {
        BC(1);
        tud_task();
        BC(2);
        watchdog_update();
        BC(3);

        /* CDC 输入：b = 进 BOOTSEL（方便重刷） */
        if (tud_cdc_available()) {
            char c;
            if (tud_cdc_read(&c, 1) == 1 && (c == 'b' || c == 'B')) {
                dbg("[usb] reboot to BOOTSEL\n");
                sleep_ms(50);
                reset_usb_boot(0, 0);
            }
        }

        if (g_itf_msg) {
            uint8_t m = g_itf_msg; g_itf_msg = 0;
            dbg(m == 1 ? "[usb] stream start 48k/16bit/stereo\n" : "[usb] stream stop\n");
        }

        /* 装缓冲：节奏由 I2S 决定 */
        struct audio_buffer *buffer = take_audio_buffer(ap, false);
        if (!buffer) { BC(40); continue; }

        uint32_t n = buffer->max_sample_count;
        uint32_t need = n * FRAME_BYTES;
        int16_t *out = (int16_t *) buffer->buffer->bytes;

        uint16_t avail = tud_audio_available();
        if (avail >= need) {
            tud_audio_read(out, (uint16_t) need);
            frames_in += n;
        } else {
            uint16_t got = (uint16_t) (avail - (avail % FRAME_BYTES));
            if (got) {
                tud_audio_read(out, got);
                frames_in += got / FRAME_BYTES;
            }
            memset((uint8_t *) out + got, 0, need - got);
            silence_frames += (need - got) / FRAME_BYTES;
            if (streaming) underruns++;
        }
        BC(5);

        /* 宿主音量/静音（UAC2 功能单元） */
        if (gain_cached != gain_now) {
            gain_now = gain_cached;
        }
        if (gain_now != 1.0f) {
            for (uint32_t i = 0; i < n * USB_CHANNELS; i++) {
                int32_t s = (int32_t) ((float) out[i] * gain_now);
                if (s > 32767) s = 32767;
                if (s < -32768) s = -32768;
                out[i] = (int16_t) s;
            }
        }

        buffer->sample_count = n;
        give_audio_buffer(ap, buffer);
        buffers_out++;
        BC(6);

        /* 每 2 s 一行状态 */
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now - hb_last >= 2000) {
            BC(7);
            float gdb = 20.0f * log10f(gain_now > 0.0001f ? gain_now : 0.0001f);
            dbg("[stat] %s  buf=%lu  in=%lu f  under=%lu  silence=%lu f  vol=%.1f dB%s  fifo=%u B  bc=%lu\n",
                streaming ? "stream" : "idle  ",
                (unsigned long) buffers_out,
                (unsigned long) (frames_in - f_last),
                (unsigned long) (underruns - u_last),
                (unsigned long) silence_frames,
                gdb,
                mute_on[0] ? " (muted)" : "",
                tud_audio_available(), (unsigned long) g_last_bc);
            f_last = frames_in;
            u_last = underruns;
            hb_last = now;
        }
    }
}
