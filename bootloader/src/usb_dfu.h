#ifndef EMP16_USB_DFU_H
#define EMP16_USB_DFU_H

#include <stdbool.h>
#include <stdint.h>

/* Initialize U6 USB 2.0 FS peripheral in USB DFU 1.1 mode (VID=0x1209, PID=0xE16F). */
void usb_dfu_init(void);

/* Poll from bootloader main loop: performs queued Flash erase/program and post-manifest reboot.
 * Returns true while actively flashing (useful for blinking status LEDs).
 */
bool usb_dfu_poll(void);

#endif /* EMP16_USB_DFU_H */
