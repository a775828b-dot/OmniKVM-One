#include "usb_lib.h"
#include "usb_prop.h"
#include "usb_desc.h"
#include "usb_istr.h"
#include "hw_config.h"
#include "usb_pwr.h"

void USBWakeUp_IRQHandler(void) __attribute__((interrupt("machine")));
void USB_LP_CAN1_RX0_IRQHandler(void) __attribute__((interrupt("machine")));

void USBWakeUp_IRQHandler(void)
{
    EXTI_ClearITPendingBit(EXTI_Line18);
}

void USB_LP_CAN1_RX0_IRQHandler(void)
{
    USB_Istr();
}

void Set_USBConfig(void)
{
    RCC_ClocksTypeDef RCC_ClocksStatus = {0};
    RCC_GetClocksFreq(&RCC_ClocksStatus);
    if (RCC_ClocksStatus.SYSCLK_Frequency == 144000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div3);
    } else if (RCC_ClocksStatus.SYSCLK_Frequency == 96000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div2);
    } else if (RCC_ClocksStatus.SYSCLK_Frequency == 48000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div1);
    }
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USB, ENABLE);
}

void Enter_LowPowerMode(void)
{
    bDeviceState = SUSPENDED;
}

void Leave_LowPowerMode(void)
{
    DEVICE_INFO *pInfo = &Device_Info;
    if (pInfo->Current_Configuration != 0) {
        bDeviceState = CONFIGURED;
    } else {
        bDeviceState = ATTACHED;
    }
}

void USB_Interrupts_Config(void)
{
    NVIC_InitTypeDef NVIC_InitStructure;
    EXTI_InitTypeDef EXTI_InitStructure;

    EXTI_ClearITPendingBit(EXTI_Line18);
    EXTI_InitStructure.EXTI_Line = EXTI_Line18;
    EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
    EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising_Falling;
    EXTI_InitStructure.EXTI_LineCmd = ENABLE;
    EXTI_Init(&EXTI_InitStructure);

    NVIC_InitStructure.NVIC_IRQChannel = USB_LP_CAN1_RX0_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    NVIC_InitStructure.NVIC_IRQChannel = USBWakeUp_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
}

void USB_Port_Set(FunctionalState NewState, FunctionalState Pin_In_IPU)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    if (NewState) {
        _SetCNTR(_GetCNTR() & (~(1 << 1)));
        GPIOA->CFGHR &= 0xFFF00FFF;
        GPIOA->OUTDR &= ~(3 << 11);
        GPIOA->CFGHR |= 0x00044000; /* PA11/PA12 floating */
    } else {
        _SetCNTR(_GetCNTR() | (1 << 1));
        GPIOA->CFGHR &= 0xFFF00FFF;
        GPIOA->OUTDR &= ~(3 << 11);
        GPIOA->CFGHR |= 0x00033000; /* Pull low to force host re-enumeration */
    }

    if (Pin_In_IPU) {
        EXTEN->EXTEN_CTR |= EXTEN_USBD_PU_EN;
    } else {
        EXTEN->EXTEN_CTR &= ~EXTEN_USBD_PU_EN;
    }
}
