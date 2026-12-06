#ifndef __CDC_SERIAL_H
#define __CDC_SERIAL_H

#include <stdint.h>
#include <stddef.h>

void cdc_init(void);
void cdc_on_usb_reset(void);
uint8_t cdc_is_ready(void);
uint16_t cdc_rx_available(void);
int cdc_rx_getc(void);
void cdc_poll_rx_resume(void);
void cdc_write(const uint8_t *data, uint16_t len);
void cdc_write_str(const char *s);

#endif /* __CDC_SERIAL_H */
