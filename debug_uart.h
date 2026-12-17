/**
 * debug_uart.h
 *
 * 调试串口（UART0 / PA0-PA1 / ICDI 虚拟串口）。
 * 用于在 CCS Terminal 里打印 AT 交互过程、网络返回的原始时间和解析结果，
 * 满足评分标准中“能在 UART 中证明获取到的北京时间”的要求。
 */

#ifndef DEBUG_UART_H_
#define DEBUG_UART_H_

#include <stdint.h>

/* 初始化调试串口（编译期由 config.h 的 DBG_UART_OPTION 决定是否启用）。 */
void Debug_Init(uint32_t systemClockHz);

/* 输出一个以 '\0' 结尾的字符串（自动等待发送完成）。 */
void Debug_Write(const char *text);

/* 格式化输出，内部使用固定长度的静态缓冲区，不占用堆空间。 */
void Debug_Printf(const char *format, ...);

#endif /* DEBUG_UART_H_ */
