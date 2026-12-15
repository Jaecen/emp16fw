#ifndef EMP16_OLED_H
#define EMP16_OLED_H

#include <stdbool.h>
#include <stdint.h>

#define OLED_WIDTH  128U
#define OLED_HEIGHT 64U

/* Initialize 128x64 SSD1306 OLED over 4-wire SPI3 (PB3 SCK, PB5 MOSI, PB4 RES, PB6 CS, PB7 DC). */
void oled_init(void);

/* Clear local 1024-byte framebuffer. */
void oled_clear(void);

/* Set or clear a single pixel (x: 0..127, y: 0..63). */
void oled_pixel(uint8_t x, uint8_t y, bool on);

/* Draw a filled or outline rectangle. */
void oled_rect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool fill, bool on);

/* Draw ASCII string using 5x7 font at pixel column x, page (0..7). */
void oled_text(uint8_t x, uint8_t page, const char *str);

/* Draw ASCII string clipped strictly before pixel column max_x. */
void oled_text_clipped(uint8_t x, uint8_t page, const char *str, uint8_t max_x);

/* Push entire 1024-byte framebuffer to SSD1306 over SPI3. */
void oled_flush(void);

#endif /* EMP16_OLED_H */
