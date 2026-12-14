#ifndef EMP16_ADC_MUX_H
#define EMP16_ADC_MUX_H

#include <stdbool.h>
#include <stdint.h>

#define EMP16_NUM_PADS   16U
#define EMP16_NUM_FADERS 4U

typedef enum {
    PAD_CURVE_LINEAR = 0,
    PAD_CURVE_SOFT   = 1,
    PAD_CURVE_HARD   = 2,
    PAD_CURVE_FIXED  = 3,
} pad_curve_t;

typedef struct {
    uint16_t threshold;     /* ADC delta above baseline to start strike scan (default ~120) */
    uint16_t max_adc;       /* ADC delta corresponding to velocity 127 (default ~2600) */
    uint8_t  curve;         /* pad_curve_t (0..3) */
    uint8_t  scan_ms;       /* Peak-hold window in ms before Note On (default 5) */
    uint8_t  mask_ms;       /* Retrigger lockout window in ms after release (default 25) */
    bool     full_level;    /* Override velocity to 127 */
} pad_dynamics_t;

typedef struct {
    uint8_t pad;            /* 0..15 (Pad 1..16) */
    bool    note_on;        /* true = Note On, false = Note Off */
    uint8_t velocity;       /* 1..127 for Note On, 0 for Note Off */
    uint16_t raw_peak;      /* Raw ADC delta peak */
} pad_event_t;

typedef struct {
    uint8_t fader;          /* 0..3 (Fader 1..4) */
    uint8_t value;          /* 0..127 */
} fader_event_t;

/* Initialize ADC2 + DMA1 CH8 + PB8/PB9 mux lines and calibrate idle pad baselines. */
void adc_mux_init(void);

/* Perform one full 4-mux-state scan of all 16 pads and 4 faders (call every ~1 ms). */
void adc_mux_poll_1ms(const pad_dynamics_t *dyn);

/* Pop pad strike/release events (returns false when queue is empty). */
bool adc_mux_pop_pad_event(pad_event_t *ev);

/* Pop fader change events (returns false when queue is empty). */
bool adc_mux_pop_fader_event(fader_event_t *ev);

/* Live state accessors (for OLED UI & diagnostics). */
uint16_t adc_mux_get_pad_raw(uint8_t pad);
bool     adc_mux_is_pad_pressed(uint8_t pad);
uint8_t  adc_mux_get_fader_value(uint8_t fader);

#endif /* EMP16_ADC_MUX_H */
