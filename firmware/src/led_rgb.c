#include "led_rgb.h"
#include "board.h"

/* Default 64-entry 6-bit RGB palette (0..63 per R, G, B channel).
 * U11 (CH552E) expects native WS2812 GRB byte order on the wire, so
 * led_rgb_upload_palette() transmits [G, R, B].
 *   0 = Off
 *   1 = Red, 2 = Green, 3 = Blue, 4 = Yellow, 5 = Cyan, 6 = Magenta, 7 = White
 *   8..63 = Smooth HSV rainbow across 56 entries
 */
static uint8_t s_palette[EMP16_RGB_PALETTE_SIZE][3];

static void uart5_tx_byte(uint8_t b)
{
    while ((UART5->STS & USART_STS_TXDE) == 0U) {
    }
    UART5->DAT = b;
}

static void uart5_tx_buf(const uint8_t *buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        uart5_tx_byte(buf[i]);
    }
}

static void build_default_palette(void)
{
    /* 0: Off */
    s_palette[0][0] = 0;  s_palette[0][1] = 0;  s_palette[0][2] = 0;
    /* 1..7: Basic colors (6-bit, capped at 48 for comfortable brightness) */
    s_palette[1][0] = 48; s_palette[1][1] = 0;  s_palette[1][2] = 0;
    s_palette[2][0] = 0;  s_palette[2][1] = 48; s_palette[2][2] = 0;
    s_palette[3][0] = 0;  s_palette[3][1] = 0;  s_palette[3][2] = 48;
    s_palette[4][0] = 48; s_palette[4][1] = 48; s_palette[4][2] = 0;
    s_palette[5][0] = 0;  s_palette[5][1] = 48; s_palette[5][2] = 48;
    s_palette[6][0] = 48; s_palette[6][1] = 0;  s_palette[6][2] = 48;
    s_palette[7][0] = 40; s_palette[7][1] = 40; s_palette[7][2] = 40;

    /* 8..63: Smooth color wheel across 56 entries */
    for (uint32_t i = 8; i < EMP16_RGB_PALETTE_SIZE; i++) {
        uint32_t h = ((i - 8U) * 192U) / 56U; /* 0..191 (3 sectors of 64) */
        uint8_t c0 = 0, c1 = 0, c2 = 0;
        if (h < 64U) {
            c0 = (uint8_t)(63U - h);
            c1 = (uint8_t)h;
        } else if (h < 128U) {
            uint32_t x = h - 64U;
            c1 = (uint8_t)(63U - x);
            c2 = (uint8_t)x;
        } else {
            uint32_t x = h - 128U;
            c2 = (uint8_t)(63U - x);
            c0 = (uint8_t)x;
        }
        /* Scale to 75% to keep current draw reasonable */
        s_palette[i][0] = (uint8_t)((c0 * 3U) / 4U);
        s_palette[i][1] = (uint8_t)((c1 * 3U) / 4U);
        s_palette[i][2] = (uint8_t)((c2 * 3U) / 4U);
    }
}

void led_rgb_upload_palette(const uint8_t palette_rgb6[EMP16_RGB_PALETTE_SIZE][3])
{
    static const uint8_t hdr_pal[4]    = { 0xFF, 0xA5, 0xA1, 0x00 };
    static const uint8_t hdr_commit[4] = { 0xFF, 0xA5, 0xA2, 0x00 };

    uart5_tx_buf(hdr_pal, sizeof(hdr_pal));
    for (uint32_t i = 0; i < EMP16_RGB_PALETTE_SIZE; i++) {
        /* U11 expects WS2812 native GRB byte order */
        uart5_tx_byte(palette_rgb6[i][1] & 0x3FU); /* G */
        uart5_tx_byte(palette_rgb6[i][0] & 0x3FU); /* R */
        uart5_tx_byte(palette_rgb6[i][2] & 0x3FU); /* B */
    }
    uart5_tx_buf(hdr_commit, sizeof(hdr_commit));
}

void led_rgb_init(void)
{
    /* Enable AFIO, GPIOC, GPIOD, and UART5 clocks */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPCEN | RCC_APB2PCLKEN_IOPDEN;
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_UART5EN;

    /* PC12 = UART5_TX (AF_PP 50 MHz), PD2 = UART5_RX (IN_FLOAT) */
    gpio_config_pin(GPIOC, 12, GPIO_CFG_AF_PP_50M);
    gpio_config_pin(GPIOD, 2, GPIO_CFG_IN_FLOAT);

    /* 150,000 baud @ 36 MHz PCLK1 -> BRCF = 36,000,000 / 150,000 = 240 = 0x00F0 */
    UART5->CTRL1 = 0;
    UART5->CTRL2 = 0;
    UART5->CTRL3 = 0;
    UART5->BRCF  = 0x00F0U;
    UART5->CTRL1 = USART_CTRL1_UEN | USART_CTRL1_TXEN | USART_CTRL1_RXEN;

    /* Allow U11 (CH552E) time to boot on cold power-up */
    delay_ms(50);

    build_default_palette();
    led_rgb_upload_palette(s_palette);

    /* Match stock U11 init mode bytes */
    static const uint8_t init_seq[4] = { 0x83, 0x82, 0x81, 0x80 };
    uart5_tx_buf(init_seq, sizeof(init_seq));

    led_rgb_clear_all();
}

void led_rgb_set(uint8_t idx, uint8_t color_idx)
{
    if (idx >= EMP16_RGB_LED_COUNT) {
        return;
    }
    uart5_tx_byte((uint8_t)(0x40U + idx));
    uart5_tx_byte(color_idx & 0x3FU);
}

void led_rgb_set_pad(uint8_t pad, uint8_t color_idx)
{
    if (pad >= 16U) {
        return;
    }
    led_rgb_set(EMP16_PAD_TO_RGB_IDX[pad], color_idx);
}

void led_rgb_clear_all(void)
{
    for (uint8_t i = 0; i < EMP16_RGB_LED_COUNT; i++) {
        led_rgb_set(i, 0);
    }
}
