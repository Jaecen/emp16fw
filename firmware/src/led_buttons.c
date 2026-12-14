#include "led_buttons.h"
#include "board.h"

static uint16_t s_led_mask = 0;

static void spi2_send16(uint16_t word)
{
    while ((SPI2->STS & SPI_STS_TE) == 0U) {
    }
    SPI2->DAT = word;
    while ((SPI2->STS & SPI_STS_RNE) == 0U) {
    }
    (void)SPI2->DAT;
    while ((SPI2->STS & SPI_STS_BUSY) != 0U) {
    }
}

void led_buttons_init(void)
{
    /* Enable AFIO, GPIOC, and SPI2 clocks */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPCEN;
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_SPI2EN;

    /* Remap SPI2 to PC7 (SCK) and PC9 (MOSI): AFIO_RMP_CFG3.SPI2_RMP = 1 */
    AFIO->RMP_CFG3 = (AFIO->RMP_CFG3 & ~(0x3UL << 12)) | (0x1UL << 12);

    /* PC7 = SPI2_SCK, PC9 = SPI2_MOSI */
    gpio_config_pin(GPIOC, 7, GPIO_CFG_AF_PP_10M);
    gpio_config_pin(GPIOC, 9, GPIO_CFG_AF_PP_10M);

    /* PC6 = 74HC595 RCLK (latch), PC13 = 9th button LED */
    gpio_config_pin(GPIOC, 6, GPIO_CFG_OUT_PP_10M);
    gpio_config_pin(GPIOC, 13, GPIO_CFG_OUT_PP_10M);
    GPIOC->PBC = (1UL << 6) | (1UL << 13);

    /* SPI2: Master, 16-bit, software NSS, CPOL=1, CPHA=1, BR=/32 (1.125 MHz @ 36 MHz PCLK1) */
    SPI2->CTRL1 = 0;
    SPI2->CTRL2 = 0;
    SPI2->CTRL1 = SPI_CTRL1_DATFF
                | SPI_CTRL1_SSMEN
                | SPI_CTRL1_SSEL
                | (4UL << 3)       /* BR = /32 */
                | SPI_CTRL1_MSEL
                | SPI_CTRL1_CLKPOL
                | SPI_CTRL1_CLKPHA;
    SPI2->CTRL1 |= SPI_CTRL1_SPIEN;

    led_buttons_set_mask(0);
}

void led_buttons_set_mask(uint16_t mask)
{
    s_led_mask = mask & 0x01FFU;

    /* U7 outputs are active-low (0 = LED on, 1 = LED off) */
    uint16_t sr_word = (uint16_t)(~s_led_mask) & 0x00FFU;
    spi2_send16(sr_word);

    /* Latch RCLK (PC6): low -> high -> low */
    GPIOC->PBC  = (1UL << 6);
    GPIOC->PBSC = (1UL << 6);
    __NOP();
    __NOP();
    GPIOC->PBC  = (1UL << 6);

    /* Bit 8 drives PC13 directly (active-high) */
    if ((s_led_mask & (1U << 8)) != 0U) {
        GPIOC->PBSC = (1UL << 13);
    } else {
        GPIOC->PBC = (1UL << 13);
    }
}

uint16_t led_buttons_get_mask(void)
{
    return s_led_mask;
}
