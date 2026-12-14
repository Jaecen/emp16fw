#include "midi_trs.h"
#include "board.h"

void midi_trs_init(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPCEN;
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_UART4EN;

    /* PC10 = UART4_TX (AF_PP 50 MHz), PC11 = UART4_RX (IN_FLOAT) */
    gpio_config_pin(GPIOC, 10, GPIO_CFG_AF_PP_50M);
    gpio_config_pin(GPIOC, 11, GPIO_CFG_IN_FLOAT);

    /* 31,250 baud @ 36 MHz PCLK1 -> BRCF = 36,000,000 / 31,250 = 1152 = 0x0480 */
    UART4->CTRL1 = 0;
    UART4->CTRL2 = 0;
    UART4->CTRL3 = 0;
    UART4->BRCF  = 0x0480U;
    UART4->CTRL1 = USART_CTRL1_UEN | USART_CTRL1_TXEN | USART_CTRL1_RXEN;
}

static void uart4_tx(uint8_t b)
{
    while ((UART4->STS & USART_STS_TXDE) == 0U) {}
    UART4->DAT = b;
}

void midi_trs_send_msg3(uint8_t status, uint8_t d1, uint8_t d2)
{
    uart4_tx(status);
    uart4_tx((uint8_t)(d1 & 0x7FU));
    uart4_tx((uint8_t)(d2 & 0x7FU));
}
