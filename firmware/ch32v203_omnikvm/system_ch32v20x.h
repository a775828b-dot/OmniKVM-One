#ifndef __SYSTEM_CH32V20x_H
#define __SYSTEM_CH32V20x_H

#include <stdint.h>

extern uint32_t SystemCoreClock;

void SystemInit(void);
void SystemCoreClockUpdate(void);

#endif /* __SYSTEM_CH32V20x_H */
