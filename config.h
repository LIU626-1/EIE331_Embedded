/**
 * config.h
 *
 * 本工程的全局配置。
 *
 * 联网部分直接沿用 LAB4 的实现（esp_uart + esp_at + net_time），
 * 所以这里的宏定义和 LAB4 保持一致，那三个文件可以原样编译。
 */

#ifndef CONFIG_H_
#define CONFIG_H_

/*==============================================================================
 * 调试串口：UART0 (PA0 = U0RX, PA1 = U0TX)，接板载 ICDI 虚拟串口
 *   CCS 里开 Terminal，参数 115200-8-N-1，端口选 "ICDI" 那个。
 *============================================================================*/
#define DBG_UART_NONE               0
#define DBG_UART_UART0_PA01         1

#define DBG_UART_OPTION             DBG_UART_UART0_PA01
#define DBG_BAUD_RATE               115200U

/*==============================================================================
 * ESP8266 联网（LAB4 原样）
 *============================================================================*/
#define WIFI_SSID               "YOUR_WIFI_SSID"
#define WIFI_PASSWORD           "YOUR_WIFI_PASSWORD"

/* ESP 串口接在哪组引脚 */
#define ESP_UART_OPTION_UART1_PC45      1
#define ESP_UART_OPTION_UART1_PB01      2
#define ESP_UART_OPTION_UART0_PA01      3

#define ESP_UART_OPTION                 ESP_UART_OPTION_UART1_PC45
#define ESP_BAUD_RATE                   115200U

/* 各阶段超时 */
#define ESP_JOIN_TIMEOUT_MS             25000U  /* AT+CWJAP 连接热点 + DHCP */
#define ESP_TCP_TIMEOUT_MS              12000U  /* AT+CIPSTART 建链 + DNS    */
#define ESP_SEND_TIMEOUT_MS              5000U  /* AT+CIPSEND 发 HTTP 请求   */
#define ESP_RECV_TIMEOUT_MS              8000U  /* 等待 +IPD 响应数据        */

#endif /* CONFIG_H_ */
