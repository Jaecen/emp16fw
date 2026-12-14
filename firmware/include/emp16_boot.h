#ifndef EMP16_BOOT_H
#define EMP16_BOOT_H

#include <stdint.h>

/* Flash partitioning on Nations N32G452RBL7 (128 KB total, 2 KB pages) */
#define EMP16_FLASH_PAGE_SIZE   0x00000800UL /* 2 KB */

#define EMP16_BOOT_BASE         0x08000000UL /* 16 KB (8 pages)  */
#define EMP16_BOOT_SIZE         0x00004000UL

#define EMP16_APP_BASE          0x08004000UL /* 104 KB (52 pages) */
#define EMP16_APP_SIZE          0x0001A000UL
#define EMP16_APP_END           (EMP16_APP_BASE + EMP16_APP_SIZE) /* 0x0801E000 */

#define EMP16_CFG_BASE          0x0801E000UL /* 8 KB (4 pages) for persistent user config */
#define EMP16_CFG_SIZE          0x00002000UL

#define EMP16_SRAM_BASE         0x20000000UL
#define EMP16_SRAM_SIZE         0x00014000UL /* 80 KB */
#define EMP16_SRAM_END          (EMP16_SRAM_BASE + EMP16_SRAM_SIZE)

/* Top 16 bytes of SRAM reserved as no-init mailbox across NVIC_SystemReset() */
#define EMP16_BOOT_MAILBOX_ADDR 0x20013FF0UL
#define EMP16_DFU_MAGIC         0xB007DF01UL

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t magic_inv;
    volatile uint32_t reserved[2];
} emp16_boot_mailbox_t;

#define EMP16_BOOT_MAILBOX ((emp16_boot_mailbox_t *)EMP16_BOOT_MAILBOX_ADDR)

/* MIDI SysEx command to reboot into DFU bootloader:
 *   F0 7D 45 4D 50 16 7F F7
 */
#define EMP16_SYSEX_MFG_ID      0x7DU
#define EMP16_SYSEX_CMD_DFU     0x7FU

#endif /* EMP16_BOOT_H */
