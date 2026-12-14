#include "flash_ops.h"
#include "emp16_boot.h"
#include "n32g45x.h"

#define N32_FLASH_KEY1      0x45670123UL
#define N32_FLASH_KEY2      0xCDEF89ABUL

#define N32_CTRL_PG         (1UL << 0)
#define N32_CTRL_PER        (1UL << 1)
#define N32_CTRL_START      (1UL << 6)
#define N32_CTRL_LOCK       (1UL << 7)

#define N32_STS_BUSY        (1UL << 0)
#define N32_STS_ERR_MASK    ((1UL << 2) | (1UL << 3) | (1UL << 4) | (1UL << 6)) /* PGERR|PVERR|WRPERR|EVERR */
#define N32_STS_CLR_ALL     (N32_STS_ERR_MASK | (1UL << 5))                     /* + EOP */

static bool flash_wait_ready(uint32_t timeout)
{
    while ((FLASH->STS & N32_STS_BUSY) != 0U) {
        if (--timeout == 0U) {
            return false;
        }
    }
    return (FLASH->STS & N32_STS_ERR_MASK) == 0U;
}

static void flash_icache_disable(void)
{
    FLASH->AC &= ~FLASH_AC_ICAHEN;
}

static void flash_icache_flush_enable(void)
{
    FLASH->AC |= FLASH_AC_ICAHRST;
    FLASH->AC &= ~FLASH_AC_ICAHRST;
    FLASH->AC |= FLASH_AC_ICAHEN;
}

bool boot_flash_write_page(uint32_t page_addr, const uint8_t *data, uint32_t len)
{
    /* Strict bounds and alignment enforcement */
    if ((page_addr & (EMP16_FLASH_PAGE_SIZE - 1U)) != 0U) {
        return false;
    }
    if (page_addr < EMP16_APP_BASE || (page_addr + EMP16_FLASH_PAGE_SIZE) > EMP16_APP_END) {
        return false;
    }
    if (len > EMP16_FLASH_PAGE_SIZE) {
        return false;
    }

    flash_icache_disable();

    /* Unlock Flash */
    FLASH->KEY = N32_FLASH_KEY1;
    FLASH->KEY = N32_FLASH_KEY2;

    bool ok = true;

    /* Erase 2 KB page */
    FLASH->STS = N32_STS_CLR_ALL;
    if (!flash_wait_ready(0x00200000UL)) {
        ok = false;
    } else {
        FLASH->CTRL |= N32_CTRL_PER;
        FLASH->ADD = page_addr;
        FLASH->CTRL |= N32_CTRL_START;
        ok = flash_wait_ready(0x00200000UL);
        FLASH->CTRL &= ~N32_CTRL_PER;
    }

    /* Program 32-bit words (N32G45x requires 4-byte aligned 32-bit word writes) */
    for (uint32_t off = 0; ok && off < len; off += 4U) {
        uint32_t word = 0xFFFFFFFFUL;
        uint32_t rem = len - off;
        if (rem >= 4U) {
            word = (uint32_t)data[off]
                 | ((uint32_t)data[off + 1U] << 8)
                 | ((uint32_t)data[off + 2U] << 16)
                 | ((uint32_t)data[off + 3U] << 24);
        } else {
            uint8_t b0 = (rem > 0U) ? data[off]      : 0xFFU;
            uint8_t b1 = (rem > 1U) ? data[off + 1U] : 0xFFU;
            uint8_t b2 = (rem > 2U) ? data[off + 2U] : 0xFFU;
            word = (uint32_t)b0 | ((uint32_t)b1 << 8) | ((uint32_t)b2 << 16) | 0xFF000000UL;
        }

        if (word == 0xFFFFFFFFUL) {
            continue; /* Already erased */
        }

        FLASH->STS = N32_STS_CLR_ALL;
        FLASH->CTRL |= N32_CTRL_PG;
        *(volatile uint32_t *)(page_addr + off) = word;
        ok = flash_wait_ready(0x00020000UL);
        FLASH->CTRL &= ~N32_CTRL_PG;

        if (ok && (*(volatile uint32_t *)(page_addr + off) != word)) {
            ok = false;
        }
    }

    /* Lock Flash and flush/re-enable ICACHE */
    FLASH->CTRL |= N32_CTRL_LOCK;
    flash_icache_flush_enable();

    return ok;
}
