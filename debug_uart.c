/**
 * debug_uart.c
 *
 * UART0 (PA0=U0RX, PA1=U0TX)，115200-8-N-1，接到板载 ICDI 调试器的虚拟串口。
 */

#include "debug_uart.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

#include "config.h"

#if (DBG_UART_OPTION != DBG_UART_NONE)
#include "inc/hw_memmap.h"
#include "driverlib/gpio.h"
#include "driverlib/pin_map.h"
#include "driverlib/sysctl.h"
#include "driverlib/uart.h"
#endif

#if (DBG_UART_OPTION != DBG_UART_NONE)
/* 160 字节足够一整行调试信息，且不会撑爆 512 字节的系统栈。 */
static char s_dbgBuffer[160];
#endif

void Debug_Init(uint32_t systemClockHz)
{
#if (DBG_UART_OPTION != DBG_UART_NONE)
    SysCtlPeripheralEnable(SYSCTL_PERIPH_UART0);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOA);
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_UART0))
    {
    }
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOA))
    {
    }

    GPIOPinConfigure(GPIO_PA0_U0RX);
    GPIOPinConfigure(GPIO_PA1_U0TX);
    GPIOPinTypeUART(GPIO_PORTA_BASE, GPIO_PIN_0 | GPIO_PIN_1);

    UARTConfigSetExpClk(UART0_BASE, systemClockHz, DBG_BAUD_RATE,
                        UART_CONFIG_WLEN_8 |
                        UART_CONFIG_STOP_ONE |
                        UART_CONFIG_PAR_NONE);
    UARTFIFOEnable(UART0_BASE);
    UARTFIFOLevelSet(UART0_BASE, UART_FIFO_TX4_8, UART_FIFO_RX4_8);
#else
    (void)systemClockHz;
#endif
}

void Debug_Write(const char *text)
{
#if (DBG_UART_OPTION != DBG_UART_NONE)
    if(text == 0)
    {
        return;
    }

    while(*text != '\0')
    {
        /* UARTCharPut 会等待发送 FIFO 有空位，调试输出不需要非阻塞。 */
        UARTCharPut(UART0_BASE, (uint8_t)(*text));
        text++;
    }
#else
    (void)text;
#endif
}

void Debug_Printf(const char *format, ...)
{
#if (DBG_UART_OPTION != DBG_UART_NONE)
    va_list arguments;

    if(format == 0)
    {
        return;
    }

    va_start(arguments, format);
    (void)vsnprintf(s_dbgBuffer, sizeof(s_dbgBuffer), format, arguments);
    va_end(arguments);
    s_dbgBuffer[sizeof(s_dbgBuffer) - 1U] = '\0';

    Debug_Write(s_dbgBuffer);
#else
    (void)format;
#endif
}
