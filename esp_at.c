/**
 * esp_at.c
 *
 * 实现思路：
 *   1) 一行一行地读模块应答（AT 的应答基本都是文本行）；
 *   2) 每个等待都有超时，超时后返回 0，模块报错返回 -1；
 *   3) 等待过程中每 5 ms 调用一次 pump，把表盘刷新"塞"进去，
 *      这样一次十几秒的取时过程里秒针仍然正常走。
 */

#include "esp_at.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "debug_uart.h"
#include "delay.h"
#include "esp_uart.h"
#include "timer_tick.h"

/* 一行应答的最大长度，超长部分丢弃（正常 AT 应答都很短）。 */
#define ESP_LINE_MAX          128U
/* 喂表盘的最小间隔，避免刷新过频影响 UART 接收。 */
#define ESP_PUMP_INTERVAL_MS  5U
/* +IPD 单包长度上限，防御异常数据。 */
#define ESP_IPD_MAX_LENGTH    8192UL

static char s_line[ESP_LINE_MAX];
static uint32_t s_lastPumpMillis = 0U;

/*------------------------------------------------------------------------------
 * 内部辅助函数
 *----------------------------------------------------------------------------*/

/* 到了刷新时间就调用一次 pump（由 main.c 提供的表盘刷新回调）。 */
static void Esp_PumpIfDue(Ui_PumpFn pump)
{
    uint32_t now;

    if(pump == 0)
    {
        return;
    }

    now = TimerTick_Millis();
    if((uint32_t)(now - s_lastPumpMillis) >= ESP_PUMP_INTERVAL_MS)
    {
        s_lastPumpMillis = now;
        pump();
    }
}

/* 发送一条 AT 指令（指令串自带 "\r\n"），并在调试串口打印。 */
static void Esp_WriteCommand(const char *command)
{
    Debug_Printf("AT > %s", command);
    EspUart_Write(command);
}

/*
 * 读一行应答（以 '\n' 结尾，"回车符"丢弃）。
 * 返回 true = 读到完整一行；false = 超时（s_line 中可能有半行内容）。
 */
static bool Esp_ReadLine(uint32_t timeoutMs, Ui_PumpFn pump)
{
    uint32_t startMillis;
    uint16_t index = 0U;

    s_line[0] = '\0';
    startMillis = TimerTick_Millis();

    while(!TimerTick_Elapsed(startMillis, timeoutMs))
    {
        uint8_t value;

        if(EspUart_ReadByte(&value))
        {
            if(value == (uint8_t)'\r')
            {
                continue;
            }
            if(value == (uint8_t)'\n')
            {
                s_line[index] = '\0';
                return true;
            }
            if(index < (ESP_LINE_MAX - 1U))
            {
                s_line[index] = (char)value;
                index++;
            }
            continue;
        }

        Esp_PumpIfDue(pump);
    }

    s_line[index] = '\0';
    return false;
}

/*
 * 等待包含 expect 的一行。
 * 返回 1 = 命中；0 = 超时；-1 = 模块返回 ERROR/FAIL/busy 等错误。
 */
static int32_t Esp_WaitToken(const char *expect, uint32_t timeoutMs,
                             Ui_PumpFn pump)
{
    uint32_t startMillis = TimerTick_Millis();

    while(!TimerTick_Elapsed(startMillis, timeoutMs))
    {
        uint32_t remaining;

        remaining = timeoutMs - (uint32_t)(TimerTick_Millis() - startMillis);
        if(remaining == 0U)
        {
            remaining = 1U;
        }

        if(!Esp_ReadLine(remaining, pump))
        {
            continue;
        }

        Debug_Printf("AT < %s\r\n", s_line);

        if(strstr(s_line, expect) != 0)
        {
            return 1;
        }

        if((strstr(s_line, "ERROR") != 0) ||
           (strstr(s_line, "FAIL") != 0) ||
           (strstr(s_line, "busy") != 0) ||
           (strstr(s_line, "link is not valid") != 0))
        {
            return -1;
        }
    }

    return 0;
}

/* 发送一条指令并等待 "OK"。 */
static bool Esp_CommandOk(const char *command, uint32_t timeoutMs,
                          Ui_PumpFn pump)
{
    Esp_WriteCommand(command);
    return (Esp_WaitToken("OK", timeoutMs, pump) == 1);
}

/*
 * 等待 '>' 发送提示符。
 * 注意：'AT+CIPSEND' 回显的 '>' 后面没有回车换行，所以不能用读行的方式。
 */
static bool Esp_WaitPrompt(uint32_t timeoutMs, Ui_PumpFn pump)
{
    uint32_t startMillis = TimerTick_Millis();

    while(!TimerTick_Elapsed(startMillis, timeoutMs))
    {
        uint8_t value;

        if(EspUart_ReadByte(&value))
        {
            if(value == (uint8_t)'>')
            {
                return true;
            }
            continue;
        }

        Esp_PumpIfDue(pump);
    }

    return false;
}

/* 查询 AT+CIPSTATUS：STATUS:2 表示已经拿到 IP，可以直接建链。 */
static bool Esp_QueryReady(Ui_PumpFn pump)
{
    uint32_t startMillis;
    bool ready = false;

    Esp_WriteCommand("AT+CIPSTATUS\r\n");
    startMillis = TimerTick_Millis();

    while(!TimerTick_Elapsed(startMillis, 2000U))
    {
        uint32_t remaining;

        remaining = 2000U - (uint32_t)(TimerTick_Millis() - startMillis);
        if(remaining == 0U)
        {
            remaining = 1U;
        }

        if(!Esp_ReadLine(remaining, pump))
        {
            continue;
        }

        Debug_Printf("AT < %s\r\n", s_line);

        if(strstr(s_line, "STATUS:") != 0)
        {
            /* STATUS:2 -> ESP 已连上路由器并取得 IP */
            const char *cursor = strstr(s_line, "STATUS:") + 7;
            while((*cursor == ' ') || (*cursor == '\t'))
            {
                cursor++;
            }
            if((*cursor == '2') || (*cursor == '3') || (*cursor == '4'))
            {
                /*
                 * STATUS:
                 *   2 = 已连接、已拿到 IP
                 *   3 = 已连接、正在传输
                 *   4 = 已断开但仍在尝试重连
                 * 这几种都说明 Wi-Fi 这一层是通的，可以继续建 TCP。
                 * 只认 2 的话，模块已经从 2 走到 3 时会被误判成"没连上"，
                 * 进而对着一个已连接的模块再发一次 CWJAP，必然失败。
                 */
                ready = true;
            }
        }

        if(strstr(s_line, "OK") != 0)
        {
            break;
        }
    }

    return ready;
}

/*------------------------------------------------------------------------------
 * 对外接口
 *----------------------------------------------------------------------------*/

void Esp_Init(uint32_t systemClockHz, Ui_PumpFn pump)
{
    EspUart_Init(systemClockHz);

    /* 等模块上电完成（ESP 上电会先输出一段乱码和 "ready"）。 */
    Delay_Ms(300U);
    EspUart_Flush();

    if(!Esp_CommandOk("AT\r\n", 2000U, pump))
    {
        Debug_Write("[ESP] no answer to AT, try AT+RST\r\n");
        Esp_WriteCommand("AT+RST\r\n");
        (void)Esp_WaitToken("ready", 8000U, pump);
        Delay_Ms(1500U);
        EspUart_Flush();
        (void)Esp_CommandOk("AT\r\n", 2000U, pump);
    }

    /* 关闭回显：否则每条指令都会原样回送，干扰应答解析。 */
    (void)Esp_CommandOk("ATE0\r\n", 1000U, pump);
    /* Station 模式：让模块去连手机热点，而不是自己当热点。 */
    (void)Esp_CommandOk("AT+CWMODE=1\r\n", 1000U, pump);
    /* 单连接模式：后面即可用 AT+CIPSTART="TCP","host",port 的简化写法。 */
    (void)Esp_CommandOk("AT+CIPMUX=0\r\n", 1000U, pump);
}

bool Esp_EnsureWifi(Ui_PumpFn pump)
{
    /* 96 字节放不下 32 字符 SSID + 64 字符密码，这里留足空间。 */
    char command[160];

    if(Esp_QueryReady(pump))
    {
        Debug_Write("[WiFi] already connected\r\n");
        return true;
    }

    /* 残留的 TCP 连接会让 CWJAP 失败，先关掉。 */
    (void)Esp_CommandOk("AT+CIPCLOSE\r\n", 1000U, pump);
    Delay_Ms(200U);
    EspUart_Flush();

    Debug_Printf("[WiFi] joining SSID \"%s\" ...\r\n", WIFI_SSID);
    (void)snprintf(command, sizeof(command),
                   "AT+CWJAP=\"%s\",\"%s\"\r\n", WIFI_SSID, WIFI_PASSWORD);
    Esp_WriteCommand(command);

    /* 成功：WIFI CONNECTED / WIFI GOT IP / OK；失败：FAIL 或 ERROR。 */
    if(Esp_WaitToken("OK", ESP_JOIN_TIMEOUT_MS, pump) != 1)
    {
        /*
         * CWJAP 失败不代表真的没网：
         * 模块可能本来就连着热点（存过密码，上电自动重连），
         * 这时再发 CWJAP 会回 "busy p..." 或 ERROR。
         * 所以失败后重新查一次状态，连上了就继续。
         */
        if(Esp_QueryReady(pump))
        {
            Debug_Write("[WiFi] CWJAP failed but already connected\r\n");
            return true;
        }

        Debug_Write("[WiFi] join failed: check SSID/password and 2.4GHz\r\n");
        return false;
    }

    /* 再确认一次真的拿到了 IP。 */
    if(!Esp_QueryReady(pump))
    {
        Debug_Write("[WiFi] no IP address\r\n");
        return false;
    }

    Debug_Write("[WiFi] connected, got IP\r\n");
    return true;
}

bool Esp_TcpOpen(const char *host, uint16_t port, Ui_PumpFn pump)
{
    char command[96];

    if((host == 0) || (port == 0U))
    {
        return false;
    }

    (void)snprintf(command, sizeof(command),
                   "AT+CIPSTART=\"TCP\",\"%s\",%u\r\n", host,
                   (unsigned int)port);

    /*
     * 先清掉可能残留的连接。
     * 模块上电会自动重连热点，上一次会话遗留的 TCP 连接会让 CIPSTART
     * 直接回 "ALREADY CONNECT"，后面就再也建不起来。
     */
    (void)Esp_CommandOk("AT+CIPCLOSE\r\n", 500U, pump);
    Delay_Ms(100U);
    EspUart_Flush();

    Esp_WriteCommand(command);

    /* 正常应答：CONNECT 然后 OK；域名解析可能要几秒。 */
    if(Esp_WaitToken("OK", ESP_TCP_TIMEOUT_MS, pump) != 1)
    {
        Debug_Write("[TCP] connect failed\r\n");
        return false;
    }

    Debug_Printf("[TCP] connected %s:%u\r\n", host, (unsigned int)port);
    return true;
}

bool Esp_TcpSend(const char *data, uint16_t length, Ui_PumpFn pump)
{
    char command[32];

    if((data == 0) || (length == 0U))
    {
        return false;
    }

    (void)snprintf(command, sizeof(command),
                   "AT+CIPSEND=%u\r\n", (unsigned int)length);
    Esp_WriteCommand(command);

    /* 第一步：模块回 OK；第二步：模块给出 '>' 表示可以送数据了。 */
    if(Esp_WaitToken("OK", ESP_SEND_TIMEOUT_MS, pump) != 1)
    {
        Debug_Write("[TCP] CIPSEND rejected\r\n");
        return false;
    }

    if(!Esp_WaitPrompt(ESP_SEND_TIMEOUT_MS, pump))
    {
        Debug_Write("[TCP] no '>' prompt\r\n");
        return false;
    }

    EspUart_WriteBytes(data, length);
    Debug_Printf("[TCP] sent %u bytes\r\n", (unsigned int)length);

    if(Esp_WaitToken("SEND OK", ESP_SEND_TIMEOUT_MS, pump) != 1)
    {
        Debug_Write("[TCP] no SEND OK\r\n");
        return false;
    }

    return true;
}

int32_t Esp_TcpReceive(char *buffer, uint16_t maxLength,
                       uint32_t timeoutMs, Ui_PumpFn pump)
{
    static const char s_ipdHeader[5] = {'+', 'I', 'P', 'D', ','};
    static const char s_closedWord[6] = {'C', 'L', 'O', 'S', 'E', 'D'};
    uint32_t startMillis;
    uint16_t stored = 0U;
    uint16_t matchIndex = 0U;
    uint32_t remaining = 0U;
    bool inData = false;
    bool inLength = false;
    char tail[6];
    uint8_t tailLength = 0U;
    bool closed = false;
    uint8_t index;

    if((buffer == 0) || (maxLength == 0U))
    {
        return 0;
    }

    startMillis = TimerTick_Millis();

    while(!TimerTick_Elapsed(startMillis, timeoutMs))
    {
        uint8_t value;

        if(stored >= maxLength)
        {
            break;          /* 缓冲区已满，剩下的数据不要了 */
        }

        if(!EspUart_ReadByte(&value))
        {
            Esp_PumpIfDue(pump);
            if(closed)
            {
                break;      /* 连接已关闭且暂时没有新数据，返回已收到的内容 */
            }
            continue;
        }

        /* ---- 正在接收 +IPD 的净荷 ---- */
        if(inData)
        {
            buffer[stored] = (char)value;
            stored++;
            remaining--;
            if(remaining == 0U)
            {
                inData = false;
                matchIndex = 0U;
            }
            continue;
        }

        /* ---- 正在解析 +IPD 后面的长度字段 ---- */
        if(inLength)
        {
            if((value >= (uint8_t)'0') && (value <= (uint8_t)'9'))
            {
                if(remaining <= ESP_IPD_MAX_LENGTH)
                {
                    remaining = (remaining * 10U) +
                                (uint32_t)(value - (uint8_t)'0');
                }
                continue;
            }

            inLength = false;
            if(value == (uint8_t)':')
            {
                if(remaining > 0U)
                {
                    inData = true;
                    continue;
                }
                matchIndex = 0U;
                continue;
            }
            /* 不是合法的长度字段，退回到普通扫描 */
        }
        else if(value == (uint8_t)s_ipdHeader[matchIndex])
        {
            matchIndex++;
            if(matchIndex == 5U)        /* "+IPD," 匹配完成 */
            {
                matchIndex = 0U;
                inLength = true;
                remaining = 0U;
            }
            continue;
        }
        else
        {
            matchIndex = (value == (uint8_t)'+') ? 1U : 0U;
        }

        /* ---- 顺带识别 "CLOSED"，说明服务器已经断开 ---- */
        if(tailLength < 6U)
        {
            tail[tailLength] = (char)value;
            tailLength++;
        }
        else
        {
            for(index = 1U; index < 6U; index++)
            {
                tail[index - 1U] = tail[index];
            }
            tail[5] = (char)value;
        }

        if((tailLength == 6U) && (memcmp(tail, s_closedWord, 6U) == 0))
        {
            closed = true;
        }
    }

    return (int32_t)stored;
}

void Esp_TcpClose(Ui_PumpFn pump)
{
    (void)Esp_CommandOk("AT+CIPCLOSE\r\n", 1500U, pump);
    EspUart_Flush();
}
