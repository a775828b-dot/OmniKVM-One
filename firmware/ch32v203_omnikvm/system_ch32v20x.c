/*
 * OmniKVM-One Rev 4.0 — CH32V203C8T6 System Clock Configuration
 *
 * Board Hardware:
 *   External HSE Crystal Y_MCU = 24.000 MHz (OSC_IN Pin 5 / OSC_OUT Pin 6)
 *
 * Clock Tree:
 *   HSE = 24.000 MHz
 *   PLL input = HSE / 2 = 12.000 MHz (RCC_PLLXTPRE_HSE_Div2)
 *   PLL output = 12.000 MHz * 8 = 96.000 MHz (RCC_PLLMULL8)
 *   SYSCLK = HCLK = PCLK2 = 96.000 MHz
 *   PCLK1 = 48.000 MHz (HCLK / 2)
 *   USBCLK = PLL / 2 = 48.000 MHz (exact for BOTH USBD and USBFS!)
 *
 * Fallback:
 *   If HSE ever fails to start, falls back to HSI (8 MHz) * 12 = 96 MHz.
 */
#include "ch32v20x.h"

uint32_t SystemCoreClock = 96000000U;
volatile uint8_t g_clock_source_hse = 0;

__I uint8_t AHBPrescTable[16] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 6, 7, 8, 9};

static void SetSysClockTo96_HSI(void)
{
    EXTEN->EXTEN_CTR |= EXTEN_PLL_HSI_PRE;

    RCC->CFGR0 |= (uint32_t)RCC_HPRE_DIV1;
    RCC->CFGR0 |= (uint32_t)RCC_PPRE2_DIV1;
    RCC->CFGR0 |= (uint32_t)RCC_PPRE1_DIV2;

    /* HSI (8 MHz, undivided via EXTEN_PLL_HSI_PRE) * 12 = 96 MHz */
    RCC->CFGR0 &= (uint32_t)~(RCC_PLLSRC | RCC_PLLXTPRE | RCC_PLLMULL);
    RCC->CFGR0 |= (uint32_t)(RCC_PLLSRC_HSI_Div2 | RCC_PLLMULL12);

    RCC->CTLR |= RCC_PLLON;
    while ((RCC->CTLR & RCC_PLLRDY) == 0) { }

    RCC->CFGR0 &= (uint32_t)~(RCC_SW);
    RCC->CFGR0 |= (uint32_t)RCC_SW_PLL;
    while ((RCC->CFGR0 & (uint32_t)RCC_SWS) != (uint32_t)0x08) { }

    SystemCoreClock = 96000000U;
    g_clock_source_hse = 0;
}

static void SetSysClockTo96_HSE24(void)
{
    __IO uint32_t StartUpCounter = 0;
    __IO uint32_t HSEStatus = 0;

    RCC->CTLR |= (uint32_t)RCC_HSEON;

    do {
        HSEStatus = RCC->CTLR & RCC_HSERDY;
        StartUpCounter++;
    } while ((HSEStatus == 0) && (StartUpCounter != 0x8000U));

    if ((RCC->CTLR & RCC_HSERDY) != RESET) {
        RCC->CFGR0 |= (uint32_t)RCC_HPRE_DIV1;
        RCC->CFGR0 |= (uint32_t)RCC_PPRE2_DIV1;
        RCC->CFGR0 |= (uint32_t)RCC_PPRE1_DIV2;

        /* 24 MHz HSE / 2 = 12 MHz -> * 8 = 96.000 MHz exact */
        RCC->CFGR0 &= (uint32_t)~(RCC_PLLSRC | RCC_PLLXTPRE | RCC_PLLMULL);
        RCC->CFGR0 |= (uint32_t)(RCC_PLLSRC_HSE | RCC_PLLXTPRE_HSE_Div2 | RCC_PLLMULL8);

        RCC->CTLR |= RCC_PLLON;
        while ((RCC->CTLR & RCC_PLLRDY) == 0) { }

        RCC->CFGR0 &= (uint32_t)~(RCC_SW);
        RCC->CFGR0 |= (uint32_t)RCC_SW_PLL;
        while ((RCC->CFGR0 & (uint32_t)RCC_SWS) != (uint32_t)0x08) { }

        SystemCoreClock = 96000000U;
        g_clock_source_hse = 1;
    } else {
        RCC->CTLR &= ~(uint32_t)RCC_HSEON;
        SetSysClockTo96_HSI();
    }
}

void SystemInit(void)
{
    RCC->CTLR |= (uint32_t)0x00000001;
    RCC->CFGR0 &= (uint32_t)0xF0FF0000;
    RCC->CTLR &= (uint32_t)0xFEF6FFFF;
    RCC->CTLR &= (uint32_t)0xFFFBFFFF;
    RCC->CFGR0 &= (uint32_t)0xFF00FFFF;
    RCC->INTR = 0x009F0000;

    SetSysClockTo96_HSE24();
}

void SystemCoreClockUpdate(void)
{
    uint32_t tmp = 0, pllmull = 0, pllsource = 0;

    tmp = RCC->CFGR0 & RCC_SWS;

    switch (tmp) {
        case 0x00:
            SystemCoreClock = HSI_VALUE;
            break;
        case 0x04:
            SystemCoreClock = HSE_VALUE;
            break;
        case 0x08:
            pllmull = RCC->CFGR0 & RCC_PLLMULL;
            pllsource = RCC->CFGR0 & RCC_PLLSRC;
            pllmull = (pllmull >> 18) + 2;
            if (pllmull == 17) pllmull = 18;

            if (pllsource == 0x00) {
                if (EXTEN->EXTEN_CTR & EXTEN_PLL_HSI_PRE) {
                    SystemCoreClock = HSI_VALUE * pllmull;
                } else {
                    SystemCoreClock = (HSI_VALUE >> 1) * pllmull;
                }
            } else {
                if ((RCC->CFGR0 & RCC_PLLXTPRE) != (uint32_t)RESET) {
                    SystemCoreClock = (HSE_VALUE >> 1) * pllmull;
                } else {
                    SystemCoreClock = HSE_VALUE * pllmull;
                }
            }
            break;
        default:
            SystemCoreClock = HSI_VALUE;
            break;
    }

    tmp = AHBPrescTable[((RCC->CFGR0 & RCC_HPRE) >> 4)];
    SystemCoreClock >>= tmp;
}
