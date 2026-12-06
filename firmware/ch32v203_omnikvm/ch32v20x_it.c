#include "ch32v20x_it.h"
#include <stddef.h>

volatile uint32_t g_ms_ticks = 0;

void NMI_Handler(void) __attribute__((interrupt("machine")));
void HardFault_Handler(void) __attribute__((interrupt("machine")));
void TIM2_IRQHandler(void) __attribute__((interrupt("machine")));

void NMI_Handler(void)
{
    while (1) { }
}

void HardFault_Handler(void)
{
    NVIC_SystemReset();
    while (1) { }
}

void TIM2_IRQHandler(void)
{
    if (TIM2->INTFR & TIM_IT_Update) {
        TIM2->INTFR = (uint16_t)~TIM_IT_Update;
        g_ms_ticks++;
    }
}

uint32_t millis(void)
{
    return g_ms_ticks;
}

void board_delay_ms(uint32_t ms)
{
    uint32_t start = g_ms_ticks;
    while ((uint32_t)(g_ms_ticks - start) < ms) {
        __NOP();
    }
}

/* Safe no-op _write so accidental printf never stalls waiting on uninit UART */
__attribute__((used))
int _write(int fd, char *buf, int size)
{
    (void)fd;
    (void)buf;
    return size;
}

/* Safe _sbrk stub matching Link.ld */
__attribute__((used))
void *_sbrk(ptrdiff_t incr)
{
    extern char _end[];
    extern char _heap_end[];
    static char *curbrk = _end;

    if ((curbrk + incr < _end) || (curbrk + incr > _heap_end)) {
        return (void *)-1;
    }
    curbrk += incr;
    return curbrk - incr;
}
