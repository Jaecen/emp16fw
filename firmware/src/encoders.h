#ifndef EMP16_ENCODERS_H
#define EMP16_ENCODERS_H

#include <stdint.h>

#define EMP16_NUM_ENCODERS 5U

/* Initialize all 5 quadrature rotary encoder inputs (external RC debounce). */
void encoders_init(void);

/* Poll all 5 encoders (call at 1 kHz). */
void encoders_poll_1ms(void);

/* Consume accumulated detent steps (-N..+N) for encoder idx (0..4). */
int8_t encoders_take_delta(uint8_t idx);

#endif /* EMP16_ENCODERS_H */
