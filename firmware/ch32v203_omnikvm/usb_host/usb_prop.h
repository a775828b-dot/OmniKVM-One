#ifndef __USB_PROP_H
#define __USB_PROP_H

#include "ch32v20x.h"

#define CDC_GET_LINE_CODING         0x21
#define CDC_SET_LINE_CODING         0x20
#define CDC_SET_LINE_CTLSTE         0x22
#define CDC_SEND_BREAK              0x23

#define USBD_GetConfiguration       NOP_Process
#define USBD_GetInterface           NOP_Process
#define USBD_SetInterface           NOP_Process
#define USBD_GetStatus              NOP_Process
#define USBD_SetEndPointFeature     NOP_Process

void USBD_init(void);
void USBD_Reset(void);
void USBD_SetConfiguration(void);
void USBD_SetDeviceAddress(void);
void USBD_SetDeviceFeature(void);
void USBD_ClearFeature(void);
void USBD_Status_In(void);
void USBD_Status_Out(void);
RESULT USBD_Data_Setup(uint8_t);
RESULT USBD_NoData_Setup(uint8_t);
RESULT USBD_Get_Interface_Setting(uint8_t Interface, uint8_t AlternateSetting);
uint8_t *USBD_GetDeviceDescriptor(uint16_t);
uint8_t *USBD_GetConfigDescriptor(uint16_t);
uint8_t *USBD_GetStringDescriptor(uint16_t);
uint8_t USBD_ENDPx_DataUp(uint8_t endp, uint8_t *pbuf, uint16_t len);

#endif /* __USB_PROP_H */
