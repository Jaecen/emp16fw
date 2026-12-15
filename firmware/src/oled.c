#include "oled.h"
#include "board.h"
#include <string.h>

/* Confirmed OLED pins on GPIOB:
 *   PB3 = SPI3_SCK, PB5 = SPI3_MOSI
 *   PB4 = OLED_RES (active-low), PB6 = OLED_CS (active-low), PB7 = OLED_DC (0=cmd, 1=data)
 */
#define OLED_RES_LOW()  (GPIOB->PBC  = (1UL << 4))
#define OLED_RES_HIGH() (GPIOB->PBSC = (1UL << 4))
#define OLED_CS_LOW()   (GPIOB->PBC  = (1UL << 6))
#define OLED_CS_HIGH()  (GPIOB->PBSC = (1UL << 6))
#define OLED_DC_CMD()   (GPIOB->PBC  = (1UL << 7))
#define OLED_DC_DATA()  (GPIOB->PBSC = (1UL << 7))

static uint8_t s_fb[OLED_WIDTH * (OLED_HEIGHT / 8U)];

/* Compact 5x7 ASCII font for printable characters 0x20..0x5F (uppercase + digits + punctuation) */
static const uint8_t s_font5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* '!' */
    {0x00,0x07,0x00,0x07,0x00}, /* '"' */
    {0x14,0x7F,0x14,0x7F,0x14}, /* '#' */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* '$' */
    {0x23,0x13,0x08,0x64,0x62}, /* '%' */
    {0x36,0x49,0x55,0x22,0x50}, /* '&' */
    {0x00,0x05,0x03,0x00,0x00}, /* '\'' */
    {0x00,0x1C,0x22,0x41,0x00}, /* '(' */
    {0x00,0x41,0x22,0x1C,0x00}, /* ')' */
    {0x14,0x08,0x3E,0x08,0x14}, /* '*' */
    {0x08,0x08,0x3E,0x08,0x08}, /* '+' */
    {0x00,0x50,0x30,0x00,0x00}, /* ',' */
    {0x08,0x08,0x08,0x08,0x08}, /* '-' */
    {0x00,0x60,0x60,0x00,0x00}, /* '.' */
    {0x20,0x10,0x08,0x04,0x02}, /* '/' */
    {0x3E,0x51,0x49,0x45,0x3E}, /* '0' */
    {0x00,0x42,0x7F,0x40,0x00}, /* '1' */
    {0x42,0x61,0x51,0x49,0x46}, /* '2' */
    {0x21,0x41,0x45,0x4B,0x31}, /* '3' */
    {0x18,0x14,0x12,0x7F,0x10}, /* '4' */
    {0x27,0x45,0x45,0x45,0x39}, /* '5' */
    {0x3C,0x4A,0x49,0x49,0x30}, /* '6' */
    {0x01,0x71,0x09,0x05,0x03}, /* '7' */
    {0x36,0x49,0x49,0x49,0x36}, /* '8' */
    {0x06,0x49,0x49,0x29,0x1E}, /* '9' */
    {0x00,0x36,0x36,0x00,0x00}, /* ':' */
    {0x00,0x56,0x36,0x00,0x00}, /* ';' */
    {0x08,0x14,0x22,0x41,0x00}, /* '<' */
    {0x14,0x14,0x14,0x14,0x14}, /* '=' */
    {0x00,0x41,0x22,0x14,0x08}, /* '>' */
    {0x02,0x01,0x51,0x09,0x06}, /* '?' */
    {0x32,0x49,0x79,0x41,0x3E}, /* '@' */
    {0x7E,0x11,0x11,0x11,0x7E}, /* 'A' */
    {0x7F,0x49,0x49,0x49,0x36}, /* 'B' */
    {0x3E,0x41,0x41,0x41,0x22}, /* 'C' */
    {0x7F,0x41,0x41,0x22,0x1C}, /* 'D' */
    {0x7F,0x49,0x49,0x49,0x41}, /* 'E' */
    {0x7F,0x09,0x09,0x09,0x01}, /* 'F' */
    {0x3E,0x41,0x49,0x49,0x7A}, /* 'G' */
    {0x7F,0x08,0x08,0x08,0x7F}, /* 'H' */
    {0x00,0x41,0x7F,0x41,0x00}, /* 'I' */
    {0x20,0x40,0x41,0x3F,0x01}, /* 'J' */
    {0x7F,0x08,0x14,0x22,0x41}, /* 'K' */
    {0x7F,0x40,0x40,0x40,0x40}, /* 'L' */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* 'M' */
    {0x7F,0x04,0x08,0x10,0x7F}, /* 'N' */
    {0x3E,0x41,0x41,0x41,0x3E}, /* 'O' */
    {0x7F,0x09,0x09,0x09,0x06}, /* 'P' */
    {0x3E,0x41,0x51,0x21,0x5E}, /* 'Q' */
    {0x7F,0x09,0x19,0x29,0x46}, /* 'R' */
    {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
    {0x01,0x01,0x7F,0x01,0x01}, /* 'T' */
    {0x3F,0x40,0x40,0x40,0x3F}, /* 'U' */
    {0x1F,0x20,0x40,0x20,0x1F}, /* 'V' */
    {0x3F,0x40,0x38,0x40,0x3F}, /* 'W' */
    {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
    {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
    {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
    {0x00,0x7F,0x41,0x41,0x00}, /* '[' */
    {0x02,0x04,0x08,0x10,0x20}, /* '\\' */
    {0x00,0x41,0x41,0x7F,0x00}, /* ']' */
    {0x04,0x02,0x01,0x02,0x04}, /* '^' */
    {0x40,0x40,0x40,0x40,0x40}, /* '_' */
};

static void spi3_tx_byte(uint8_t b)
{
    while ((SPI3->STS & SPI_STS_TE) == 0U) {}
    SPI3->DAT = b;
    while ((SPI3->STS & SPI_STS_RNE) == 0U) {}
    (void)SPI3->DAT;
}

static void oled_cmd(uint8_t cmd)
{
    OLED_DC_CMD();
    OLED_CS_LOW();
    spi3_tx_byte(cmd);
    while ((SPI3->STS & SPI_STS_BUSY) != 0U) {}
    OLED_CS_HIGH();
}

void oled_init(void)
{
    /* Enable AFIO, GPIOB, and SPI3 clocks */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPBEN;
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_SPI3EN;

    /* Release JTAG pins PB3/PB4 (SWJ_CFG = 010: SWD enabled, JTAG disabled) */
    AFIO->RMP_CFG = (AFIO->RMP_CFG & ~(0x7UL << 24)) | (0x2UL << 24);

    /* PB3 = SPI3_SCK, PB5 = SPI3_MOSI */
    gpio_config_pin(GPIOB, 3, GPIO_CFG_AF_PP_10M);
    gpio_config_pin(GPIOB, 5, GPIO_CFG_AF_PP_10M);

    /* PB4 = RES, PB6 = CS, PB7 = DC */
    gpio_config_pin(GPIOB, 4, GPIO_CFG_OUT_PP_10M);
    gpio_config_pin(GPIOB, 6, GPIO_CFG_OUT_PP_10M);
    gpio_config_pin(GPIOB, 7, GPIO_CFG_OUT_PP_10M);
    OLED_CS_HIGH();
    OLED_DC_CMD();
    OLED_RES_HIGH();

    /* SPI3: Master, 8-bit, SSM/SSI, CPOL=1, CPHA=1, BR=/16 (2.25 MHz @ 36 MHz PCLK1) */
    SPI3->CTRL1 = 0;
    SPI3->CTRL2 = 0;
    SPI3->CTRL1 = SPI_CTRL1_SSMEN | SPI_CTRL1_SSEL
                | (3UL << 3) /* /16 = 2.25 MHz */
                | SPI_CTRL1_MSEL | SPI_CTRL1_CLKPOL | SPI_CTRL1_CLKPHA;
    SPI3->CTRL1 |= SPI_CTRL1_SPIEN;

    /* Hardware reset pulse */
    OLED_RES_LOW();
    delay_ms(10);
    OLED_RES_HIGH();
    delay_ms(10);

    /* Confirmed SSD1306 128x64 init sequence */
    static const uint8_t init_cmds[] = {
        0xAE,       /* Display OFF */
        0xD5, 0x80, /* Clock divide */
        0xA8, 0x3F, /* MUX 64 */
        0xD3, 0x00, /* Display offset 0 */
        0x40,       /* Start line 0 */
        0x8D, 0x14, /* Internal charge pump ON */
        0x20, 0x02, /* Page addressing mode */
        0xC8,       /* COM scan remapped */
        0xA1,       /* Segment remap */
        0xDA, 0x12, /* COM pins */
        0x81, 0xCF, /* Contrast */
        0xD9, 0xF1, /* Pre-charge */
        0xDB, 0x40, /* VCOMH */
        0xA4,       /* Resume RAM content display */
        0xA6,       /* Normal display (non-inverted) */
        0xAF        /* Display ON */
    };
    for (uint32_t i = 0; i < sizeof(init_cmds); i++) {
        oled_cmd(init_cmds[i]);
    }

    oled_clear();
    oled_flush();
}

void oled_clear(void)
{
    memset(s_fb, 0, sizeof(s_fb));
}

void oled_pixel(uint8_t x, uint8_t y, bool on)
{
    if (x >= OLED_WIDTH || y >= OLED_HEIGHT) {
        return;
    }
    uint16_t idx = (uint16_t)x + ((uint16_t)(y >> 3) * OLED_WIDTH);
    uint8_t bit  = (uint8_t)(1U << (y & 7U));
    if (on) {
        s_fb[idx] |= bit;
    } else {
        s_fb[idx] &= (uint8_t)~bit;
    }
}

void oled_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool fill, bool on)
{
    for (uint8_t dy = 0; dy < h; dy++) {
        for (uint8_t dx = 0; dx < w; dx++) {
            if (fill || dx == 0 || dy == 0 || dx == (uint8_t)(w - 1U) || dy == (uint8_t)(h - 1U)) {
                oled_pixel((uint8_t)(x + dx), (uint8_t)(y + dy), on);
            }
        }
    }
}

void oled_text_clipped(uint8_t x, uint8_t page, const char *str, uint8_t max_x)
{
    if (page >= 8U) {
        return;
    }
    if (max_x > OLED_WIDTH) {
        max_x = OLED_WIDTH;
    }
    uint8_t cx = x;
    while (*str != '\0' && (uint16_t)cx + 5U <= max_x) {
        char ch = *str++;
        if (ch >= 'a' && ch <= 'z') {
            ch = (char)(ch - ('a' - 'A'));
        }
        uint8_t idx = (ch >= 0x20 && ch <= 0x5F) ? (uint8_t)(ch - 0x20) : 0U;
        uint16_t off = (uint16_t)page * OLED_WIDTH + cx;
        for (uint8_t col = 0; col < 5U; col++) {
            s_fb[off + col] = s_font5x7[idx][col];
        }
        cx = (uint8_t)(cx + 6U);
    }
}

void oled_text(uint8_t x, uint8_t page, const char *str)
{
    oled_text_clipped(x, page, str, OLED_WIDTH);
}

void oled_flush(void)
{
    for (uint8_t page = 0; page < 8U; page++) {
        oled_cmd((uint8_t)(0xB0U + page));
        oled_cmd(0x10U);
        oled_cmd(0x00U);

        OLED_DC_DATA();
        OLED_CS_LOW();
        const uint8_t *row = &s_fb[(uint16_t)page * OLED_WIDTH];
        for (uint8_t col = 0; col < OLED_WIDTH; col++) {
            spi3_tx_byte(row[col]);
        }
        while ((SPI3->STS & SPI_STS_BUSY) != 0U) {}
        OLED_CS_HIGH();
    }
}
