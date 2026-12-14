#ifndef EMP16_BOARD_H
#define EMP16_BOARD_H

#include <stdint.h>
#include "n32g45x.h"

/* Confirmed EMP16 clock tree (8 MHz HSE crystal Y1 x 18 PLL) */
#define EMP16_SYSCLK_HZ  144000000UL
#define EMP16_HCLK_HZ    144000000UL
#define EMP16_PCLK2_HZ   72000000UL
#define EMP16_PCLK1_HZ   36000000UL

/* Nations N32G452 internal USB D+ 1.5k pull-up control register */
#define N32_USB_DP_CTRL      (*((volatile uint32_t *)0x40001820UL))
#define N32_USB_DP_PULLUP    (1UL << 28)

/* GPIO 4-bit mode+cnf helper for N32G45x PL_CFG / PH_CFG */
#define GPIO_CFG_ANALOG      0x0U
#define GPIO_CFG_IN_FLOAT    0x4U
#define GPIO_CFG_IN_PUPD     0x8U
#define GPIO_CFG_OUT_PP_10M  0x1U
#define GPIO_CFG_OUT_PP_50M  0x3U
#define GPIO_CFG_AF_PP_10M   0x9U
#define GPIO_CFG_AF_PP_50M   0xBU

static inline void gpio_config_pin(GPIO_Module *port, uint8_t pin, uint8_t cfg4)
{
    if (pin < 8U) {
        uint32_t shift = (uint32_t)pin * 4U;
        port->PL_CFG = (port->PL_CFG & ~(0xFU << shift)) | ((uint32_t)cfg4 << shift);
    } else {
        uint32_t shift = (uint32_t)(pin - 8U) * 4U;
        port->PH_CFG = (port->PH_CFG & ~(0xFU << shift)) | ((uint32_t)cfg4 << shift);
    }
}

/* Millisecond monotonic clock (provided by main.c SysTick_Handler) */
uint32_t millis(void);
void delay_ms(uint32_t ms);

#endif /* EMP16_BOARD_H */
