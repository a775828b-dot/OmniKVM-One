#ifndef __CH32V20x_IT_H
#define __CH32V20x_IT_H

#include "ch32v20x.h"

extern volatile uint32_t g_ms_ticks;

uint32_t millis(void);
void board_delay_ms(uint32_t ms);

#endif /* __CH32V20x_IT_H */
