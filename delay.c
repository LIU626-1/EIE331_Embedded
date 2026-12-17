#include "delay.h"

#include <stdbool.h>

#include "driverlib/sysctl.h"

static uint32_t g_systemClockHz = 50000000U;

void Delay_Init(uint32_t systemClockHz)
{
    if(systemClockHz != 0U)
    {
        g_systemClockHz = systemClockHz;
    }
}

void Delay_Us(uint32_t microseconds)
{
    uint64_t loops;

    if(microseconds == 0U)
    {
        return;
    }

    /* SysCtlDelay consumes approximately three system-clock cycles per loop. */
    loops = ((uint64_t)g_systemClockHz * microseconds) / 3000000ULL;
    if(loops == 0ULL)
    {
        loops = 1ULL;
    }

    SysCtlDelay((uint32_t)loops);
}

void Delay_Ms(uint32_t milliseconds)
{
    while(milliseconds > 0U)
    {
        Delay_Us(1000U);
        milliseconds--;
    }
}
