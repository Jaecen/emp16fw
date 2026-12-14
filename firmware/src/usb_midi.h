#ifndef EMP16_USB_MIDI_H
#define EMP16_USB_MIDI_H

#include <stdbool.h>
#include <stdint.h>

/* Initialize U6 USB 2.0 FS peripheral as a class-compliant USB-MIDI device. */
void usb_midi_init(void);

/* True once the host has sent SET_CONFIGURATION(1). */
bool usb_midi_configured(void);

/* Pop a received 4-byte USB-MIDI Event Packet (Host -> Device). Returns false if empty. */
bool usb_midi_read_packet(uint8_t pkt[4]);

/* Queue a 4-byte USB-MIDI Event Packet (Device -> Host). Returns false if not configured or full. */
bool usb_midi_send_packet(const uint8_t pkt[4]);

/* Convenience helper for 3-byte Channel Voice MIDI messages (e.g. Note On/Off, CC). */
bool usb_midi_send_msg3(uint8_t status, uint8_t d1, uint8_t d2);

/* Transmit a complete SysEx message (must start with 0xF0 and end with 0xF7). */
bool usb_midi_send_sysex(const uint8_t *data, uint16_t len);

#endif /* EMP16_USB_MIDI_H */
