#include "config.h"
#include "emp16_boot.h"
#include "n32g45x.h"
#include <stddef.h>
#include <string.h>

emp16_config_t g_cfg;

#define N32_FLASH_KEY1      0x45670123UL
#define N32_FLASH_KEY2      0xCDEF89ABUL
#define N32_CTRL_PG         (1UL << 0)
#define N32_CTRL_PER        (1UL << 1)
#define N32_CTRL_START      (1UL << 6)
#define N32_CTRL_LOCK       (1UL << 7)
#define N32_STS_BUSY        (1UL << 0)
#define N32_STS_ERR_MASK    ((1UL << 2) | (1UL << 3) | (1UL << 4) | (1UL << 6))
#define N32_STS_CLR_ALL     (N32_STS_ERR_MASK | (1UL << 5))

static uint32_t calc_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

static bool flash_wait(uint32_t timeout)
{
    while ((FLASH->STS & N32_STS_BUSY) != 0U) {
        if (--timeout == 0U) return false;
    }
    return (FLASH->STS & N32_STS_ERR_MASK) == 0U;
}

void config_set_defaults(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.magic           = EMP16_CFG_MAGIC;
    g_cfg.version         = EMP16_CFG_VERSION;
    g_cfg.size            = (uint16_t)sizeof(emp16_config_t);
    g_cfg.active_bank     = 0;
    g_cfg.external_leds   = 0;
    g_cfg.trs_midi_mirror = 1;

    /* Default pad dynamics */
    g_cfg.pad_dyn.threshold  = 110U;
    g_cfg.pad_dyn.max_adc    = 2400U;
    g_cfg.pad_dyn.curve      = PAD_CURVE_LINEAR;
    g_cfg.pad_dyn.scan_ms    = 5U;
    g_cfg.pad_dyn.mask_ms    = 25U;
    g_cfg.pad_dyn.full_level = false;

    /* Bank idle colors: A=Blue(3), B=Green(2), C=Yellow(4), D=Magenta(6); hit = White(7) */
    static const uint8_t bank_idle[EMP16_NUM_BANKS] = { 3, 2, 4, 6 };
    for (uint8_t b = 0; b < EMP16_NUM_BANKS; b++) {
        for (uint8_t p = 0; p < EMP16_NUM_PADS; p++) {
            g_cfg.pads[b][p].channel    = 9U; /* MIDI Ch 10 (drums) */
            g_cfg.pads[b][p].number     = (uint8_t)(36U + (b * 16U) + p);
            g_cfg.pads[b][p].idle_color = bank_idle[b];
            g_cfg.pads[b][p].hit_color  = 7U; /* White */
            g_cfg.pads[b][p].mode       = PAD_MODE_NOTE;
        }
    }

    /* 4 Faders: Ch 1, CC 70..73 */
    for (uint8_t f = 0; f < EMP16_NUM_FADERS; f++) {
        g_cfg.faders[f].channel = 0U;
        g_cfg.faders[f].cc      = (uint8_t)(70U + f);
        g_cfg.faders[f].min_val = 0U;
        g_cfg.faders[f].max_val = 127U;
    }

    /* 5 Encoders: Ch 1, CC 16..20, Absolute 0..127 */
    for (uint8_t e = 0; e < EMP16_NUM_ENCODERS; e++) {
        g_cfg.encoders[e].channel = 0U;
        g_cfg.encoders[e].cc      = (uint8_t)(16U + e);
        g_cfg.encoders[e].mode    = ENC_MODE_ABS;
    }

    /* Default 64-entry RGB palette (0..63 per R,G,B channel) */
    g_cfg.palette[0][0] = 0;  g_cfg.palette[0][1] = 0;  g_cfg.palette[0][2] = 0;
    g_cfg.palette[1][0] = 48; g_cfg.palette[1][1] = 0;  g_cfg.palette[1][2] = 0;  /* Red */
    g_cfg.palette[2][0] = 0;  g_cfg.palette[2][1] = 48; g_cfg.palette[2][2] = 0;  /* Green */
    g_cfg.palette[3][0] = 0;  g_cfg.palette[3][1] = 0;  g_cfg.palette[3][2] = 48; /* Blue */
    g_cfg.palette[4][0] = 48; g_cfg.palette[4][1] = 44; g_cfg.palette[4][2] = 0;  /* Yellow */
    g_cfg.palette[5][0] = 0;  g_cfg.palette[5][1] = 48; g_cfg.palette[5][2] = 48; /* Cyan */
    g_cfg.palette[6][0] = 48; g_cfg.palette[6][1] = 0;  g_cfg.palette[6][2] = 48; /* Magenta */
    g_cfg.palette[7][0] = 40; g_cfg.palette[7][1] = 40; g_cfg.palette[7][2] = 40; /* White */

    for (uint32_t i = 8; i < EMP16_RGB_PALETTE_SIZE; i++) {
        uint32_t h = ((i - 8U) * 192U) / 56U;
        uint8_t r = 0, g = 0, b = 0;
        if (h < 64U) {
            r = (uint8_t)(63U - h);
            g = (uint8_t)h;
        } else if (h < 128U) {
            uint32_t x = h - 64U;
            g = (uint8_t)(63U - x);
            b = (uint8_t)x;
        } else {
            uint32_t x = h - 128U;
            b = (uint8_t)(63U - x);
            r = (uint8_t)x;
        }
        g_cfg.palette[i][0] = (uint8_t)((r * 3U) / 4U);
        g_cfg.palette[i][1] = (uint8_t)((g * 3U) / 4U);
        g_cfg.palette[i][2] = (uint8_t)((b * 3U) / 4U);
    }
}

bool config_load(void)
{
    const emp16_config_t *stored = (const emp16_config_t *)EMP16_CFG_BASE;
    if (stored->magic != EMP16_CFG_MAGIC ||
        stored->version != EMP16_CFG_VERSION ||
        stored->size != sizeof(emp16_config_t)) {
        config_set_defaults();
        return false;
    }
    uint32_t expected = calc_crc32((const uint8_t *)stored, offsetof(emp16_config_t, crc32));
    if (stored->crc32 != expected) {
        config_set_defaults();
        return false;
    }
    memcpy(&g_cfg, stored, sizeof(emp16_config_t));
    if (g_cfg.active_bank >= EMP16_NUM_BANKS) {
        g_cfg.active_bank = 0;
    }
    return true;
}

bool config_save(void)
{
    g_cfg.magic   = EMP16_CFG_MAGIC;
    g_cfg.version = EMP16_CFG_VERSION;
    g_cfg.size    = (uint16_t)sizeof(emp16_config_t);
    g_cfg.crc32   = calc_crc32((const uint8_t *)&g_cfg, offsetof(emp16_config_t, crc32));

    const uint8_t *src = (const uint8_t *)&g_cfg;
    uint32_t total_len = sizeof(emp16_config_t);
    if (total_len > EMP16_CFG_SIZE) {
        return false;
    }

    __disable_irq();
    FLASH->AC &= ~FLASH_AC_ICAHEN;
    FLASH->KEY = N32_FLASH_KEY1;
    FLASH->KEY = N32_FLASH_KEY2;

    bool ok = true;
    /* Erase required 2 KB pages inside [EMP16_CFG_BASE, EMP16_CFG_BASE + EMP16_CFG_SIZE) */
    for (uint32_t off = 0; ok && off < total_len; off += EMP16_FLASH_PAGE_SIZE) {
        FLASH->STS = N32_STS_CLR_ALL;
        ok = flash_wait(0x00200000UL);
        if (ok) {
            FLASH->CTRL |= N32_CTRL_PER;
            FLASH->ADD = EMP16_CFG_BASE + off;
            FLASH->CTRL |= N32_CTRL_START;
            ok = flash_wait(0x00200000UL);
            FLASH->CTRL &= ~N32_CTRL_PER;
        }
    }

    /* Program 32-bit words */
    for (uint32_t off = 0; ok && off < total_len; off += 4U) {
        uint32_t word = 0xFFFFFFFFUL;
        uint32_t rem = total_len - off;
        if (rem >= 4U) {
            memcpy(&word, src + off, 4U);
        } else {
            memcpy(&word, src + off, rem);
        }
        FLASH->STS = N32_STS_CLR_ALL;
        FLASH->CTRL |= N32_CTRL_PG;
        *(volatile uint32_t *)(EMP16_CFG_BASE + off) = word;
        ok = flash_wait(0x00020000UL);
        FLASH->CTRL &= ~N32_CTRL_PG;
        if (ok && (*(volatile uint32_t *)(EMP16_CFG_BASE + off) != word)) {
            ok = false;
        }
    }

    FLASH->CTRL |= N32_CTRL_LOCK;
    FLASH->AC |= FLASH_AC_ICAHRST;
    FLASH->AC &= ~FLASH_AC_ICAHRST;
    FLASH->AC |= FLASH_AC_ICAHEN;
    __enable_irq();

    return ok;
}
