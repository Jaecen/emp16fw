#include "midi_ble.h"
#include "board.h"

/* --------------------------------------------------------------------------
 * U1 BLE MIDI Module Interface:
 *   PA15   : Active-low power/enable MOSFET (Q3/Q4) — LOW = ON, HIGH = OFF
 *   USART1 : PA9 (TX, AF_PP 50M), PA10 (RX, IN_FLOAT) @ 31,250 baud (8N1)
 *            72 MHz PCLK2 / 31,250 = 2304 = 0x0900
 *   Protocol: Raw standard serial MIDI byte stream (U1 handles BLE-MIDI GATT).
 * -------------------------------------------------------------------------- */

#define BLE_RING_CAP 128U /* power of 2 */

static volatile bool    s_enabled = false;

static uint8_t          s_tx_buf[BLE_RING_CAP];
static volatile uint8_t s_tx_head = 0;
static volatile uint8_t s_tx_tail = 0;

static uint8_t          s_rx_buf[BLE_RING_CAP];
static volatile uint8_t s_rx_head = 0;
static volatile uint8_t s_rx_tail = 0;

/* Serial MIDI RX parser state */
static uint8_t s_run_status = 0;
static uint8_t s_msg_buf[3];
static uint8_t s_msg_pos = 0;
static uint8_t s_msg_expected = 0;
static bool    s_in_sysex = false;
static uint8_t s_sysex_pkt[3];
static uint8_t s_sysex_pos = 0;

void USART1_IRQHandler(void)
{
    uint32_t sts = USART1->STS;

    /* RX byte available (also clears ORE if we read DAT) */
    if ((sts & (USART_STS_RXDNE | USART_STS_OREF)) != 0U) {
        uint8_t b = (uint8_t)(USART1->DAT & 0xFFU);
        if ((sts & USART_STS_RXDNE) != 0U) {
            uint8_t next = (uint8_t)((s_rx_head + 1U) & (BLE_RING_CAP - 1U));
            if (next != s_rx_tail) {
                s_rx_buf[s_rx_head] = b;
                s_rx_head = next;
            }
        }
    }

    /* TX data register empty */
    if (((USART1->CTRL1 & USART_CTRL1_TXDEIEN) != 0U) && ((sts & USART_STS_TXDE) != 0U)) {
        if (s_tx_head != s_tx_tail) {
            USART1->DAT = s_tx_buf[s_tx_tail];
            s_tx_tail = (uint8_t)((s_tx_tail + 1U) & (BLE_RING_CAP - 1U));
        } else {
            USART1->CTRL1 &= ~USART_CTRL1_TXDEIEN;
        }
    }
}

static void ble_tx_byte(uint8_t b)
{
    if (!s_enabled) {
        return;
    }
    __disable_irq();
    uint8_t next = (uint8_t)((s_tx_head + 1U) & (BLE_RING_CAP - 1U));
    if (next != s_tx_tail) {
        s_tx_buf[s_tx_head] = b;
        s_tx_head = next;
        USART1->CTRL1 |= USART_CTRL1_TXDEIEN;
    }
    __enable_irq();
}

static void reset_rx_parser(void)
{
    s_run_status   = 0;
    s_msg_pos      = 0;
    s_msg_expected = 0;
    s_in_sysex     = false;
    s_sysex_pos    = 0;
}

void midi_ble_init(bool start_enabled)
{
    /* Enable AFIO, GPIOA, and USART1 clocks */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPAEN | RCC_APB2PCLKEN_USART1EN;

    /* PA15 = active-low BLE power control (start OFF until configured) */
    gpio_config_pin(GPIOA, 15, GPIO_CFG_OUT_PP_50M);
    GPIOA->PBSC = (1UL << 15);

    /* PA9 = USART1_TX (AF_PP 50 MHz), PA10 = USART1_RX (IN_FLOAT) */
    gpio_config_pin(GPIOA, 9, GPIO_CFG_AF_PP_50M);
    gpio_config_pin(GPIOA, 10, GPIO_CFG_IN_FLOAT);

    /* 31,250 baud @ 72 MHz PCLK2 -> BRCF = 72,000,000 / 31,250 = 2304 = 0x0900 */
    USART1->CTRL1 = 0;
    USART1->CTRL2 = 0;
    USART1->CTRL3 = 0;
    USART1->BRCF  = 0x0900U;

    NVIC_SetPriority(USART1_IRQn, 3);
    NVIC_EnableIRQ(USART1_IRQn);

    midi_ble_set_enabled(start_enabled);
}

void midi_ble_set_enabled(bool enable)
{
    __disable_irq();
    s_tx_head = s_tx_tail = 0;
    s_rx_head = s_rx_tail = 0;
    reset_rx_parser();

    if (enable) {
        s_enabled = true;
        /* Pull PA15 LOW to power on U1 BLE module, then enable USART1 TX/RX + RXNE IRQ */
        GPIOA->PBC = (1UL << 15);
        (void)USART1->STS;
        (void)USART1->DAT;
        USART1->CTRL1 = USART_CTRL1_UEN | USART_CTRL1_TXEN | USART_CTRL1_RXEN | USART_CTRL1_RXDNEIEN;
    } else {
        s_enabled = false;
        /* Disable USART1 and pull PA15 HIGH to power off U1 */
        USART1->CTRL1 = 0;
        GPIOA->PBSC = (1UL << 15);
    }
    __enable_irq();
}

bool midi_ble_is_enabled(void)
{
    return s_enabled;
}

void midi_ble_send_msg3(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (!s_enabled) {
        return;
    }
    ble_tx_byte(status);
    ble_tx_byte((uint8_t)(d1 & 0x7FU));
    ble_tx_byte((uint8_t)(d2 & 0x7FU));
}

void midi_ble_send_sysex(const uint8_t *data, uint16_t len)
{
    if (!s_enabled) {
        return;
    }
    for (uint16_t i = 0; i < len; i++) {
        ble_tx_byte(data[i]);
    }
}

static uint8_t channel_msg_len(uint8_t status)
{
    switch (status & 0xF0U) {
    case 0x80U: /* Note Off */
    case 0x90U: /* Note On */
    case 0xA0U: /* Poly Pressure */
    case 0xB0U: /* Control Change */
    case 0xE0U: /* Pitch Bend */
        return 3U;
    case 0xC0U: /* Program Change */
    case 0xD0U: /* Channel Pressure */
        return 2U;
    default:
        return 0U;
    }
}

bool midi_ble_read_packet(uint8_t pkt[4])
{
    while (s_rx_head != s_rx_tail) {
        uint8_t b = s_rx_buf[s_rx_tail];
        s_rx_tail = (uint8_t)((s_rx_tail + 1U) & (BLE_RING_CAP - 1U));

        /* System Realtime (0xF8..0xFF): single byte, doesn't disturb running status or SysEx */
        if (b >= 0xF8U) {
            pkt[0] = 0x0FU;
            pkt[1] = b;
            pkt[2] = 0;
            pkt[3] = 0;
            return true;
        }

        /* SysEx start */
        if (b == 0xF0U) {
            s_in_sysex     = true;
            s_sysex_pkt[0] = 0xF0U;
            s_sysex_pos    = 1U;
            s_run_status   = 0;
            continue;
        }

        /* SysEx end */
        if (b == 0xF7U) {
            if (s_in_sysex) {
                s_in_sysex = false;
                s_sysex_pkt[s_sysex_pos++] = 0xF7U;
                pkt[0] = (uint8_t)(0x04U + s_sysex_pos); /* 1->0x05, 2->0x06, 3->0x07 */
                pkt[1] = s_sysex_pkt[0];
                pkt[2] = (s_sysex_pos > 1U) ? s_sysex_pkt[1] : 0U;
                pkt[3] = (s_sysex_pos > 2U) ? s_sysex_pkt[2] : 0U;
                s_sysex_pos = 0;
                return true;
            }
            continue;
        }

        /* Other Status byte (0x80..0xF6) */
        if ((b & 0x80U) != 0U) {
            s_in_sysex = false;
            s_sysex_pos = 0;
            uint8_t expected = channel_msg_len(b);
            if (expected > 0U) {
                s_run_status   = b;
                s_msg_buf[0]   = b;
                s_msg_pos      = 1U;
                s_msg_expected = expected;
            } else {
                s_run_status   = 0;
                s_msg_pos      = 0;
                s_msg_expected = 0;
            }
            continue;
        }

        /* Data byte (0x00..0x7F) */
        if (s_in_sysex) {
            s_sysex_pkt[s_sysex_pos++] = b;
            if (s_sysex_pos == 3U) {
                pkt[0] = 0x04U; /* SysEx start/continue (3 bytes) */
                pkt[1] = s_sysex_pkt[0];
                pkt[2] = s_sysex_pkt[1];
                pkt[3] = s_sysex_pkt[2];
                s_sysex_pos = 0;
                return true;
            }
            continue;
        }

        if (s_msg_expected == 0U && s_run_status != 0U) {
            /* Running status */
            s_msg_buf[0]   = s_run_status;
            s_msg_pos      = 1U;
            s_msg_expected = channel_msg_len(s_run_status);
        }

        if (s_msg_expected > 0U) {
            s_msg_buf[s_msg_pos++] = b;
            if (s_msg_pos >= s_msg_expected) {
                pkt[0] = (uint8_t)((s_msg_buf[0] >> 4) & 0x0FU);
                pkt[1] = s_msg_buf[0];
                pkt[2] = s_msg_buf[1];
                pkt[3] = (s_msg_expected >= 3U) ? s_msg_buf[2] : 0U;
                s_msg_pos      = 0;
                s_msg_expected = 0;
                return true;
            }
        }
    }

    return false;
}
