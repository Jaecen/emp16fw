#ifndef EMP16_CONFIG_H
#define EMP16_CONFIG_H

#include <stdbool.h>
#include <stdint.h>
#include "adc_mux.h"
#include "encoders.h"
#include "led_rgb.h"

#define EMP16_CFG_MAGIC     0x454D5031UL /* 'EMP1' */
#define EMP16_CFG_VERSION   1U
#define EMP16_NUM_BANKS     4U           /* Banks A, B, C, D */

typedef enum {
    PAD_MODE_NOTE     = 0,
    PAD_MODE_CC_MOM   = 1,
    PAD_MODE_CC_TOG   = 2,
} pad_mode_t;

typedef enum {
    ENC_MODE_ABS      = 0, /* 0..127 tracked internally */
    ENC_MODE_REL_2S   = 1, /* 1..63 (+), 127..65 (-) */
    ENC_MODE_REL_64   = 2, /* 65..127 (+), 63..1 (-) */
} enc_mode_t;

typedef struct {
    uint8_t channel;    /* 0..15 (MIDI ch 1..16) */
    uint8_t number;     /* Note or CC number (0..127) */
    uint8_t idle_color; /* Palette index when idle (0..63) */
    uint8_t hit_color;  /* Palette index when pressed (0..63) */
    uint8_t mode;       /* pad_mode_t */
} pad_cfg_t;

typedef struct {
    uint8_t channel;    /* 0..15 */
    uint8_t cc;         /* 0..127 */
    uint8_t min_val;    /* 0..127 */
    uint8_t max_val;    /* 0..127 */
} fader_cfg_t;

typedef struct {
    uint8_t channel;    /* 0..15 */
    uint8_t cc;         /* 0..127 */
    uint8_t mode;       /* enc_mode_t */
} enc_cfg_t;

typedef struct {
    uint32_t       magic;
    uint16_t       version;
    uint16_t       size;
    pad_dynamics_t pad_dyn;
    uint8_t        active_bank;      /* 0..3 (A..D) */
    uint8_t        external_leds;    /* 0 = local feedback, 1 = host-owned external LEDs */
    uint8_t        trs_midi_mirror;  /* 1 = mirror outgoing MIDI to TRS UART4 */
    uint8_t        ble_enabled;      /* 1 = U1 BLE MIDI module powered ON (PA15 LOW) */
    pad_cfg_t      pads[EMP16_NUM_BANKS][EMP16_NUM_PADS];
    fader_cfg_t    faders[EMP16_NUM_FADERS];
    enc_cfg_t      encoders[EMP16_NUM_ENCODERS];
    uint8_t        palette[EMP16_RGB_PALETTE_SIZE][3]; /* Standard RGB 0..63 */
    uint32_t       crc32;
} emp16_config_t;

extern emp16_config_t g_cfg;

/* Populate g_cfg with clean factory defaults. */
void config_set_defaults(void);

/* Load g_cfg from persistent Flash (0x0801E000), falling back to defaults if invalid. */
bool config_load(void);

/* Save g_cfg to persistent Flash (0x0801E000) with CRC-32 verification. */
bool config_save(void);

#endif /* EMP16_CONFIG_H */
