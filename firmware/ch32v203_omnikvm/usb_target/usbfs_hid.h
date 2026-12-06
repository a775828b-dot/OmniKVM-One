#ifndef __USBFS_HID_H
#define __USBFS_HID_H

#include <stdint.h>

void tgt_hid_init(void);
uint8_t tgt_hid_is_ready(void);
uint8_t tgt_hid_get_kb_leds(void);
uint8_t tgt_hid_send_keyboard(uint8_t mod, const uint8_t keys[6]);
uint8_t tgt_hid_send_mouse_abs(uint8_t buttons, uint16_t x, uint16_t y, int8_t wheel);

#endif /* __USBFS_HID_H */
