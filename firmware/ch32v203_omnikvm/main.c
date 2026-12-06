/*
 * OmniKVM-One Rev 4.0 Pocket — CH32V203C8T6 Dual-USB Firmware
 *
 * Hardware Mapping (Verified against Rev 4.0 KiCad PCB):
 *   PA11 / PA12 : USBD  -> GL3510 Port 4 -> Host A (USB CDC Virtual COM Port)
 *   PB6  / PB7  : USBFS -> J_TGT_USBC    -> Target B (Composite Boot KB + 15-bit Abs Mouse)
 *   PA0         : VBUS_TGT_SENSE (Input, HIGH when Target B USB 5V is connected)
 *   PA1         : MCU_LED_ACT    (Output PP, Active HIGH -> 1k -> D2 Red LED)
 *   PB0         : ATX_PWR_CTRL   (Output PP, Active HIGH -> 330R -> U_ISO_PWR EL357N)
 *   PB1         : ATX_RST_CTRL   (Output PP, Active HIGH -> 330R -> U_ISO_RST EL357N)
 *   OSC_IN/OUT  : 24.000 MHz Crystal (HSE/2 * 8 = 96 MHz SYSCLK, 48 MHz USBCLK)
 */
#include "ch32v20x.h"
#include "ch32v20x_it.h"
#include "cdc_serial.h"
#include "usbfs_hid.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define FW_VERSION      "4.0.0-ch32v203"
#define LINE_BUF_SIZE   256U

extern volatile uint8_t g_clock_source_hse;

/* Non-blocking ATX pulse & Activity LED state */
static uint8_t  g_atx_pwr_active = 0;
static uint32_t g_atx_pwr_off_ms = 0;
static uint8_t  g_atx_rst_active = 0;
static uint32_t g_atx_rst_off_ms = 0;

static uint8_t  g_led_override   = 0; /* 0=auto, 1=force_on, 2=force_off */
static uint8_t  g_led_pulse_on   = 0;
static uint32_t g_led_pulse_off  = 0;

/* ---------------- Board GPIO & 1ms TIM2 ---------------- */

static inline void led_hw_set(uint8_t on)
{
    if (on) {
        GPIO_SetBits(GPIOA, GPIO_Pin_1);
    } else {
        GPIO_ResetBits(GPIOA, GPIO_Pin_1);
    }
}

static inline uint8_t read_vbus_b(void)
{
    return (GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0) == Bit_SET) ? 1U : 0U;
}

static inline void atx_pwr_hw(uint8_t on)
{
    if (on) {
        GPIO_SetBits(GPIOB, GPIO_Pin_0);
    } else {
        GPIO_ResetBits(GPIOB, GPIO_Pin_0);
    }
}

static inline void atx_rst_hw(uint8_t on)
{
    if (on) {
        GPIO_SetBits(GPIOB, GPIO_Pin_1);
    } else {
        GPIO_ResetBits(GPIOB, GPIO_Pin_1);
    }
}

static void led_pulse(uint32_t duration_ms)
{
    g_led_pulse_on = 1;
    g_led_pulse_off = millis() + duration_ms;
    if (g_led_override == 0) {
        led_hw_set(1);
    }
}

static void board_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    /* SAFETY FIRST: Force ATX optocoupler pins strictly LOW before configuring outputs! */
    GPIO_ResetBits(GPIOB, GPIO_Pin_0 | GPIO_Pin_1);
    GPIO_ResetBits(GPIOA, GPIO_Pin_1);

    /* PB0 (ATX_PWR_CTRL), PB1 (ATX_RST_CTRL): Push-Pull Output */
    gpio.GPIO_Pin = GPIO_Pin_0 | GPIO_Pin_1;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOB, &gpio);

    /* PA1 (D2 Activity LED): Push-Pull Output */
    gpio.GPIO_Pin = GPIO_Pin_1;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOA, &gpio);

    /* PA0 (VBUS_TGT_SENSE): Floating Input (external 8.2k/10k divider sets idle to GND) */
    gpio.GPIO_Pin = GPIO_Pin_0;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);
}

static void tim2_1ms_init(void)
{
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    /* APB1 prescaler = DIV2 -> TIM2 clock = 2 * PCLK1 = SYSCLK (96 MHz) */
    TIM_TimeBaseInitTypeDef tb = {0};
    tb.TIM_Prescaler = (uint16_t)((SystemCoreClock / 1000000U) - 1U); /* 1 MHz tick */
    tb.TIM_CounterMode = TIM_CounterMode_Up;
    tb.TIM_Period = 1000U - 1U;                                       /* 1.000 ms */
    tb.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(TIM2, &tb);

    TIM_ClearFlag(TIM2, TIM_FLAG_Update);
    TIM_ITConfig(TIM2, TIM_IT_Update, ENABLE);

    NVIC_InitTypeDef nvic = {0};
    nvic.NVIC_IRQChannel = TIM2_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 0;
    nvic.NVIC_IRQChannelSubPriority = 1;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    TIM_Cmd(TIM2, ENABLE);
}

/* ---------------- Minimal Zero-Malloc JSON Helpers ---------------- */

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    return p;
}

static const char *json_find_key(const char *json, const char *key)
{
    size_t klen = strlen(key);
    const char *p = json;
    while (*p) {
        if (*p == '"') {
            p++;
            if (strncmp(p, key, klen) == 0 && p[klen] == '"') {
                const char *q = skip_ws(p + klen + 1);
                if (*q == ':') {
                    return skip_ws(q + 1);
                }
            }
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (*p == '"') p++;
        } else {
            p++;
        }
    }
    return NULL;
}

static int json_get_string(const char *json, const char *key, char *out, size_t out_cap)
{
    const char *v = json_find_key(json, key);
    if (!v || *v != '"') return 0;
    v++;
    size_t i = 0;
    while (*v && *v != '"' && i + 1 < out_cap) {
        if (*v == '\\' && v[1]) v++;
        out[i++] = *v++;
    }
    out[i] = '\0';
    return 1;
}

static int json_get_int(const char *json, const char *key, int32_t *out)
{
    const char *v = json_find_key(json, key);
    if (!v) return 0;
    int neg = 0;
    if (*v == '-') { neg = 1; v++; }
    else if (*v == '+') { v++; }
    if (*v < '0' || *v > '9') return 0;
    int32_t acc = 0;
    while (*v >= '0' && *v <= '9') {
        acc = acc * 10 + (*v - '0');
        v++;
    }
    *out = neg ? -acc : acc;
    return 1;
}

static int json_get_bool(const char *json, const char *key, uint8_t *out)
{
    const char *v = json_find_key(json, key);
    if (!v) return 0;
    if (strncmp(v, "true", 4) == 0 || *v == '1') {
        *out = 1;
        return 1;
    }
    if (strncmp(v, "false", 5) == 0 || *v == '0') {
        *out = 0;
        return 1;
    }
    return 0;
}

static int json_get_u8_array(const char *json, const char *key, uint8_t *out, int max_n)
{
    const char *v = json_find_key(json, key);
    if (!v || *v != '[') return 0;
    v++;
    int count = 0;
    while (*v && *v != ']') {
        v = skip_ws(v);
        if (*v == ']') break;
        if (*v >= '0' && *v <= '9') {
            uint32_t val = 0;
            while (*v >= '0' && *v <= '9') {
                val = val * 10U + (uint32_t)(*v - '0');
                v++;
            }
            if (count < max_n) {
                out[count++] = (uint8_t)(val & 0xFFU);
            }
        }
        v = skip_ws(v);
        if (*v == ',') v++;
    }
    return count;
}

/* ---------------- JSON Command Dispatcher ---------------- */

static void handle_command(const char *line)
{
    char cmd[24] = {0};
    char resp[192];

    led_pulse(50);

    if (!json_get_string(line, "cmd", cmd, sizeof(cmd))) {
        cdc_write_str("{\"ok\":false,\"err\":\"missing_cmd\"}\n");
        return;
    }

    if (strcmp(cmd, "ping") == 0) {
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"pong\":true,\"fw\":\"%s\",\"clk\":\"%s\"}\n",
                 FW_VERSION, g_clock_source_hse ? "hse24" : "hsi");
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "status") == 0) {
        uint8_t vb = read_vbus_b();
        uint8_t hr = tgt_hid_is_ready();
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"board\":\"OmniKVM-One-Rev4\",\"fw\":\"%s\","
                 "\"vbus_b\":%s,\"target_power\":%s,\"hid_ready\":%s,"
                 "\"kb_leds\":%u,\"uptime_ms\":%lu}\n",
                 FW_VERSION,
                 vb ? "true" : "false",
                 vb ? "true" : "false",
                 hr ? "true" : "false",
                 (unsigned)tgt_hid_get_kb_leds(),
                 (unsigned long)millis());
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "key_report") == 0) {
        int32_t mod = 0;
        uint8_t keys[6] = {0, 0, 0, 0, 0, 0};
        json_get_int(line, "mod", &mod);
        json_get_u8_array(line, "keys", keys, 6);
        uint8_t sent = tgt_hid_send_keyboard((uint8_t)(mod & 0xFF), keys);
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"hid_sent\":%s}\n",
                 sent ? "true" : "false");
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "key_release") == 0) {
        static const uint8_t zeros[6] = {0, 0, 0, 0, 0, 0};
        uint8_t sent = tgt_hid_send_keyboard(0, zeros);
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"hid_sent\":%s}\n",
                 sent ? "true" : "false");
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "mouse_abs") == 0) {
        int32_t x = 0, y = 0, buttons = 0, wheel = 0;
        json_get_int(line, "x", &x);
        json_get_int(line, "y", &y);
        json_get_int(line, "buttons", &buttons);
        json_get_int(line, "wheel", &wheel);
        if (x < 0) x = 0;
        if (x > 32767) x = 32767;
        if (y < 0) y = 0;
        if (y > 32767) y = 32767;
        if (wheel < -127) wheel = -127;
        if (wheel > 127) wheel = 127;
        uint8_t sent = tgt_hid_send_mouse_abs((uint8_t)(buttons & 0x07),
                                              (uint16_t)x, (uint16_t)y,
                                              (int8_t)wheel);
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"hid_sent\":%s}\n",
                 sent ? "true" : "false");
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "mouse_click") == 0) {
        int32_t x = 0, y = 0, button = 1;
        uint8_t dbl = 0;
        json_get_int(line, "x", &x);
        json_get_int(line, "y", &y);
        json_get_int(line, "button", &button);
        json_get_bool(line, "double", &dbl);
        if (x < 0) x = 0;
        if (x > 32767) x = 32767;
        if (y < 0) y = 0;
        if (y > 32767) y = 32767;

        uint8_t mask = 0x01;
        if (button == 2) mask = 0x02;
        else if (button == 3) mask = 0x04;

        uint8_t sent = tgt_hid_send_mouse_abs(mask, (uint16_t)x, (uint16_t)y, 0);
        board_delay_ms(30);
        tgt_hid_send_mouse_abs(0, (uint16_t)x, (uint16_t)y, 0);
        if (dbl) {
            board_delay_ms(60);
            tgt_hid_send_mouse_abs(mask, (uint16_t)x, (uint16_t)y, 0);
            board_delay_ms(30);
            tgt_hid_send_mouse_abs(0, (uint16_t)x, (uint16_t)y, 0);
        }
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"hid_sent\":%s}\n",
                 sent ? "true" : "false");
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "atx") == 0) {
        char action[16] = {0};
        int32_t custom_ms = 0;
        if (!json_get_string(line, "action", action, sizeof(action))) {
            cdc_write_str("{\"ok\":false,\"err\":\"missing_action\"}\n");
            return;
        }
        uint32_t dur = 300U;
        if (strcmp(action, "power") == 0) {
            dur = 300U;
            if (json_get_int(line, "ms", &custom_ms) && custom_ms >= 50 && custom_ms <= 10000) {
                dur = (uint32_t)custom_ms;
            }
            atx_pwr_hw(1);
            g_atx_pwr_active = 1;
            g_atx_pwr_off_ms = millis() + dur;
        } else if (strcmp(action, "force_off") == 0) {
            dur = 5000U;
            if (json_get_int(line, "ms", &custom_ms) && custom_ms >= 500 && custom_ms <= 10000) {
                dur = (uint32_t)custom_ms;
            }
            atx_pwr_hw(1);
            g_atx_pwr_active = 1;
            g_atx_pwr_off_ms = millis() + dur;
        } else if (strcmp(action, "reset") == 0) {
            dur = 300U;
            if (json_get_int(line, "ms", &custom_ms) && custom_ms >= 50 && custom_ms <= 5000) {
                dur = (uint32_t)custom_ms;
            }
            atx_rst_hw(1);
            g_atx_rst_active = 1;
            g_atx_rst_off_ms = millis() + dur;
        } else {
            cdc_write_str("{\"ok\":false,\"err\":\"unknown_atx_action\"}\n");
            return;
        }
        led_pulse(dur > 500U ? 500U : dur);
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"atx\":\"%s\",\"ms\":%lu}\n",
                 action, (unsigned long)dur);
        cdc_write_str(resp);
        return;
    }

    if (strcmp(cmd, "hid_reset") == 0) {
        static const uint8_t zeros[6] = {0, 0, 0, 0, 0, 0};
        tgt_hid_send_keyboard(0, zeros);
        tgt_hid_send_mouse_abs(0, 16384, 16384, 0);
        cdc_write_str("{\"ok\":true}\n");
        return;
    }

    if (strcmp(cmd, "led") == 0) {
        char mode[12] = {0};
        if (json_get_string(line, "mode", mode, sizeof(mode))) {
            if (strcmp(mode, "on") == 0) {
                g_led_override = 1;
                led_hw_set(1);
            } else if (strcmp(mode, "off") == 0) {
                g_led_override = 2;
                led_hw_set(0);
            } else if (strcmp(mode, "blink") == 0) {
                g_led_override = 0;
                led_pulse(400);
            } else {
                g_led_override = 0;
            }
        }
        cdc_write_str("{\"ok\":true}\n");
        return;
    }

    cdc_write_str("{\"ok\":false,\"err\":\"unknown_cmd\"}\n");
}

/* ---------------- Periodic Background Service ---------------- */

static void board_tasks(void)
{
    uint32_t now = millis();

    if (g_atx_pwr_active && (int32_t)(now - g_atx_pwr_off_ms) >= 0) {
        atx_pwr_hw(0);
        g_atx_pwr_active = 0;
    }
    if (g_atx_rst_active && (int32_t)(now - g_atx_rst_off_ms) >= 0) {
        atx_rst_hw(0);
        g_atx_rst_active = 0;
    }

    if (g_led_override == 0) {
        if (g_led_pulse_on) {
            if ((int32_t)(now - g_led_pulse_off) >= 0) {
                g_led_pulse_on = 0;
                led_hw_set(0);
            }
        } else {
            /* Gentle heartbeat: 30ms flash every 2000ms (or 500ms if CDC not enumerated yet) */
            uint32_t period = cdc_is_ready() ? 2000U : 600U;
            led_hw_set(((now % period) < 35U) ? 1U : 0U);
        }
    }
}

/* ---------------- Main Entry ---------------- */

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();

    board_gpio_init();
    tim2_1ms_init();

    /* Boot visual sign-of-life: 3 crisp flashes on D2 (PA1) */
    for (int i = 0; i < 3; i++) {
        led_hw_set(1);
        board_delay_ms(60);
        led_hw_set(0);
        board_delay_ms(60);
    }

    /* Bring up Host A USB CDC (PA11/PA12 -> GL3510 Port 4) */
    cdc_init();

    /* Bring up Target B Composite USB HID (PB6/PB7 -> J_TGT_USBC) */
    tgt_hid_init();

    char line_buf[LINE_BUF_SIZE];
    uint16_t line_len = 0;

    while (1) {
        board_tasks();
        cdc_poll_rx_resume();

        int ch;
        while ((ch = cdc_rx_getc()) >= 0) {
            if (ch == '\r') {
                continue;
            }
            if (ch == '\n') {
                if (line_len > 0) {
                    line_buf[line_len] = '\0';
                    handle_command(line_buf);
                    line_len = 0;
                }
            } else {
                if (line_len + 1U < LINE_BUF_SIZE) {
                    line_buf[line_len++] = (char)ch;
                } else {
                    /* Overflow guard: drop overlong line */
                    line_len = 0;
                }
            }
        }
    }
}
