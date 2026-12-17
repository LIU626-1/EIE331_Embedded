/**
 * esp_at.h
 *
 * ESP8266 AT 指令封装（TCP 客户端）。
 *
 * 指令流程（与讲义中的例程一致）：
 *   AT                检查模块是否在线
 *   ATE0              关闭回显
 *   AT+CWMODE=1       Station 模式
 *   AT+CIPMUX=0       单连接
 *   AT+CWJAP="ssid","pwd"            连接热点
 *   AT+CIPSTART="TCP","host",80      建立 TCP 连接
 *   AT+CIPSEND=<len>  -> 收到 '>'    发送 HTTP 请求
 *   +IPD,<len>:<data>                接收 TCP 数据
 *   AT+CIPCLOSE                      关闭连接
 *
 * 所有等待函数都带超时和"喂表盘"回调，避免网络慢时秒针停住。
 */

#ifndef ESP_AT_H_
#define ESP_AT_H_

#include <stdbool.h>
#include <stdint.h>

#include "ui_pump.h"

/* 初始化（含模块复位检测、关闭回显、Station 模式）。 */
void Esp_Init(uint32_t systemClockHz, Ui_PumpFn pump);

/* 确认已连上热点并拿到 IP；未连接时自动执行 AT+CWJAP。 */
bool Esp_EnsureWifi(Ui_PumpFn pump);

/* 建立 TCP 连接（host 可以是域名，由模块做 DNS 解析）。 */
bool Esp_TcpOpen(const char *host, uint16_t port, Ui_PumpFn pump);

/* 发送一段数据：AT+CIPSEND 指定长度 -> 等 '>' -> 发数据 -> 等 "SEND OK"。 */
bool Esp_TcpSend(const char *data, uint16_t length, Ui_PumpFn pump);

/*
 * 接收 TCP 数据：自动跳过 "+IPD,<len>:" 头部，把净荷拷贝到 buffer。
 * 返回实际拷贝的字节数（0 表示超时没有任何数据）。
 */
int32_t Esp_TcpReceive(char *buffer, uint16_t maxLength,
                       uint32_t timeoutMs, Ui_PumpFn pump);

/* 关闭 TCP 连接。 */
void Esp_TcpClose(Ui_PumpFn pump);

#endif /* ESP_AT_H_ */
