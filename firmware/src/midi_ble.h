#ifndef EMP16_MIDI_BLE_H
#define EMP16_MIDI_BLE_H

#include <stdbool.h>
#include <stdint.h>

/* Initialize PA15 (active-low U1 BLE power gate) and USART1 (PA9 TX, PA10 RX @ 31,250 baud). */
void midi_ble_init(bool start_enabled);

/* Power U1 BLE module ON or OFF via PA15 and enable/disable USART1. */
void midi_ble_set_enabled(bool enable);

/* Return true if BLE module is currently powered ON. */
bool midi_ble_is_enabled(void);

/* Non-blocking enqueue of a 3-byte Channel Voice MIDI message to BLE UART TX. */
void midi_ble_send_msg3(uint8_t status, uint8_t d1, uint8_t d2);

/* Non-blocking enqueue of a complete SysEx message (F0 ... F7) to BLE UART TX. */
void midi_ble_send_sysex(const uint8_t *data, uint16_t len);

/* Pop a parsed 4-byte USB-MIDI-formatted Event Packet received from BLE UART RX. */
bool midi_ble_read_packet(uint8_t pkt[4]);

#endif /* EMP16_MIDI_BLE_H */
