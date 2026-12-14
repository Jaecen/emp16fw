#include "board.h"
#include "emp16_boot.h"
#include "led_buttons.h"
#include "led_rgb.h"
#include "usb_midi.h"

/* Reboot cleanly into the 16 KB USB DFU 1.1 bootloader */
static void reboot_to_dfu(void)
{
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
 * Minimal 6x4 Button Matrix Scanner (PA0..PA5 cols active-low, PB0/1/10/11 rows)
 * Sends MIDI Note On/Off (Notes 36..59) on press/release so we can verify
 * USB-MIDI TX and interactively map button labels.
 * -------------------------------------------------------------------------- */

static uint32_t s_btn_state = 0;

static void buttons_init(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN | RCC_APB2PCLKEN_IOPBEN;

    /* PA0..PA5 = Matrix column outputs (idle HIGH) */
    for (uint8_t pin = 0; pin < 6U; pin++) {
        gpio_config_pin(GPIOA, pin, GPIO_CFG_OUT_PP_10M);
    }
    GPIOA->PBSC = 0x003FUL;

    /* PB0, PB1, PB10, PB11 = Matrix row inputs (external pull-ups) */
    gpio_config_pin(GPIOB, 0, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 1, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 10, GPIO_CFG_IN_FLOAT);
    gpio_config_pin(GPIOB, 11, GPIO_CFG_IN_FLOAT);
}

static uint32_t buttons_scan_raw(void)
{
    uint32_t pressed = 0;
    for (uint8_t col = 0; col < 6U; col++) {
        /* Drive only this column LOW */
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

/* --------------------------------------------------------------------------
 * Incoming USB-MIDI Handler (Host -> EMP16)
 *   - Note On (0x9n, vel > 0) : Light RGB LED (note % 25) with palette color (vel & 0x3F)
 *   - Note Off (0x8n / vel=0) : Turn off RGB LED (note % 25)
 *   - CC 0                    : val=0 clears all RGB LEDs; val>0 resumes bring-up chase
 *   - CC 1                    : Button LEDs 0..6 bitmask (U7 74HC595)
 *   - CC 2                    : Button LEDs 7..8 (bit0 = U7 bit7, bit1 = PC13)
 *   - CC 20..44               : Directly set RGB LED (cc - 20) to color (val & 0x3F)
 *   Echoes received Note/CC packets back to host to verify bidirectional USB-MIDI.
 * -------------------------------------------------------------------------- */

static bool s_chase_active = true;
static uint8_t s_sysex_buf[16];
static uint8_t s_sysex_len = 0;
static bool    s_sysex_active = false;

static void handle_sysex_complete(const uint8_t *buf, uint8_t len)
{
    /* Reboot to DFU Bootloader: F0 7D 45 4D 50 16 7F F7 */
    if (len == 8U &&
        buf[0] == 0xF0U &&
        buf[1] == EMP16_SYSEX_MFG_ID &&
        buf[2] == 'E' && buf[3] == 'M' && buf[4] == 'P' &&
        buf[5] == 0x16U &&
        buf[6] == EMP16_SYSEX_CMD_DFU &&
        buf[7] == 0xF7U) {
        reboot_to_dfu();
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
    if (cin == 0x04U) {
        handle_sysex_chunk(&pkt[1], 3, false);
        return;
    }
    if (cin == 0x05U) {
        handle_sysex_chunk(&pkt[1], 1, true);
        return;
    }
    if (cin == 0x06U) {
        handle_sysex_chunk(&pkt[1], 2, true);
        return;
    }
    if (cin == 0x07U) {
        handle_sysex_chunk(&pkt[1], 3, true);
        return;
    }

    uint8_t status = pkt[1];
    uint8_t msg    = status & 0xF0U;
    uint8_t d1     = pkt[2] & 0x7FU;
    uint8_t d2     = pkt[3] & 0x7FU;

    if (msg == 0x90U || msg == 0x80U) {
        s_chase_active = false;
        uint8_t led_idx = (uint8_t)(d1 % EMP16_RGB_LED_COUNT);
        if (msg == 0x90U && d2 > 0U) {
            uint8_t color = d2 & 0x3FU;
            if (color == 0U) {
                color = 7U; /* White fallback when vel == 64 */
            }
            led_rgb_set(led_idx, color);
        } else {
            led_rgb_set(led_idx, 0U);
        }
        /* Echo back to host */
        usb_midi_send_packet(pkt);
    } else if (msg == 0xB0U) {
        if (d1 == 0U) {
            if (d2 == 0U) {
                s_chase_active = false;
                led_rgb_clear_all();
                led_buttons_set_mask(0);
            } else {
                s_chase_active = true;
            }
        } else if (d1 == 1U) {
            s_chase_active = false;
            uint16_t cur = led_buttons_get_mask() & 0x0180U;
            led_buttons_set_mask((uint16_t)(cur | (d2 & 0x7FU)));
        } else if (d1 == 2U) {
            s_chase_active = false;
            uint16_t cur = led_buttons_get_mask() & 0x007FU;
            uint16_t hi  = (uint16_t)(((d2 & 0x01U) << 7) | (((d2 >> 1) & 0x01U) << 8));
            led_buttons_set_mask((uint16_t)(cur | hi));
        } else if (d1 >= 20U && d1 < (20U + EMP16_RGB_LED_COUNT)) {
            s_chase_active = false;
            led_rgb_set((uint8_t)(d1 - 20U), (uint8_t)(d2 & 0x3FU));
        }
        usb_midi_send_packet(pkt);
    }
}

int main(void)
{
    /* Relocate interrupt vector table to relocated app slot (SystemInit resets VTOR to 0x08000000) */
    SCB->VTOR = EMP16_APP_BASE;
    __DSB();
    __ISB();

    /* SystemInit() already ran from startup_n32g45x_gcc.s -> 144 MHz SYSCLK */
    SysTick_Config(EMP16_SYSCLK_HZ / 1000UL);

    /* Keep BLE module U1 powered OFF (PA15 HIGH, active-low enable) */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN;
    gpio_config_pin(GPIOA, 15, GPIO_CFG_OUT_PP_10M);
    GPIOA->PBSC = (1UL << 15);

    led_buttons_init();
    buttons_init();
    led_rgb_init();
    usb_midi_init();

    uint32_t last_anim_ms = millis();
    uint32_t last_btn_ms  = millis();
    uint32_t chord_ms     = 0;
    uint8_t  rgb_step     = 0;
    uint8_t  btn_led_step = 0;
    uint32_t prev_raw     = 0;

    while (1) {
        /* 1. Process incoming USB-MIDI packets */
        uint8_t pkt[4];
        while (usb_midi_read_packet(pkt)) {
            handle_midi_packet(pkt);
        }

        uint32_t now = millis();

        /* 2. Scan 6x4 button matrix every 10 ms (2-sample debounce) */
        if ((uint32_t)(now - last_btn_ms) >= 10U) {
            last_btn_ms = now;
            uint32_t raw = buttons_scan_raw();
            if (raw == prev_raw && raw != s_btn_state) {
                uint32_t changed = raw ^ s_btn_state;
                s_btn_state = raw;
                for (uint8_t i = 0; i < 23U; i++) {
                    if ((changed & (1UL << i)) != 0U) {
                        bool down = ((raw & (1UL << i)) != 0U);
                        usb_midi_send_msg3(down ? 0x90U : 0x80U, (uint8_t)(36U + i), down ? 100U : 0U);
                    }
                }
            }
            prev_raw = raw;

            /* Hold Menu (bit 1) + Shift (bit 10) for 2 seconds to reboot into DFU */
            const uint32_t dfu_chord = (1UL << 1) | (1UL << 10);
            if ((s_btn_state & dfu_chord) == dfu_chord) {
                chord_ms += 10U;
                if (chord_ms >= 2000U) {
                    reboot_to_dfu();
                }
            } else {
                chord_ms = 0;
            }
        }

        /* 3. Bring-up animation: chase pad RGB LEDs & button LEDs until host takes over */
        if (s_chase_active && (uint32_t)(now - last_anim_ms) >= 180U) {
            last_anim_ms = now;

            /* Turn off previous RGB LED and light next one with cycling palette color */
            uint8_t prev_led = (uint8_t)((rgb_step + EMP16_RGB_LED_COUNT - 1U) % EMP16_RGB_LED_COUNT);
            led_rgb_set(prev_led, 0U);
            uint8_t color = (uint8_t)(1U + (rgb_step % 7U));
            led_rgb_set(rgb_step, color);
            rgb_step = (uint8_t)((rgb_step + 1U) % EMP16_RGB_LED_COUNT);

            /* Chase the 9 single-color button LEDs (U7 bits 0..7 + PC13 bit 8) */
            led_buttons_set_mask((uint16_t)(1U << btn_led_step));
            btn_led_step = (uint8_t)((btn_led_step + 1U) % 9U);
        }
    }
}
