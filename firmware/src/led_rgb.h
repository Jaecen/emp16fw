#ifndef EMP16_LED_RGB_H
#define EMP16_LED_RGB_H

#include <stdint.h>

#define EMP16_RGB_LED_COUNT     25U
#define EMP16_RGB_PALETTE_SIZE  64U

/* Confirmed U11 (CH552E) physical RGB LED indices (0..24) */
enum {
    RGB_LED_REWIND       = 0,
    RGB_LED_FORWARD      = 1,
    RGB_LED_CYCLE_ACTIVE = 2,
    RGB_LED_RECORD       = 3,
    RGB_LED_START        = 4,
    RGB_LED_KNOB_BANK    = 5,
    RGB_LED_STEP         = 6,
    RGB_LED_PLAY_STOP    = 7,
    RGB_LED_PAD13        = 8,
    RGB_LED_PAD9         = 9,
    RGB_LED_PAD5         = 10,
    RGB_LED_PAD1         = 11,
    RGB_LED_PAD2         = 12,
    RGB_LED_PAD6         = 13,
    RGB_LED_PAD10        = 14,
    RGB_LED_PAD14        = 15,
    RGB_LED_PAD15        = 16,
    RGB_LED_PAD11        = 17,
    RGB_LED_PAD7         = 18,
    RGB_LED_PAD3         = 19,
    RGB_LED_PAD4         = 20,
    RGB_LED_PAD8         = 21,
    RGB_LED_PAD12        = 22,
    RGB_LED_PAD16        = 23,
    RGB_LED_FULL_LEVEL   = 24,
};

/* Logical Pad 0..15 (Pad 1..16) -> physical U11 RGB LED index */
static const uint8_t EMP16_PAD_TO_RGB_IDX[16] = {
    RGB_LED_PAD1,  RGB_LED_PAD2,  RGB_LED_PAD3,  RGB_LED_PAD4,
    RGB_LED_PAD5,  RGB_LED_PAD6,  RGB_LED_PAD7,  RGB_LED_PAD8,
    RGB_LED_PAD9,  RGB_LED_PAD10, RGB_LED_PAD11, RGB_LED_PAD12,
    RGB_LED_PAD13, RGB_LED_PAD14, RGB_LED_PAD15, RGB_LED_PAD16,
};

/* Initialize UART5 (PC12 TX, PD2 RX @ 150,000 baud) and upload default RGB palette to U11 (CH552E). */
void led_rgb_init(void);

/* Upload a 64-entry standard RGB palette (0..63 per R,G,B channel; converted to GRB on wire). */
void led_rgb_upload_palette(const uint8_t palette_rgb6[EMP16_RGB_PALETTE_SIZE][3]);

/* Set a single addressable RGB LED (idx 0..24) to palette entry color_idx (0..63; 0 = off). */
void led_rgb_set(uint8_t idx, uint8_t color_idx);

/* Set a logical pad's RGB LED (pad 0..15 = Pad 1..16) to palette entry color_idx (0..63). */
void led_rgb_set_pad(uint8_t pad, uint8_t color_idx);

/* Turn off all 25 RGB LEDs. */
void led_rgb_clear_all(void);

#endif /* EMP16_LED_RGB_H */
