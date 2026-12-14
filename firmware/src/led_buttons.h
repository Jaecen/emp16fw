#ifndef EMP16_LED_BUTTONS_H
#define EMP16_LED_BUTTONS_H

#include <stdint.h>
#include <stdbool.h>

/* Confirmed single-color button LED bitmask assignments (U7 74HC595 bits 0..7 + PC13 bit 8) */
#define BTN_LED_MENU        (1U << 0)
#define BTN_LED_16_LEVEL    (1U << 1)
#define BTN_LED_D           (1U << 2)
#define BTN_LED_C           (1U << 3)
#define BTN_LED_B           (1U << 4)
#define BTN_LED_A           (1U << 5)
#define BTN_LED_OK          (1U << 6)
#define BTN_LED_SHIFT       (1U << 7)
#define BTN_LED_NOTE_REPEAT (1U << 8)

/* Initialize U7 (74HC595 via remapped SPI2 PC7/PC9 + PC6 latch) and PC13 (Note Repeat LED). */
void led_buttons_init(void);

/* Set bits 0..7 for U7 (74HC595, bit=1 turns LED ON) and bit 8 for PC13. */
void led_buttons_set_mask(uint16_t mask);

/* Return current 9-bit LED mask. */
uint16_t led_buttons_get_mask(void);

#endif /* EMP16_LED_BUTTONS_H */
