/**
 * timer_tick.c
 *
 * Timer0A 工作在 32 位周期模式，重装值为 (系统时钟 / 1000 - 1)，
 * 即每 1 ms 产生一次超时中断，中断里把 s_milliSeconds 加一。
 */

#include "timer_tick.h"

#include <stdbool.h>
#include <stdint.h>

#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "driverlib/interrupt.h"
#include "driverlib/sysctl.h"
#include "driverlib/timer.h"

static volatile uint32_t s_milliSeconds = 0U;

/* Timer0A 中断服务函数：清标志后累加毫秒计数。 */
static void TimerTick_Handler(void)
{
    TimerIntClear(TIMER0_BASE, TIMER_TIMA_TIMEOUT);
    s_milliSeconds++;
}

void TimerTick_Init(uint32_t systemClockHz)
{
    uint32_t reload;

    /* 80 MHz / 1000 = 80000 个时钟周期 = 1 ms。 */
    reload = systemClockHz / 1000U;
    if(reload == 0U)
    {
        reload = 1U;
    }

    SysCtlPeripheralEnable(SYSCTL_PERIPH_TIMER0);
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_TIMER0))
    {
    }

    TimerDisable(TIMER0_BASE, TIMER_A);
    /* TIMER_CFG_PERIODIC 对应 32 位周期模式，重装值可以超过 16 位。 */
    TimerConfigure(TIMER0_BASE, TIMER_CFG_PERIODIC);
    TimerLoadSet(TIMER0_BASE, TIMER_A, reload - 1U);

    /* 把中断服务函数注册到 RAM 向量表（启动文件里所有向量都指向默认处理函数）。 */
    TimerIntRegister(TIMER0_BASE, TIMER_A, TimerTick_Handler);

    TimerIntClear(TIMER0_BASE, TIMER_TIMA_TIMEOUT);
    TimerIntEnable(TIMER0_BASE, TIMER_TIMA_TIMEOUT);
    IntEnable(INT_TIMER0A);
}

void TimerTick_Start(void)
{
    s_milliSeconds = 0U;
    IntMasterEnable();
    TimerEnable(TIMER0_BASE, TIMER_A);
}

uint32_t TimerTick_Millis(void)
{
    return s_milliSeconds;
}

bool TimerTick_Elapsed(uint32_t startMillis, uint32_t durationMs)
{
    return ((uint32_t)(s_milliSeconds - startMillis) >= durationMs);
}
