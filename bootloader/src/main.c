#include "emp16_boot.h"
#include "usb_dfu.h"
#include "n32g45x.h"
#include <stdbool.h>
#include <stdint.h>

#define BOOT_SYSCLK_HZ 144000000UL

static volatile uint32_t s_ms = 0;

void SysTick_Handler(void)
{
    s_ms++;
}

void boot_delay_ms(uint32_t ms)
{
    uint32_t start = s_ms;
    while ((uint32_t)(s_ms - start) < ms) {
        __WFI();
    }
}

static inline void gpio_cfg(GPIO_Module *port, uint8_t pin, uint8_t cfg4)
{
    if (pin < 8U) {
        uint32_t s = (uint32_t)pin * 4U;
        port->PL_CFG = (port->PL_CFG & ~(0xFU << s)) | ((uint32_t)cfg4 << s);
    } else {
        uint32_t s = (uint32_t)(pin - 8U) * 4U;
        port->PH_CFG = (port->PH_CFG & ~(0xFU << s)) | ((uint32_t)cfg4 << s);
    }
}

/* Check hardware DFU recovery chord: Shift (PA2 x PB10) + Menu (PA0 x PB1) held at boot */
static bool check_recovery_chord(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN | RCC_APB2PCLKEN_IOPBEN;

    /* PA0..PA5 = matrix column outputs (idle HIGH) */
    for (uint8_t p = 0; p < 6U; p++) {
        gpio_cfg(GPIOA, p, 0x1U); /* OUT_PP 10M */
    }
    GPIOA->PBSC = 0x003FUL;

    /* PB1 (Menu row) and PB10 (Shift row) = floating inputs (external pull-ups) */
    gpio_cfg(GPIOB, 1, 0x4U);
    gpio_cfg(GPIOB, 10, 0x4U);

    uint8_t hits = 0;
    for (uint8_t sample = 0; sample < 5U; sample++) {
        /* Scan Menu: PA0 LOW, read PB1 LOW */
        GPIOA->PBSC = 0x003FUL;
        GPIOA->PBC  = (1UL << 0);
        for (volatile int d = 0; d < 100; d++) { __NOP(); }
        bool menu_down = ((GPIOB->PID & (1UL << 1)) == 0U);

        /* Scan Shift: PA2 LOW, read PB10 LOW */
        GPIOA->PBSC = 0x003FUL;
        GPIOA->PBC  = (1UL << 2);
        for (volatile int d = 0; d < 100; d++) { __NOP(); }
        bool shift_down = ((GPIOB->PID & (1UL << 10)) == 0U);

        GPIOA->PBSC = 0x003FUL;
        if (menu_down && shift_down) {
            hits++;
        }
        boot_delay_ms(2);
    }

    return (hits >= 4U);
}

/* Minimal U7 (74HC595 via remapped SPI2 PC7/PC9 + PC6 latch) indicator for DFU mode */
static void boot_leds_init(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_AFIOEN | RCC_APB2PCLKEN_IOPCEN;
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_SPI2EN;

    AFIO->RMP_CFG3 = (AFIO->RMP_CFG3 & ~(0x3UL << 12)) | (0x1UL << 12);
    gpio_cfg(GPIOC, 7, 0x9U);  /* SPI2_SCK */
    gpio_cfg(GPIOC, 9, 0x9U);  /* SPI2_MOSI */
    gpio_cfg(GPIOC, 6, 0x1U);  /* RCLK latch */
    GPIOC->PBC = (1UL << 6);

    SPI2->CTRL1 = SPI_CTRL1_DATFF | SPI_CTRL1_SSMEN | SPI_CTRL1_SSEL
                | (4UL << 3) | SPI_CTRL1_MSEL | SPI_CTRL1_CLKPOL | SPI_CTRL1_CLKPHA;
    SPI2->CTRL1 |= SPI_CTRL1_SPIEN;
}

static void boot_leds_set(uint8_t mask)
{
    /* Active-low on U7: bit 0 = Menu, bit 7 = Shift */
    uint16_t w = (uint16_t)(~mask) & 0x00FFU;
    while ((SPI2->STS & SPI_STS_TE) == 0U) {}
    SPI2->DAT = w;
    while ((SPI2->STS & SPI_STS_RNE) == 0U) {}
    (void)SPI2->DAT;
    while ((SPI2->STS & SPI_STS_BUSY) != 0U) {}

    GPIOC->PBC  = (1UL << 6);
    GPIOC->PBSC = (1UL << 6);
    __NOP(); __NOP();
    GPIOC->PBC  = (1UL << 6);
}

static bool app_image_valid(void)
{
    uint32_t app_sp    = *(volatile uint32_t *)(EMP16_APP_BASE + 0U);
    uint32_t app_reset = *(volatile uint32_t *)(EMP16_APP_BASE + 4U);

    if (app_sp <= EMP16_SRAM_BASE || app_sp > EMP16_SRAM_END || (app_sp & 0x3U) != 0U) {
        return false;
    }
    if (app_reset < EMP16_APP_BASE || app_reset >= EMP16_APP_END || (app_reset & 1U) == 0U) {
        return false;
    }
    return true;
}

static void jump_to_app(void)
{
    uint32_t app_sp    = *(volatile uint32_t *)(EMP16_APP_BASE + 0U);
    uint32_t app_reset = *(volatile uint32_t *)(EMP16_APP_BASE + 4U);

    __disable_irq();
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    SCB->VTOR = EMP16_APP_BASE;
    __DSB();
    __ISB();

    __set_MSP(app_sp);
    __enable_irq();

    void (*entry)(void) = (void (*)(void))app_reset;
    entry();
    while (1) {}
}

int main(void)
{
    SysTick_Config(BOOT_SYSCLK_HZ / 1000UL);

    /* 1. Check software DFU request mailbox in top-of-SRAM */
    bool force_dfu = false;
    if (EMP16_BOOT_MAILBOX->magic == EMP16_DFU_MAGIC &&
        EMP16_BOOT_MAILBOX->magic_inv == ~EMP16_DFU_MAGIC) {
        EMP16_BOOT_MAILBOX->magic = 0;
        EMP16_BOOT_MAILBOX->magic_inv = 0;
        force_dfu = true;
    }

    /* 2. Check hardware recovery chord (Shift + Menu held on power-up) */
    if (!force_dfu && check_recovery_chord()) {
        force_dfu = true;
    }

    /* 3. Jump to app if valid and DFU was not requested */
    if (!force_dfu && app_image_valid()) {
        jump_to_app();
    }

    /* Enter USB DFU 1.1 mode: keep BLE off (PA15 HIGH), light Menu + Shift LEDs */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN;
    gpio_cfg(GPIOA, 15, 0x1U);
    GPIOA->PBSC = (1UL << 15);

    boot_leds_init();
    boot_leds_set((1U << 0) | (1U << 7)); /* Menu + Shift solid */

    usb_dfu_init();

    uint32_t last_blink = s_ms;
    bool alt = false;

    while (1) {
        bool busy = usb_dfu_poll();
        uint32_t period = busy ? 80U : 500U;
        if ((uint32_t)(s_ms - last_blink) >= period) {
            last_blink = s_ms;
            alt = !alt;
            if (busy) {
                /* Rapid alternate between Menu (bit 0) and Shift (bit 7) while flashing */
                boot_leds_set(alt ? (1U << 0) : (1U << 7));
            } else {
                /* Gentle heartbeat: Menu+Shift solid, OK (bit 6) blinks */
                boot_leds_set((uint8_t)((1U << 0) | (1U << 7) | (alt ? (1U << 6) : 0U)));
            }
        }
    }
}
