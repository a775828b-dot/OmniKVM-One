#ifndef __HW_CONFIG_H
#define __HW_CONFIG_H

#include "usb_type.h"

#define printf_usb(X...)

void Set_USBConfig(void);
void Enter_LowPowerMode(void);
void Leave_LowPowerMode(void);
void USB_Interrupts_Config(void);
void USB_Port_Set(FunctionalState NewState, FunctionalState Pin_In_IPU);

#endif /* __HW_CONFIG_H */
