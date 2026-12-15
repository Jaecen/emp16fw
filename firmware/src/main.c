#include "board.h"
#include "emp16_boot.h"
#include "adc_mux.h"
#include "config.h"
#include "encoders.h"
#include "led_buttons.h"
#include "led_rgb.h"
#include "midi_ble.h"
#include "midi_trs.h"
#include "oled.h"
#include "usb_midi.h"

#include <stdio.h>
#include <string.h>

#define EMP16_FW_MAJOR 0U
#define EMP16_FW_MINOR 6U

/* Confirmed 6x4 button matrix indices (23 physical buttons) */
enum {
    BTN_A            = 0,
    BTN_MENU         = 1,
    BTN_UP           = 2,
    BTN_START        = 3,
    BTN_B            = 4,
    BTN_OK           = 5,
    BTN_RIGHT        = 6,
    BTN_RECORD       = 7,
    BTN_C            = 8,
    BTN_WIRELESS     = 9,
    BTN_SHIFT        = 10,
    BTN_CYCLE_ACTIVE = 11,
    BTN_D            = 12,
    BTN_NOTE_REPEAT  = 13,
    BTN_LEFT         = 14,
    BTN_FORWARD      = 15,
    BTN_16_LEVEL     = 16,
    BTN_STEP         = 17,
    BTN_DOWN         = 18,
    BTN_REWIND       = 19,
    BTN_FULL_LEVEL   = 20,
    BTN_PLAY_STOP    = 21,
    BTN_KNOB_BANK    = 22,
};

/* --------------------------------------------------------------------------
 * SysTick 1 kHz Monotonic Clock
 * -------------------------------------------------------------------------- */

static volatile uint32_t s_millis = 0;

void SysTick_Handler(void)
{
    s_millis++;
}

uint32_t millis(void)
{
    return s_millis;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = s_millis;
    while ((uint32_t)(s_millis - start) < ms) {
        __WFI();
    }
}

/* --------------------------------------------------------------------------
 * Runtime State
 * -------------------------------------------------------------------------- */

static uint32_t s_btn_state = 0;
static uint8_t  s_pad_toggle_state[EMP16_NUM_BANKS][EMP16_NUM_PADS];
static uint8_t  s_enc_abs_val[EMP16_NUM_ENCODERS] = { 64, 64, 64, 64, 64 };
static uint8_t  s_rgb_cache[EMP16_RGB_LED_COUNT];

static char     s_last_line1[22] = "READY";
static char     s_last_line2[22] = "USB+BLE MIDI";
static bool     s_oled_dirty = true;
static uint32_t s_last_oled_ms = 0;

static void send_midi3(uint8_t status, uint8_t d1, uint8_t d2)
{
    usb_midi_send_msg3(status, d1, d2);
    if (g_cfg.trs_midi_mirror) {
        midi_trs_send_msg3(status, d1, d2);
    }
    if (g_cfg.ble_enabled) {
        midi_ble_send_msg3(status, d1, d2);
    }
}

static void send_sysex_all(const uint8_t *data, uint16_t len)
{
    usb_midi_send_sysex(data, len);
    if (g_cfg.ble_enabled) {
        midi_ble_send_sysex(data, len);
    }
}

static void rgb_set_cached(uint8_t idx, uint8_t color)
{
    if (idx >= EMP16_RGB_LED_COUNT) return;
    color &= 0x3FU;
    if (s_rgb_cache[idx] != color) {
        s_rgb_cache[idx] = color;
        led_rgb_set(idx, color);
    }
}

/* Refresh local LEDs (pads, Full Level, bank A-D indicators) when not in external-LED mode */
static void refresh_local_leds(void)
{
    if (g_cfg.external_leds) {
        return;
    }

    uint8_t bank = g_cfg.active_bank;
    for (uint8_t p = 0; p < EMP16_NUM_PADS; p++) {
        const pad_cfg_t *pc = &g_cfg.pads[bank][p];
        bool lit = adc_mux_is_pad_pressed(p) ||
                   (pc->mode == PAD_MODE_CC_TOG && s_pad_toggle_state[bank][p] != 0U);
        rgb_set_cached(EMP16_PAD_TO_RGB_IDX[p], lit ? pc->hit_color : pc->idle_color);
    }

    /* Full Level RGB30 indicator */
    rgb_set_cached(RGB_LED_FULL_LEVEL, g_cfg.pad_dyn.full_level ? 1U : 0U);

    /* Single-color bank LEDs (A, B, C, D) */
    static const uint16_t bank_led_bit[EMP16_NUM_BANKS] = {
        BTN_LED_A, BTN_LED_B, BTN_LED_C, BTN_LED_D
    };
    led_buttons_set_mask(bank_led_bit[bank]);
}

/* --------------------------------------------------------------------------
 * OLED Live Status Renderer
 * -------------------------------------------------------------------------- */

static void render_oled(void)
{
    oled_clear();

    /* Header bar (page 0): e.g. "EMP16 A BT FL EXT" */
    char hdr[22];
    static const char bank_ch[4] = { 'A', 'B', 'C', 'D' };
    snprintf(hdr, sizeof(hdr), "EMP16 %c %s %s %s",
             bank_ch[g_cfg.active_bank & 3U],
             g_cfg.ble_enabled ? "BT" : "--",
             g_cfg.pad_dyn.full_level ? "FL" : "--",
             g_cfg.external_leds ? "EXT" : "LOC");
    oled_text(0, 0, hdr);

    /* Horizontal divider */
    for (uint8_t x = 0; x < 128U; x++) {
        oled_pixel(x, 10, true);
    }

    /* Left status lines (pages 2 & 4), clipped to x < 80 so they never touch the pad grid */
    oled_text_clipped(0, 2, s_last_line1, 80);
    oled_text_clipped(0, 4, s_last_line2, 80);

    /* Bottom fader bar preview (page 6-7, left side x=0..75) */
    for (uint8_t f = 0; f < EMP16_NUM_FADERS; f++) {
        uint8_t x = (uint8_t)(f * 19U);
        uint8_t w = (uint8_t)((adc_mux_get_fader_value(f) * 15U) / 127U);
        oled_rect(x, 52, 16, 10, false, true);
        if (w > 0U) {
            oled_rect((uint8_t)(x + 1U), 53, w, 8, true, true);
        }
    }

    /* Right side: live 4x4 pad activity grid (x=84..127, y=16..61)
     * Physical MPC layout: Pad 1..4 = bottom row, Pad 13..16 = top row.
     */
    for (uint8_t p = 0; p < EMP16_NUM_PADS; p++) {
        uint8_t col = p % 4U;
        uint8_t row = (uint8_t)(3U - (p / 4U));
        uint8_t gx = (uint8_t)(84U + col * 11U);
        uint8_t gy = (uint8_t)(16U + row * 12U);
        bool active = adc_mux_is_pad_pressed(p);
        oled_rect(gx, gy, 9, 10, active, true);
    }

    oled_flush();
    s_oled_dirty = false;
}

/* --------------------------------------------------------------------------
 * Reboot cleanly into 16 KB USB DFU 1.1 Bootloader
 * -------------------------------------------------------------------------- */

static void reboot_to_dfu(void)
{
    oled_clear();
    oled_text(16, 3, "USB DFU MODE");
    oled_text(10, 5, "READY TO FLASH");
    oled_flush();

    led_rgb_clear_all();
    led_buttons_set_mask(0);
    N32_USB_DP_CTRL &= ~N32_USB_DP_PULLUP;
    delay_ms(30);

    __disable_irq();
    EMP16_BOOT_MAILBOX->magic     = EMP16_DFU_MAGIC;
    EMP16_BOOT_MAILBOX->magic_inv = ~EMP16_DFU_MAGIC;
    __DSB();
    NVIC_SystemReset();
    while (1) {}
}

/* --------------------------------------------------------------------------
 * 6x4 Button Matrix Scanner (PA0..PA5 cols active-low, PB0/1/10/11 rows)
 * -------------------------------------------------------------------------- */

static void buttons_init(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN | RCC_APB2PCLKEN_IOPBEN;

    for (uint8_t pin = 0; pin < 6U; pin++) {
        gpio_config_pin(GPIOA, pin, GPIO_CFG_OUT_PP_10M);
    }
    GPIOA->PBSC = 0x003FUL;

    gpio_config_pin(GPIOB, 0, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 1, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 10, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 11, GPIO_CFG_IN_FLOAT);
}

static uint32_t buttons_scan_raw(void)
{
    uint32_t pressed = 0;
    for (uint8_t col = 0; col < 6U; col++) {
        GPIOA->PBSC = 0x003FUL;
        GPIOA->PBC  = (1UL << col);
        for (volatile int d = 0; d < 40; d++) {
            __NOP();
        }
        uint32_t pb = GPIOB->PID;
        uint32_t rows_active = 0;
        if ((pb & (1UL << 0)) == 0U)  rows_active |= (1UL << 0);
        if ((pb & (1UL << 1)) == 0U)  rows_active |= (1UL << 1);
        if ((pb & (1UL << 10)) == 0U) rows_active |= (1UL << 2);
        if ((pb & (1UL << 11)) == 0U) rows_active |= (1UL << 3);
        pressed |= (rows_active << (col * 4U));
    }
    GPIOA->PBSC = 0x003FUL;
    return pressed;
}

static void handle_button_event(uint8_t btn, bool down)
{
    /* Local control actions on press */
    if (down) {
        switch (btn) {
        case BTN_A:
            g_cfg.active_bank = 0;
            snprintf(s_last_line1, sizeof(s_last_line1), "BANK A");
            snprintf(s_last_line2, sizeof(s_last_line2), "NOTES 36-51");
            refresh_local_leds();
            s_oled_dirty = true;
            break;
        case BTN_B:
            g_cfg.active_bank = 1;
            snprintf(s_last_line1, sizeof(s_last_line1), "BANK B");
            snprintf(s_last_line2, sizeof(s_last_line2), "NOTES 52-67");
            refresh_local_leds();
            s_oled_dirty = true;
            break;
        case BTN_C:
            g_cfg.active_bank = 2;
            snprintf(s_last_line1, sizeof(s_last_line1), "BANK C");
            snprintf(s_last_line2, sizeof(s_last_line2), "NOTES 68-83");
            refresh_local_leds();
            s_oled_dirty = true;
            break;
        case BTN_D:
            g_cfg.active_bank = 3;
            snprintf(s_last_line1, sizeof(s_last_line1), "BANK D");
            snprintf(s_last_line2, sizeof(s_last_line2), "NOTES 84-99");
            refresh_local_leds();
            s_oled_dirty = true;
            break;
        case BTN_FULL_LEVEL:
            g_cfg.pad_dyn.full_level = !g_cfg.pad_dyn.full_level;
            snprintf(s_last_line1, sizeof(s_last_line1), "FULL LEVEL");
            snprintf(s_last_line2, sizeof(s_last_line2), "%s", g_cfg.pad_dyn.full_level ? "ON (127)" : "OFF");
            refresh_local_leds();
            s_oled_dirty = true;
            break;
        case BTN_WIRELESS:
            g_cfg.ble_enabled = g_cfg.ble_enabled ? 0U : 1U;
            midi_ble_set_enabled(g_cfg.ble_enabled != 0U);
            snprintf(s_last_line1, sizeof(s_last_line1), "BLE MIDI");
            snprintf(s_last_line2, sizeof(s_last_line2), "%s", g_cfg.ble_enabled ? "ON (31250)" : "OFF");
            s_oled_dirty = true;
            break;
        case BTN_MENU:
            g_cfg.external_leds = g_cfg.external_leds ? 0U : 1U;
            snprintf(s_last_line1, sizeof(s_last_line1), "LED MODE");
            snprintf(s_last_line2, sizeof(s_last_line2), "%s", g_cfg.external_leds ? "EXTERNAL" : "LOCAL");
            if (!g_cfg.external_leds) {
                refresh_local_leds();
            }
            s_oled_dirty = true;
            break;
        case BTN_OK:
            if (config_save()) {
                snprintf(s_last_line1, sizeof(s_last_line1), "CONFIG SAVED");
                snprintf(s_last_line2, sizeof(s_last_line2), "FLASH OK");
            } else {
                snprintf(s_last_line1, sizeof(s_last_line1), "SAVE FAILED");
                snprintf(s_last_line2, sizeof(s_last_line2), "FLASH ERR");
            }
            s_oled_dirty = true;
            break;
        default:
            snprintf(s_last_line1, sizeof(s_last_line1), "BTN %u", btn);
            snprintf(s_last_line2, sizeof(s_last_line2), "CC %u = 127", (unsigned)(100U + btn));
            s_oled_dirty = true;
            break;
        }
    }

    /* Emit MIDI CC 100..122 on Ch 1 for every matrix button (press=127, release=0) */
    send_midi3(0xB0U, (uint8_t)(100U + btn), down ? 127U : 0U);
}

/* --------------------------------------------------------------------------
 * MIDI & SysEx Control Protocol (Host -> EMP16)
 *   SysEx header: F0 7D 45 4D 50 16 <cmd> [payload...] F7
 *     0x01 PING/VERSION
 *     0x10 SET_PALETTE_ENTRY: [idx, r, g, b] (0..63)
 *     0x11 SET_RGB_LEDS:      [start_idx, col0, col1, ...]
 *     0x12 SET_BUTTON_LEDS:   [low7, high2]
 *     0x13 SET_LED_MODE:      [0=local, 1=external]
 *     0x20 CONFIG_PAD:        [bank, pad, ch, num, idle_col, hit_col, mode]
 *     0x21 CONFIG_FADER:      [fader, ch, cc, min, max]
 *     0x22 CONFIG_ENCODER:    [enc, ch, cc, mode]
 *     0x23 CONFIG_PAD_DYN:    [th_hi7, th_lo7, curve, scan_ms, mask_ms, full_level]
 *     0x30 SAVE_CONFIG
 *     0x31 RESET_CONFIG
 *     0x7F REBOOT_DFU
 * -------------------------------------------------------------------------- */

static uint8_t s_sysex_buf[64];
static uint8_t s_sysex_len = 0;
static bool    s_sysex_active = false;

static void send_sysex_ack(uint8_t cmd, uint8_t status)
{
    uint8_t resp[9] = { 0xF0, 0x7D, 'E', 'M', 'P', 0x16, cmd, status & 0x7FU, 0xF7 };
    send_sysex_all(resp, sizeof(resp));
}

static void handle_sysex_complete(const uint8_t *buf, uint8_t len)
{
    if (len < 8U ||
        buf[0] != 0xF0U ||
        buf[1] != EMP16_SYSEX_MFG_ID ||
        buf[2] != 'E' || buf[3] != 'M' || buf[4] != 'P' ||
        buf[5] != 0x16U ||
        buf[len - 1U] != 0xF7U) {
        return;
    }

    uint8_t cmd = buf[6];
    const uint8_t *p = &buf[7];
    uint8_t plen = (uint8_t)(len - 8U);

    switch (cmd) {
    case 0x01U: /* PING / VERSION */
    {
        uint8_t resp[13] = {
            0xF0, 0x7D, 'E', 'M', 'P', 0x16, 0x01,
            EMP16_FW_MAJOR, EMP16_FW_MINOR,
            g_cfg.active_bank, g_cfg.external_leds, g_cfg.ble_enabled,
            0xF7
        };
        send_sysex_all(resp, sizeof(resp));
        break;
    }

    case 0x02U: /* GET_GLOBALS */
    {
        uint16_t th  = g_cfg.pad_dyn.threshold;
        uint16_t mx  = g_cfg.pad_dyn.max_adc;
        uint8_t resp[20] = {
            0xF0, 0x7D, 'E', 'M', 'P', 0x16, 0x02,
            g_cfg.active_bank & 0x03U,
            g_cfg.external_leds ? 1U : 0U,
            g_cfg.ble_enabled ? 1U : 0U,
            g_cfg.trs_midi_mirror ? 1U : 0U,
            (uint8_t)((th >> 7) & 0x7FU),
            (uint8_t)(th & 0x7FU),
            (uint8_t)((mx >> 7) & 0x7FU),
            (uint8_t)(mx & 0x7FU),
            g_cfg.pad_dyn.curve & 0x03U,
            g_cfg.pad_dyn.scan_ms & 0x7FU,
            g_cfg.pad_dyn.mask_ms & 0x7FU,
            g_cfg.pad_dyn.full_level ? 1U : 0U,
            0xF7
        };
        send_sysex_all(resp, sizeof(resp));
        break;
    }

    case 0x03U: /* GET_PADS: [bank 0..3, start 0..15, count 1..8] */
        if (plen >= 3U && p[0] < EMP16_NUM_BANKS && p[1] < EMP16_NUM_PADS && p[2] >= 1U && p[2] <= 8U) {
            uint8_t bank  = p[0];
            uint8_t start = p[1];
            uint8_t count = p[2];
            if ((uint16_t)start + count > EMP16_NUM_PADS) {
                count = (uint8_t)(EMP16_NUM_PADS - start);
            }
            uint8_t resp[52];
            uint16_t o = 0;
            resp[o++] = 0xF0; resp[o++] = 0x7D; resp[o++] = 'E'; resp[o++] = 'M'; resp[o++] = 'P'; resp[o++] = 0x16;
            resp[o++] = 0x03;
            resp[o++] = bank;
            resp[o++] = start;
            resp[o++] = count;
            for (uint8_t i = 0; i < count; i++) {
                const pad_cfg_t *pc = &g_cfg.pads[bank][start + i];
                resp[o++] = pc->channel & 0x0FU;
                resp[o++] = pc->number & 0x7FU;
                resp[o++] = pc->idle_color & 0x3FU;
                resp[o++] = pc->hit_color & 0x3FU;
                resp[o++] = pc->mode & 0x03U;
            }
            resp[o++] = 0xF7;
            send_sysex_all(resp, o);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x04U: /* GET_CONTROLS: returns 4 faders (4x4 B) + 5 encoders (5x3 B) */
    {
        uint8_t resp[40];
        uint16_t o = 0;
        resp[o++] = 0xF0; resp[o++] = 0x7D; resp[o++] = 'E'; resp[o++] = 'M'; resp[o++] = 'P'; resp[o++] = 0x16;
        resp[o++] = 0x04;
        for (uint8_t f = 0; f < EMP16_NUM_FADERS; f++) {
            resp[o++] = g_cfg.faders[f].channel & 0x0FU;
            resp[o++] = g_cfg.faders[f].cc & 0x7FU;
            resp[o++] = g_cfg.faders[f].min_val & 0x7FU;
            resp[o++] = g_cfg.faders[f].max_val & 0x7FU;
        }
        for (uint8_t e = 0; e < EMP16_NUM_ENCODERS; e++) {
            resp[o++] = g_cfg.encoders[e].channel & 0x0FU;
            resp[o++] = g_cfg.encoders[e].cc & 0x7FU;
            resp[o++] = g_cfg.encoders[e].mode & 0x03U;
        }
        resp[o++] = 0xF7;
        send_sysex_all(resp, o);
        break;
    }

    case 0x05U: /* GET_PALETTE: [start 0..63, count 1..16] */
        if (plen >= 2U && p[0] < EMP16_RGB_PALETTE_SIZE && p[1] >= 1U && p[1] <= 16U) {
            uint8_t start = p[0];
            uint8_t count = p[1];
            if ((uint16_t)start + count > EMP16_RGB_PALETTE_SIZE) {
                count = (uint8_t)(EMP16_RGB_PALETTE_SIZE - start);
            }
            uint8_t resp[60];
            uint16_t o = 0;
            resp[o++] = 0xF0; resp[o++] = 0x7D; resp[o++] = 'E'; resp[o++] = 'M'; resp[o++] = 'P'; resp[o++] = 0x16;
            resp[o++] = 0x05;
            resp[o++] = start;
            resp[o++] = count;
            for (uint8_t i = 0; i < count; i++) {
                resp[o++] = g_cfg.palette[start + i][0] & 0x3FU;
                resp[o++] = g_cfg.palette[start + i][1] & 0x3FU;
                resp[o++] = g_cfg.palette[start + i][2] & 0x3FU;
            }
            resp[o++] = 0xF7;
            send_sysex_all(resp, o);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x06U: /* SET_BANK: [bank 0..3] */
        if (plen >= 1U && p[0] < EMP16_NUM_BANKS) {
            g_cfg.active_bank = p[0];
            refresh_local_leds();
            s_oled_dirty = true;
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x10U: /* SET_PALETTE_ENTRY: [idx, r, g, b] */
        if (plen >= 4U && p[0] < EMP16_RGB_PALETTE_SIZE) {
            uint8_t idx = p[0];
            g_cfg.palette[idx][0] = p[1] & 0x3FU;
            g_cfg.palette[idx][1] = p[2] & 0x3FU;
            g_cfg.palette[idx][2] = p[3] & 0x3FU;
            led_rgb_upload_palette(g_cfg.palette);
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x11U: /* SET_RGB_LEDS: [start_idx, col0, col1, ...] */
        if (plen >= 2U) {
            uint8_t start = p[0];
            for (uint8_t i = 1U; i < plen; i++) {
                uint8_t led = (uint8_t)(start + i - 1U);
                if (led < EMP16_RGB_LED_COUNT) {
                    rgb_set_cached(led, p[i] & 0x3FU);
                }
            }
            send_sysex_ack(cmd, 0);
        }
        break;

    case 0x12U: /* SET_BUTTON_LEDS: [low7, high2] */
        if (plen >= 2U) {
            uint16_t mask = (uint16_t)(p[0] & 0x7FU) | (uint16_t)((p[1] & 0x03U) << 7);
            led_buttons_set_mask(mask);
            send_sysex_ack(cmd, 0);
        }
        break;

    case 0x13U: /* SET_LED_MODE: [0=local, 1=external] */
        if (plen >= 1U) {
            g_cfg.external_leds = p[0] ? 1U : 0U;
            if (!g_cfg.external_leds) {
                refresh_local_leds();
            }
            s_oled_dirty = true;
            send_sysex_ack(cmd, 0);
        }
        break;

    case 0x14U: /* SET_BLE_ENABLED: [0=off, 1=on] */
        if (plen >= 1U) {
            g_cfg.ble_enabled = p[0] ? 1U : 0U;
            midi_ble_set_enabled(g_cfg.ble_enabled != 0U);
            snprintf(s_last_line1, sizeof(s_last_line1), "BLE MIDI");
            snprintf(s_last_line2, sizeof(s_last_line2), "%s", g_cfg.ble_enabled ? "ON (SYSEX)" : "OFF (SYSEX)");
            s_oled_dirty = true;
            send_sysex_ack(cmd, 0);
        }
        break;

    case 0x20U: /* CONFIG_PAD: [bank, pad, ch, num, idle_col, hit_col, mode] */
        if (plen >= 7U && p[0] < EMP16_NUM_BANKS && p[1] < EMP16_NUM_PADS) {
            pad_cfg_t *pc = &g_cfg.pads[p[0]][p[1]];
            pc->channel    = p[2] & 0x0FU;
            pc->number     = p[3] & 0x7FU;
            pc->idle_color = p[4] & 0x3FU;
            pc->hit_color  = p[5] & 0x3FU;
            pc->mode       = p[6] & 0x03U;
            refresh_local_leds();
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x21U: /* CONFIG_FADER: [fader, ch, cc, min, max] */
        if (plen >= 5U && p[0] < EMP16_NUM_FADERS) {
            fader_cfg_t *fc = &g_cfg.faders[p[0]];
            fc->channel = p[1] & 0x0FU;
            fc->cc      = p[2] & 0x7FU;
            fc->min_val = p[3] & 0x7FU;
            fc->max_val = p[4] & 0x7FU;
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x22U: /* CONFIG_ENCODER: [enc, ch, cc, mode] */
        if (plen >= 4U && p[0] < EMP16_NUM_ENCODERS) {
            enc_cfg_t *ec = &g_cfg.encoders[p[0]];
            ec->channel = p[1] & 0x0FU;
            ec->cc      = p[2] & 0x7FU;
            ec->mode    = p[3] & 0x03U;
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x23U: /* CONFIG_PAD_DYNAMICS: [th_hi7, th_lo7, curve, scan_ms, mask_ms, full_level, (opt: max_hi7, max_lo7)] */
        if (plen >= 6U) {
            g_cfg.pad_dyn.threshold  = (uint16_t)(((uint16_t)(p[0] & 0x7FU) << 7) | (p[1] & 0x7FU));
            g_cfg.pad_dyn.curve      = p[2] & 0x03U;
            g_cfg.pad_dyn.scan_ms    = (p[3] > 0U) ? p[3] : 1U;
            g_cfg.pad_dyn.mask_ms    = p[4];
            g_cfg.pad_dyn.full_level = (p[5] != 0U);
            if (plen >= 8U) {
                uint16_t mx = (uint16_t)(((uint16_t)(p[6] & 0x7FU) << 7) | (p[7] & 0x7FU));
                if (mx > g_cfg.pad_dyn.threshold) {
                    g_cfg.pad_dyn.max_adc = mx;
                }
            }
            refresh_local_leds();
            s_oled_dirty = true;
            send_sysex_ack(cmd, 0);
        } else {
            send_sysex_ack(cmd, 1);
        }
        break;

    case 0x30U: /* SAVE_CONFIG */
        send_sysex_ack(cmd, config_save() ? 0U : 1U);
        snprintf(s_last_line1, sizeof(s_last_line1), "CONFIG SAVED");
        snprintf(s_last_line2, sizeof(s_last_line2), "VIA SYSEX");
        s_oled_dirty = true;
        break;

    case 0x31U: /* RESET_CONFIG */
        config_set_defaults();
        midi_ble_set_enabled(g_cfg.ble_enabled != 0U);
        led_rgb_upload_palette(g_cfg.palette);
        refresh_local_leds();
        snprintf(s_last_line1, sizeof(s_last_line1), "CONFIG RESET");
        snprintf(s_last_line2, sizeof(s_last_line2), "DEFAULTS");
        s_oled_dirty = true;
        send_sysex_ack(cmd, 0);
        break;

    case EMP16_SYSEX_CMD_DFU: /* 0x7F REBOOT_DFU */
        reboot_to_dfu();
        break;

    default:
        send_sysex_ack(cmd, 0x7FU);
        break;
    }
}

static void handle_sysex_chunk(const uint8_t *bytes, uint8_t n, bool ends)
{
    for (uint8_t i = 0; i < n; i++) {
        uint8_t b = bytes[i];
        if (b == 0xF0U) {
            s_sysex_active = true;
            s_sysex_len = 0;
        }
        if (s_sysex_active && s_sysex_len < sizeof(s_sysex_buf)) {
            s_sysex_buf[s_sysex_len++] = b;
        }
        if (b == 0xF7U && s_sysex_active) {
            s_sysex_active = false;
            handle_sysex_complete(s_sysex_buf, s_sysex_len);
            s_sysex_len = 0;
        }
    }
    if (ends) {
        s_sysex_active = false;
    }
}

static void handle_midi_packet(const uint8_t pkt[4])
{
    uint8_t cin = pkt[0] & 0x0FU;
    if (cin == 0x04U) { handle_sysex_chunk(&pkt[1], 3, false); return; }
    if (cin == 0x05U) { handle_sysex_chunk(&pkt[1], 1, true);  return; }
    if (cin == 0x06U) { handle_sysex_chunk(&pkt[1], 2, true);  return; }
    if (cin == 0x07U) { handle_sysex_chunk(&pkt[1], 3, true);  return; }

    uint8_t msg = pkt[1] & 0xF0U;
    uint8_t d1  = pkt[2] & 0x7FU;
    uint8_t d2  = pkt[3] & 0x7FU;

    /* Direct MIDI Note control of RGB LEDs:
     *   Notes 36..51 -> Logical Pads 1..16
     *   Notes 0..24  -> Raw RGB LED indices 0..24
     *   Velocity 0 = off, 1..63 = palette index 1..63, 64..127 = palette index ((v-64)%63)+1
     */
    if (msg == 0x90U || msg == 0x80U) {
        uint8_t col = 0;
        if (msg == 0x90U && d2 > 0U) {
            col = (d2 < 64U) ? d2 : (uint8_t)(((d2 - 64U) % 63U) + 1U);
        }
        if (d1 >= 36U && d1 < 52U) {
            rgb_set_cached(EMP16_PAD_TO_RGB_IDX[d1 - 36U], col);
        } else if (d1 < EMP16_RGB_LED_COUNT) {
            rgb_set_cached(d1, col);
        }
    } else if (msg == 0xB0U) {
        /* Legacy/quick CC LED control */
        if (d1 == 0U && d2 == 0U) {
            memset(s_rgb_cache, 0, sizeof(s_rgb_cache));
            led_rgb_clear_all();
            led_buttons_set_mask(0);
        } else if (d1 == 1U) {
            uint16_t cur = led_buttons_get_mask() & 0x0180U;
            led_buttons_set_mask((uint16_t)(cur | d2));
        } else if (d1 == 2U) {
            uint16_t cur = led_buttons_get_mask() & 0x007FU;
            uint16_t hi  = (uint16_t)(((d2 & 1U) << 7) | (((d2 >> 1) & 1U) << 8));
            led_buttons_set_mask((uint16_t)(cur | hi));
        } else if (d1 >= 20U && d1 < (20U + EMP16_RGB_LED_COUNT)) {
            rgb_set_cached((uint8_t)(d1 - 20U), d2 & 0x3FU);
        }
    }
}

/* --------------------------------------------------------------------------
 * Main Loop
 * -------------------------------------------------------------------------- */

int main(void)
{
    /* Relocate interrupt vector table to app slot (SystemInit resets VTOR to 0x08000000) */
    SCB->VTOR = EMP16_APP_BASE;
    __DSB();
    __ISB();

    SysTick_Config(EMP16_SYSCLK_HZ / 1000UL);

    config_load();
    midi_ble_init(g_cfg.ble_enabled != 0U);
    led_buttons_init();
    buttons_init();
    encoders_init();
    oled_init();
    midi_trs_init();
    led_rgb_init();
    led_rgb_upload_palette(g_cfg.palette);
    adc_mux_init();
    usb_midi_init();

    memset(s_rgb_cache, 0xFF, sizeof(s_rgb_cache));
    refresh_local_leds();
    render_oled();

    uint32_t last_1ms    = millis();
    uint32_t last_btn_ms = last_1ms;
    uint32_t chord_ms    = 0;
    uint32_t prev_raw    = 0;

    while (1) {
        /* 1. Process incoming USB-MIDI and BLE-MIDI packets immediately */
        uint8_t pkt[4];
        while (usb_midi_read_packet(pkt)) {
            handle_midi_packet(pkt);
        }
        while (midi_ble_read_packet(pkt)) {
            handle_midi_packet(pkt);
        }

        uint32_t now = millis();

        /* 2. 1 kHz control-surface scan: 16 pads, 4 faders, 5 encoders */
        if ((uint32_t)(now - last_1ms) >= 1U) {
            last_1ms = now;
            adc_mux_poll_1ms(&g_cfg.pad_dyn);
            encoders_poll_1ms();

            /* Dispatch pad events */
            pad_event_t pev;
            while (adc_mux_pop_pad_event(&pev)) {
                uint8_t bank = g_cfg.active_bank;
                const pad_cfg_t *pc = &g_cfg.pads[bank][pev.pad];

                if (pc->mode == PAD_MODE_NOTE) {
                    uint8_t st = (uint8_t)((pev.note_on ? 0x90U : 0x80U) | (pc->channel & 0x0FU));
                    send_midi3(st, pc->number, pev.velocity);
                    if (pev.note_on) {
                        snprintf(s_last_line1, sizeof(s_last_line1), "PAD %02u N:%u",
                                 (unsigned)(pev.pad + 1U), (unsigned)pc->number);
                        snprintf(s_last_line2, sizeof(s_last_line2), "V:%3u PK:%u",
                                 (unsigned)pev.velocity, (unsigned)pev.raw_peak);
                    }
                } else if (pc->mode == PAD_MODE_CC_MOM) {
                    uint8_t st = (uint8_t)(0xB0U | (pc->channel & 0x0FU));
                    send_midi3(st, pc->number, pev.note_on ? pev.velocity : 0U);
                } else if (pc->mode == PAD_MODE_CC_TOG && pev.note_on) {
                    s_pad_toggle_state[bank][pev.pad] ^= 1U;
                    uint8_t st = (uint8_t)(0xB0U | (pc->channel & 0x0FU));
                    send_midi3(st, pc->number, s_pad_toggle_state[bank][pev.pad] ? 127U : 0U);
                }

                if (!g_cfg.external_leds) {
                    bool lit = pev.note_on ||
                               (pc->mode == PAD_MODE_CC_TOG && s_pad_toggle_state[bank][pev.pad] != 0U);
                    rgb_set_cached(EMP16_PAD_TO_RGB_IDX[pev.pad], lit ? pc->hit_color : pc->idle_color);
                }
                s_oled_dirty = true;
            }

            /* Dispatch fader events */
            fader_event_t fev;
            while (adc_mux_pop_fader_event(&fev)) {
                const fader_cfg_t *fc = &g_cfg.faders[fev.fader];
                int32_t span = (int32_t)fc->max_val - (int32_t)fc->min_val;
                uint8_t out_val = (uint8_t)((int32_t)fc->min_val + ((span * (int32_t)fev.value) / 127));
                send_midi3((uint8_t)(0xB0U | (fc->channel & 0x0FU)), fc->cc, out_val);
                snprintf(s_last_line1, sizeof(s_last_line1), "FADER %u", (unsigned)(fev.fader + 1U));
                snprintf(s_last_line2, sizeof(s_last_line2), "CC:%u VAL:%u",
                         (unsigned)fc->cc, (unsigned)out_val);
                s_oled_dirty = true;
            }

            /* Dispatch encoder events */
            for (uint8_t e = 0; e < EMP16_NUM_ENCODERS; e++) {
                int8_t delta = encoders_take_delta(e);
                if (delta != 0) {
                    const enc_cfg_t *ec = &g_cfg.encoders[e];
                    uint8_t out_val = 0;
                    if (ec->mode == ENC_MODE_ABS) {
                        int16_t v = (int16_t)s_enc_abs_val[e] + (int16_t)(delta * 2);
                        if (v < 0) v = 0;
                        if (v > 127) v = 127;
                        s_enc_abs_val[e] = (uint8_t)v;
                        out_val = s_enc_abs_val[e];
                    } else if (ec->mode == ENC_MODE_REL_2S) {
                        out_val = (uint8_t)((delta > 0) ? delta : (128 + delta)) & 0x7FU;
                    } else {
                        int16_t v = 64 + delta;
                        if (v < 1) v = 1;
                        if (v > 127) v = 127;
                        out_val = (uint8_t)v;
                    }
                    send_midi3((uint8_t)(0xB0U | (ec->channel & 0x0FU)), ec->cc, out_val);
                    if (e < 4U) {
                        snprintf(s_last_line1, sizeof(s_last_line1), "KNOB %u (%+d)", (unsigned)(e + 1U), (int)delta);
                    } else {
                        snprintf(s_last_line1, sizeof(s_last_line1), "NAV (%+d)", (int)delta);
                    }
                    snprintf(s_last_line2, sizeof(s_last_line2), "CC:%u VAL:%u",
                             (unsigned)ec->cc, (unsigned)out_val);
                    s_oled_dirty = true;
                }
            }
        }

        /* 3. 100 Hz button matrix scan + 2-second Shift+Menu DFU hold */
        if ((uint32_t)(now - last_btn_ms) >= 10U) {
            last_btn_ms = now;
            uint32_t raw = buttons_scan_raw();
            if (raw == prev_raw && raw != s_btn_state) {
                uint32_t changed = raw ^ s_btn_state;
                s_btn_state = raw;
                for (uint8_t i = 0; i < 23U; i++) {
                    if ((changed & (1UL << i)) != 0U) {
                        handle_button_event(i, ((raw & (1UL << i)) != 0U));
                    }
                }
            }
            prev_raw = raw;

            const uint32_t dfu_chord = (1UL << BTN_MENU) | (1UL << BTN_SHIFT);
            if ((s_btn_state & dfu_chord) == dfu_chord) {
                chord_ms += 10U;
                if (chord_ms >= 2000U) {
                    reboot_to_dfu();
                }
            } else {
                chord_ms = 0;
            }
        }

        /* 4. Throttled OLED refresh (~20 Hz max so SPI3 never delays pad scanning) */
        if (s_oled_dirty && (uint32_t)(now - s_last_oled_ms) >= 50U) {
            s_last_oled_ms = now;
            render_oled();
        }
    }
}
