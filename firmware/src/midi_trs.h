#ifndef EMP16_MIDI_TRS_H
#define EMP16_MIDI_TRS_H

#include <stdint.h>

/* Initialize UART4 (PC10 TX, PC11 RX @ 31,250 baud) for TRS MIDI Out/In. */
void midi_trs_init(void);

/* Transmit a 3-byte Channel Voice MIDI message on TRS MIDI Out. */
void midi_trs_send_msg3(uint8_t status, uint8_t d1, uint8_t d2);

#endif /* EMP16_MIDI_TRS_H */
