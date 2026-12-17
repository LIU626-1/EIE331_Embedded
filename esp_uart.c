/**
 * esp_uart.c
 *
 * 三个可选的引脚映射（见 config.h）：
 *   UART1 + PC4/PC5   (默认，推荐：不与 LCD、调试串口冲突)
 *   UART1 + PB0/PB1   (此时 LCD 片选自动改到 PB4，见 st7735.c)
 *   UART0 + PA0/PA1   (占用 ICDI 虚拟串口，调试输出自动关闭)
 */

#include "esp_uart.h"

#include <stdbool.h>
#include <stdint.h>

#include "config.h"

#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "driverlib/gpio.h"
#include "driverlib/interrupt.h"
#include "driverlib/pin_map.h"
#include "driverlib/sysctl.h"
#include "driverlib/uart.h"

/*------------------------------------------------------------------------------
 * 引脚 / 外设选择
 *----------------------------------------------------------------------------*/
#if (ESP_UART_OPTION == ESP_UART_OPTION_UART1_PC45)
#define ESP_UART_BASE       UART1_BASE
#define ESP_UART_INT        INT_UART1
#define ESP_UART_PERIPH     SYSCTL_PERIPH_UART1
#define ESP_GPIO_PERIPH     SYSCTL_PERIPH_GPIOC
#define ESP_GPIO_BASE       GPIO_PORTC_BASE
#define ESP_RX_PIN          GPIO_PIN_4
#define ESP_TX_PIN          GPIO_PIN_5
#define ESP_RX_CONFIG       GPIO_PC4_U1RX
#define ESP_TX_CONFIG       GPIO_PC5_U1TX

#elif (ESP_UART_OPTION == ESP_UART_OPTION_UART1_PB01)
#define ESP_UART_BASE       UART1_BASE
#define ESP_UART_INT        INT_UART1
#define ESP_UART_PERIPH     SYSCTL_PERIPH_UART1
#define ESP_GPIO_PERIPH     SYSCTL_PERIPH_GPIOB
#define ESP_GPIO_BASE       GPIO_PORTB_BASE
#define ESP_RX_PIN          GPIO_PIN_0
#define ESP_TX_PIN          GPIO_PIN_1
#define ESP_RX_CONFIG       GPIO_PB0_U1RX
#define ESP_TX_CONFIG       GPIO_PB1_U1TX

#elif (ESP_UART_OPTION == ESP_UART_OPTION_UART0_PA01)
#define ESP_UART_BASE       UART0_BASE
#define ESP_UART_INT        INT_UART0
#define ESP_UART_PERIPH     SYSCTL_PERIPH_UART0
#define ESP_GPIO_PERIPH     SYSCTL_PERIPH_GPIOA
#define ESP_GPIO_BASE       GPIO_PORTA_BASE
#define ESP_RX_PIN          GPIO_PIN_0
#define ESP_TX_PIN          GPIO_PIN_1
#define ESP_RX_CONFIG       GPIO_PA0_U0RX
#define ESP_TX_CONFIG       GPIO_PA1_U0TX

#else
#error "config.h 中的 ESP_UART_OPTION 取值非法"
#endif

/* 环形缓冲区大小必须是 2 的幂，用位与代替取模。 */
#define ESP_RX_BUFFER_SIZE  1024U
#define ESP_RX_BUFFER_MASK  (ESP_RX_BUFFER_SIZE - 1U)

static volatile uint8_t s_rxBuffer[ESP_RX_BUFFER_SIZE];
static volatile uint16_t s_rxHead = 0U;   /* 中断里写 */
static volatile uint16_t s_rxTail = 0U;   /* 主循环里读 */

/* 串口接收中断：把 FIFO 里的数据全部搬进环形缓冲区。 */
static void EspUart_Handler(void)
{
    uint32_t status;

    status = UARTIntStatus(ESP_UART_BASE, true);
    UARTIntClear(ESP_UART_BASE, status);

    while(UARTCharsAvail(ESP_UART_BASE))
    {
        int32_t value;
        uint16_t next;

        value = UARTCharGetNonBlocking(ESP_UART_BASE);
        if(value < 0)
        {
            break;
        }

        next = (uint16_t)((s_rxHead + 1U) & ESP_RX_BUFFER_MASK);
        if(next != s_rxTail)     /* 缓冲区满时丢弃新数据，避免覆盖未读数据 */
        {
            s_rxBuffer[s_rxHead] = (uint8_t)value;
            s_rxHead = next;
        }
    }
}

void EspUart_Init(uint32_t systemClockHz)
{
    SysCtlPeripheralEnable(ESP_UART_PERIPH);
    SysCtlPeripheralEnable(ESP_GPIO_PERIPH);
    while(!SysCtlPeripheralReady(ESP_UART_PERIPH))
    {
    }
    while(!SysCtlPeripheralReady(ESP_GPIO_PERIPH))
    {
    }

    /* 先把引脚复用成 UART 功能，再配置波特率。 */
    GPIOPinConfigure(ESP_RX_CONFIG);
    GPIOPinConfigure(ESP_TX_CONFIG);
    GPIOPinTypeUART(ESP_GPIO_BASE, ESP_RX_PIN | ESP_TX_PIN);

    UARTConfigSetExpClk(ESP_UART_BASE, systemClockHz, ESP_BAUD_RATE,
                        UART_CONFIG_WLEN_8 |
                        UART_CONFIG_STOP_ONE |
                        UART_CONFIG_PAR_NONE);

    /* FIFO 打开，接收中断在 4/8 满或者超时时触发。 */
    UARTFIFOEnable(ESP_UART_BASE);
    UARTFIFOLevelSet(ESP_UART_BASE, UART_FIFO_TX4_8, UART_FIFO_RX4_8);

    UARTIntRegister(ESP_UART_BASE, EspUart_Handler);
    UARTIntClear(ESP_UART_BASE, UART_INT_RX | UART_INT_RT);
    UARTIntEnable(ESP_UART_BASE, UART_INT_RX | UART_INT_RT);
    IntEnable(ESP_UART_INT);

    s_rxHead = 0U;
    s_rxTail = 0U;
}

uint16_t EspUart_Available(void)
{
    return (uint16_t)((s_rxHead - s_rxTail) & ESP_RX_BUFFER_MASK);
}

bool EspUart_ReadByte(uint8_t *value)
{
    if(value == 0)
    {
        return false;
    }

    if(s_rxHead == s_rxTail)
    {
        return false;
    }

    *value = s_rxBuffer[s_rxTail];
    s_rxTail = (uint16_t)((s_rxTail + 1U) & ESP_RX_BUFFER_MASK);
    return true;
}

void EspUart_Flush(void)
{
    s_rxTail = s_rxHead;
}

void EspUart_Write(const char *text)
{
    if(text == 0)
    {
        return;
    }

    while(*text != '\0')
    {
        /* 阻塞发送：AT 指令很短，而且必须保证顺序。 */
        UARTCharPut(ESP_UART_BASE, (uint8_t)(*text));
        text++;
    }
}

void EspUart_WriteBytes(const char *data, uint16_t length)
{
    uint16_t index;

    if(data == 0)
    {
        return;
    }

    for(index = 0U; index < length; index++)
    {
        UARTCharPut(ESP_UART_BASE, (uint8_t)data[index]);
    }
}
