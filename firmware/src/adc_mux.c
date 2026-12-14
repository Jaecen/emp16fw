#include "adc_mux.h"
#include "board.h"

/* --------------------------------------------------------------------------
 * Confirmed EMP16 ADC2 + 74HC4052 Mux Hardware Map:
 *   Mux select lines : PB8, PB9 (4 states: 0=(0,0), 1=(0,1), 2=(1,0), 3=(1,1))
 *   ADC2 regular seq : [CH5(PC4), CH12(PC5), CH6(PC0), CH7(PC1), CH8(PC2), CH9(PC3)]
 *   DMA1 CH8         : circular/single transfer from ADC2->DAT into 6x uint16_t
 * -------------------------------------------------------------------------- */

/* [mux_state][dma_slot 0..3] -> logical pad index 0..15 (Pad 1..16) */
static const uint8_t s_mux_pad_map[4][4] = {
    /* Mux 0 (PB8=0, PB9=0): PC4=Pad7, PC5=Pad4, PC0=Pad15, PC1=Pad12 */
    { 6, 3, 14, 11 },
    /* Mux 1 (PB8=0, PB9=1): PC4=Pad6, PC5=Pad1, PC0=Pad14, PC1=Pad9 */
    { 5, 0, 13, 8 },
    /* Mux 2 (PB8=1, PB9=0): PC4=Pad5, PC5=Pad3, PC0=Pad13, PC1=Pad11 */
    { 4, 2, 12, 10 },
    /* Mux 3 (PB8=1, PB9=1): PC4=Pad8, PC5=Pad2, PC0=Pad16, PC1=Pad10 */
    { 7, 1, 15, 9 },
};

/* [mux_state] -> logical fader index 0..3 (Fader 1..4) on PC3 (DMA slot 5) */
static const uint8_t s_mux_fader_map[4] = { 3, 0, 2, 1 };

static volatile uint16_t s_dma_buf[6];

/* Pad state machine */
typedef enum {
    PAD_ST_IDLE = 0,
    PAD_ST_SCANNING,
    PAD_ST_ACTIVE,
    PAD_ST_MASKING,
} pad_state_t;

typedef struct {
    pad_state_t state;
    uint16_t    baseline;
    uint16_t    raw;
    uint16_t    peak;
    uint8_t     timer_ms;
} pad_tracker_t;

static pad_tracker_t s_pads[EMP16_NUM_PADS];

/* Fader smoothing state */
typedef struct {
    int32_t  ema_q8;     /* Q8 fixed-point smoothed 12-bit ADC */
    int16_t  last_adc;
    uint8_t  midi_val;
    bool     initialized;
} fader_tracker_t;

static fader_tracker_t s_faders[EMP16_NUM_FADERS];

/* Event ring buffers */
#define PAD_EV_CAP   32U
#define FADER_EV_CAP 16U

static pad_event_t s_pad_ev[PAD_EV_CAP];
static uint8_t s_pad_ev_head = 0, s_pad_ev_tail = 0;

static fader_event_t s_fader_ev[FADER_EV_CAP];
static uint8_t s_fader_ev_head = 0, s_fader_ev_tail = 0;

static void push_pad_ev(uint8_t pad, bool note_on, uint8_t vel, uint16_t peak)
{
    uint8_t next = (uint8_t)((s_pad_ev_head + 1U) & (PAD_EV_CAP - 1U));
    if (next != s_pad_ev_tail) {
        s_pad_ev[s_pad_ev_head].pad      = pad;
        s_pad_ev[s_pad_ev_head].note_on  = note_on;
        s_pad_ev[s_pad_ev_head].velocity = vel;
        s_pad_ev[s_pad_ev_head].raw_peak = peak;
        s_pad_ev_head = next;
    }
}

static void push_fader_ev(uint8_t fader, uint8_t val)
{
    uint8_t next = (uint8_t)((s_fader_ev_head + 1U) & (FADER_EV_CAP - 1U));
    if (next != s_fader_ev_tail) {
        s_fader_ev[s_fader_ev_head].fader = fader;
        s_fader_ev[s_fader_ev_head].value = val;
        s_fader_ev_head = next;
    }
}

static void set_mux_state(uint8_t m)
{
    /* State 0: PB8=0, PB9=0; State 1: PB8=0, PB9=1; State 2: PB8=1, PB9=0; State 3: PB8=1, PB9=1 */
    uint32_t pb8 = (m >> 1) & 1U;
    uint32_t pb9 = (m >> 0) & 1U;
    uint32_t set_bits = (pb8 ? (1UL << 8) : 0UL) | (pb9 ? (1UL << 9) : 0UL);
    uint32_t clr_bits = (pb8 ? 0UL : (1UL << 8)) | (pb9 ? 0UL : (1UL << 9));
    if (clr_bits) GPIOB->PBC  = clr_bits;
    if (set_bits) GPIOB->PBSC = set_bits;
}

static void adc2_sample_once(void)
{
    /* Clear DMA1 CH8 transfer-complete flag (bit 29 = TCIF8, or global bit 28) */
    DMA1->INTCLR = (0xFUL << 28);

    /* Re-arm DMA1 CH8 for 6 halfwords */
    DMA1_CH8->CHCFG &= ~1UL;
    DMA1_CH8->TXNUM  = 6U;
    DMA1_CH8->CHCFG |= 1UL;

    /* Trigger ADC2 regular sequence via software */
    ADC2->STS = 0;
    ADC2->CTRL2 |= ADC_CTRL2_SWSTRRCH;

    /* Wait for DMA1 CH8 transfer complete (~50 us at 9 MHz ADC clock) */
    uint32_t timeout = 50000U;
    while ((DMA1->INTSTS & (1UL << 29)) == 0U && --timeout > 0U) {
    }
    DMA1->INTCLR = (0xFUL << 28);
}

static uint8_t compute_velocity(uint16_t peak, const pad_dynamics_t *dyn)
{
    if (dyn->full_level || dyn->curve == PAD_CURVE_FIXED) {
        return 127U;
    }
    if (peak <= dyn->threshold) {
        return 1U;
    }
    uint32_t span = (dyn->max_adc > dyn->threshold) ? (uint32_t)(dyn->max_adc - dyn->threshold) : 1000UL;
    uint32_t norm = ((uint32_t)(peak - dyn->threshold) * 1024UL) / span;
    if (norm > 1024UL) {
        norm = 1024UL;
    }

    uint32_t shaped = norm;
    if (dyn->curve == PAD_CURVE_SOFT) {
        /* Concave curve: 2x - x^2 (easier to reach high velocities) */
        uint32_t inv = 1024UL - norm;
        shaped = 1024UL - ((inv * inv) >> 10);
    } else if (dyn->curve == PAD_CURVE_HARD) {
        /* Convex curve: x^2 (requires harder strikes for high velocities) */
        shaped = (norm * norm) >> 10;
    }

    uint32_t vel = 1UL + ((shaped * 126UL) / 1024UL);
    if (vel > 127UL) vel = 127UL;
    return (uint8_t)vel;
}

void adc_mux_init(void)
{
    /* Enable DMA1, ADC2, GPIOB, GPIOC clocks */
    RCC->AHBPCLKEN  |= RCC_AHBPCLKEN_DMA1EN | RCC_AHBPCLKEN_ADC2EN;
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPBEN | RCC_APB2PCLKEN_IOPCEN;

    /* ADC clock = HCLK / 16 = 9 MHz (matches stock RCC_CFG2 = 0x7) */
    RCC->CFG2 = (RCC->CFG2 & ~0x000003FFUL) | RCC_CFG2_ADCHPRES_DIV16;

    /* PB8, PB9 = mux select outputs */
    gpio_config_pin(GPIOB, 8, GPIO_CFG_OUT_PP_10M);
    gpio_config_pin(GPIOB, 9, GPIO_CFG_OUT_PP_10M);
    set_mux_state(0);

    /* PC0..PC5 = ANALOG inputs */
    for (uint8_t p = 0; p < 6U; p++) {
        gpio_config_pin(GPIOC, p, GPIO_CFG_ANALOG);
    }

    /* Configure DMA1 CH8: ADC2->DAT -> s_dma_buf[6], 16-bit, MINC */
    DMA1->CHMAPEN = 0;
    DMA1_CH8->CHCFG = 0;
    DMA1_CH8->PADDR = (uint32_t)&ADC2->DAT;
    DMA1_CH8->MADDR = (uint32_t)s_dma_buf;
    DMA1_CH8->TXNUM = 6U;
    /* PRIOLVL=HIGH (2<<12), MSIZE=16b (1<<10), PSIZE=16b (1<<8), MINC (1<<7) */
    DMA1_CH8->CHCFG = (2UL << 12) | (1UL << 10) | (1UL << 8) | (1UL << 7);

    /* Configure ADC2: 6-channel regular scan, SW trigger, DMA enabled */
    ADC2->CTRL1 = ADC_CTRL1_SCANMD;
    ADC2->CTRL2 = ADC_CTRL2_EXTRTRIG | (7UL << 17) | ADC_CTRL2_ENDMA;

    /* Sample time: 55.5 cycles (code 5) for all used channels (5, 6, 7, 8, 9, 12) */
    ADC2->SAMPT1 = (5UL << 6); /* CH12 */
    ADC2->SAMPT2 = (5UL << 15) | (5UL << 18) | (5UL << 21) | (5UL << 24) | (5UL << 27); /* CH5..CH9 */

    /* Regular sequence length = 6 (bits 23:20 = 5): [5, 12, 6, 7, 8, 9] */
    ADC2->RSEQ1 = (5UL << 20);
    ADC2->RSEQ2 = 0;
    ADC2->RSEQ3 = (5UL << 0) | (12UL << 5) | (6UL << 10)
                | (7UL << 15) | (8UL << 20) | (9UL << 25);

    /* Power on ADC2 and wait for RDY */
    ADC2->CTRL2 |= ADC_CTRL2_ON;
    delay_ms(2);
    uint32_t rdy_tmo = 100000U;
    while ((ADC2->CTRL3 & ADC_CTRL3_RDY) == 0U && --rdy_tmo > 0U) {
    }

    /* Run calibration if not yet calibrated */
    if (ADC2->CALFACT == 0U) {
        ADC2->CTRL2 |= ADC_CTRL2_ENCAL;
        uint32_t cal_tmo = 100000U;
        while ((ADC2->CTRL2 & ADC_CTRL2_ENCAL) != 0U && --cal_tmo > 0U) {
        }
    }

    /* Measure resting baseline for all 16 pads across 16 idle scans */
    uint32_t sum[EMP16_NUM_PADS] = { 0 };
    for (uint8_t iter = 0; iter < 16U; iter++) {
        for (uint8_t m = 0; m < 4U; m++) {
            set_mux_state(m);
            for (volatile int d = 0; d < 250; d++) { __NOP(); }
            adc2_sample_once();
            for (uint8_t s = 0; s < 4U; s++) {
                uint8_t pad = s_mux_pad_map[m][s];
                sum[pad] += s_dma_buf[s];
            }
        }
    }
    for (uint8_t p = 0; p < EMP16_NUM_PADS; p++) {
        s_pads[p].baseline = (uint16_t)(sum[p] >> 4);
        s_pads[p].state    = PAD_ST_IDLE;
    }
}

void adc_mux_poll_1ms(const pad_dynamics_t *dyn)
{
    uint16_t release_th = (uint16_t)((dyn->threshold * 2U) / 3U);
    if (release_th < 30U) {
        release_th = 30U;
    }

    for (uint8_t m = 0; m < 4U; m++) {
        set_mux_state(m);
        /* ~18 us settling for 74HC4052 + RC filters @ 144 MHz */
        for (volatile int d = 0; d < 260; d++) {
            __NOP();
        }
        adc2_sample_once();

        /* 1. Update 4 pads for this mux state */
        for (uint8_t s = 0; s < 4U; s++) {
            uint8_t pad = s_mux_pad_map[m][s];
            pad_tracker_t *pt = &s_pads[pad];
            uint16_t raw = s_dma_buf[s];
            pt->raw = raw;
            uint16_t delta = (raw > pt->baseline) ? (uint16_t)(raw - pt->baseline) : 0U;

            switch (pt->state) {
            case PAD_ST_IDLE:
                if (delta >= dyn->threshold) {
                    pt->state    = PAD_ST_SCANNING;
                    pt->peak     = delta;
                    pt->timer_ms = (dyn->scan_ms > 0U) ? dyn->scan_ms : 1U;
                }
                break;

            case PAD_ST_SCANNING:
                if (delta > pt->peak) {
                    pt->peak = delta;
                }
                if (pt->timer_ms > 0U) {
                    pt->timer_ms--;
                }
                if (pt->timer_ms == 0U) {
                    uint8_t vel = compute_velocity(pt->peak, dyn);
                    push_pad_ev(pad, true, vel, pt->peak);
                    pt->state = PAD_ST_ACTIVE;
                }
                break;

            case PAD_ST_ACTIVE:
                if (delta < release_th) {
                    push_pad_ev(pad, false, 0U, 0U);
                    pt->state    = PAD_ST_MASKING;
                    pt->timer_ms = dyn->mask_ms;
                }
                break;

            case PAD_ST_MASKING:
                if (pt->timer_ms > 0U) {
                    pt->timer_ms--;
                } else if (delta < release_th) {
                    pt->state = PAD_ST_IDLE;
                }
                break;
            }
        }

        /* 2. Update 1 fader for this mux state (PC3 = DMA slot 5) */
        uint8_t fidx = s_mux_fader_map[m];
        fader_tracker_t *ft = &s_faders[fidx];
        uint16_t raw_f = s_dma_buf[5];

        /* EMP16 faders are wired inverted (high ADC at bottom, low ADC at top) */
        int32_t inv_adc = 4095 - (int32_t)raw_f;
        if (inv_adc < 0) inv_adc = 0;

        if (!ft->initialized) {
            ft->ema_q8      = inv_adc << 8;
            ft->last_adc    = (int16_t)inv_adc;
            /* Mechanical travel deadzones: case stops faders slightly above electrical min */
            int32_t scaled  = ((inv_adc - 210) * 127) / (4010 - 210);
            if (scaled < 0) scaled = 0;
            if (scaled > 127) scaled = 127;
            ft->midi_val    = (uint8_t)scaled;
            ft->initialized = true;
        } else {
            /* EMA: alpha = 1/8 (fast response, smooth noise suppression) */
            ft->ema_q8 += ((inv_adc << 8) - ft->ema_q8) >> 3;
            int32_t smooth = ft->ema_q8 >> 8;

            /* Deadband hysteresis of ~24 ADC counts (~0.75 MIDI step) */
            int32_t diff = smooth - (int32_t)ft->last_adc;
            if (diff < 0) diff = -diff;
            if (diff >= 24) {
                ft->last_adc = (int16_t)smooth;
                int32_t scaled = ((smooth - 210) * 127) / (4010 - 210);
                if (scaled < 0) scaled = 0;
                if (scaled > 127) scaled = 127;
                if ((uint8_t)scaled != ft->midi_val) {
                    ft->midi_val = (uint8_t)scaled;
                    push_fader_ev(fidx, ft->midi_val);
                }
            }
        }
    }
}

bool adc_mux_pop_pad_event(pad_event_t *ev)
{
    if (s_pad_ev_head == s_pad_ev_tail) {
        return false;
    }
    *ev = s_pad_ev[s_pad_ev_tail];
    s_pad_ev_tail = (uint8_t)((s_pad_ev_tail + 1U) & (PAD_EV_CAP - 1U));
    return true;
}

bool adc_mux_pop_fader_event(fader_event_t *ev)
{
    if (s_fader_ev_head == s_fader_ev_tail) {
        return false;
    }
    *ev = s_fader_ev[s_fader_ev_tail];
    s_fader_ev_tail = (uint8_t)((s_fader_ev_tail + 1U) & (FADER_EV_CAP - 1U));
    return true;
}

uint16_t adc_mux_get_pad_raw(uint8_t pad)
{
    return (pad < EMP16_NUM_PADS) ? s_pads[pad].raw : 0U;
}

bool adc_mux_is_pad_pressed(uint8_t pad)
{
    return (pad < EMP16_NUM_PADS) && (s_pads[pad].state == PAD_ST_ACTIVE);
}

uint8_t adc_mux_get_fader_value(uint8_t fader)
{
    return (fader < EMP16_NUM_FADERS) ? s_faders[fader].midi_val : 0U;
}
