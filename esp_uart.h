/**
 * esp_uart.h
 *
 * ESP8266 与单片机之间的串口驱动（接收使用中断 + 环形缓冲区）。
 *
 * 为什么接收要用中断：
 *   AT 指令的应答是异步、不定长的（例如 +IPD,1234:...），
 *   如果在主循环里阻塞轮询，很容易漏掉字节；用 1 kB 环形缓冲区
 *   把所有收到的字节先存起来，上层再按行/按字节解析，稳定得多。
 */

#ifndef ESP_UART_H_
#define ESP_UART_H_

#include <stdbool.h>
#include <stdint.h>

/* 初始化串口（型号/引脚由 config.h 的 ESP_UART_OPTION 决定）。 */
void EspUart_Init(uint32_t systemClockHz);

/* 缓冲区里还有多少字节可读。 */
uint16_t EspUart_Available(void);

/* 读一个字节，没有数据时返回 false。 */
bool EspUart_ReadByte(uint8_t *value);

/* 清空接收缓冲区（丢掉模块启动时的乱码、上一次请求的残留）。 */
void EspUart_Flush(void);

/* 发送以 '\0' 结尾的字符串（AT 指令、HTTP 请求）。 */
void EspUart_Write(const char *text);

/* 发送指定长度的数据（HTTP 请求需要精确长度）。 */
void EspUart_WriteBytes(const char *data, uint16_t length);

#endif /* ESP_UART_H_ */
