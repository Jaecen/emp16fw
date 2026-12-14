#ifndef EMP16_BOOT_FLASH_OPS_H
#define EMP16_BOOT_FLASH_OPS_H

#include <stdbool.h>
#include <stdint.h>

/* Erase one 2 KB page and program up to 2048 bytes (trailing bytes padded with 0xFF).
 * Strictly enforces [EMP16_APP_BASE, EMP16_APP_END) bounds so the bootloader can never
 * erase or overwrite itself or the persistent user config area.
 */
bool boot_flash_write_page(uint32_t page_addr, const uint8_t *data, uint32_t len);

#endif /* EMP16_BOOT_FLASH_OPS_H */
