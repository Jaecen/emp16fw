#include "encoders.h"
#include "board.h"

/* Confirmed 5 Quadrature Rotary Encoder Pins (ordered to match physical layout):
 *   0 (Knob 1, leftmost)  : PA6,  PA7
 *   1 (Knob 2)            : PA8,  PC8
 *   2 (Knob 3)            : PB13, PB12
 *   3 (Knob 4, rightmost) : PB15, PB14
 *   4 (Nav / Data knob)   : PC14, PC15
 */

typedef struct {
    GPIO_Module *port_a;
    uint8_t      pin_a;
    GPIO_Module *port_b;
    uint8_t      pin_b;
} enc_pins_t;

static const enc_pins_t s_enc_pins[EMP16_NUM_ENCODERS] = {
    { GPIOA,  6, GPIOA,  7 }, /* Knob 1 */
    { GPIOA,  8, GPIOC,  8 }, /* Knob 2 */
    { GPIOB, 13, GPIOB, 12 }, /* Knob 3 */
    { GPIOB, 15, GPIOB, 14 }, /* Knob 4 */
    { GPIOC, 14, GPIOC, 15 }, /* Nav encoder */
};

/* Standard Gray-code quadrature transition table indexed by (prev << 2) | cur */
static const int8_t s_qdec_lut[16] = {
     0, -1, +1,  0,
    +1,  0,  0, -1,
    -1,  0,  0, +1,
     0, +1, -1,  0,
};

static uint8_t s_prev_ab[EMP16_NUM_ENCODERS];
static int8_t  s_substep[EMP16_NUM_ENCODERS];
static int8_t  s_detents[EMP16_NUM_ENCODERS];

static inline uint8_t read_ab(uint8_t idx)
{
    const enc_pins_t *p = &s_enc_pins[idx];
    uint8_t a = (uint8_t)((p->port_a->PID >> p->pin_a) & 1U);
    uint8_t b = (uint8_t)((p->port_b->PID >> p->pin_b) & 1U);
    return (uint8_t)((a << 1) | b);
}

void encoders_init(void)
{
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN | RCC_APB2PCLKEN_IOPBEN | RCC_APB2PCLKEN_IOPCEN;

    for (uint8_t i = 0; i < EMP16_NUM_ENCODERS; i++) {
        gpio_config_pin(s_enc_pins[i].port_a, s_enc_pins[i].pin_a, GPIO_CFG_IN_FLOAT);
        gpio_config_pin(s_enc_pins[i].port_b, s_enc_pins[i].pin_b, GPIO_CFG_IN_FLOAT);
        s_prev_ab[i] = read_ab(i);
        s_substep[i] = 0;
        s_detents[i] = 0;
    }
}

void encoders_poll_1ms(void)
{
    for (uint8_t i = 0; i < EMP16_NUM_ENCODERS; i++) {
        uint8_t ab = read_ab(i);
        uint8_t prev = s_prev_ab[i];
        if (ab != prev) {
            int8_t step = s_qdec_lut[(prev << 2) | ab];
            s_prev_ab[i] = ab;
            s_substep[i] = (int8_t)(s_substep[i] + step);
            /* 4 quarter-steps per full mechanical detent (2 for half-detent encoders) */
            if (s_substep[i] >= 2) {
                if (s_detents[i] < 63) s_detents[i]++;
                s_substep[i] = 0;
            } else if (s_substep[i] <= -2) {
                if (s_detents[i] > -63) s_detents[i]--;
                s_substep[i] = 0;
            }
        }
    }
}

int8_t encoders_take_delta(uint8_t idx)
{
    if (idx >= EMP16_NUM_ENCODERS) {
        return 0;
    }
    int8_t d = s_detents[idx];
    s_detents[idx] = 0;
    return d;
}
