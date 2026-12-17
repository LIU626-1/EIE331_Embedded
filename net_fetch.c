/**
 * net_fetch.c
 *
 * 传输层完全使用 LAB4 的实现（esp_at.c / esp_uart.c）：
 *   - 中断收字节，不丢数据
 *   - ATE0 关回显、AT+CIPMUX=0、AT+RST 兜底
 *
 * 我们只做三件事：组装请求、发出去、把 JSON 里的字段抠出来。
 */

#include "net_fetch.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "config.h"
#include "debug_uart.h"
#include "driverlib/sysctl.h"
#include "esp_at.h"
#include "timer_tick.h"

#define NET_HOST        "api.open-meteo.com"
/* 澳门 22.20N 113.54E；时区同为 UTC+8 */
#define NET_PATH        "/v1/forecast?latitude=22.20&longitude=113.54" \
                        "&current=temperature_2m,relative_humidity_2m,weather_code" \
                        "&daily=weather_code,temperature_2m_max,temperature_2m_min" \
                        "&forecast_days=3" \
                        "&timezone=Asia/Shanghai"

#define NET_PAYLOAD_MAX 1600U

static char s_payload[NET_PAYLOAD_MAX];
static NetFetchResult s_result;

/*==============================================================================
 * 极简 JSON 取值
 *============================================================================*/
static bool JsonNumber(const char *json, const char *key, int32_t *out)
{
    const char *p;
    int32_t sign = 1;
    int32_t whole = 0;
    int32_t frac = 0;

    if((json == NULL) || (out == NULL))
    {
        return false;
    }

    p = strstr(json, key);
    if(p == NULL)
    {
        return false;
    }
    p += strlen(key);

    while((*p != '\0') && (*p != '-') && ((*p < '0') || (*p > '9')))
    {
        p++;
    }
    if(*p == '\0')
    {
        return false;
    }

    if(*p == '-')
    {
        sign = -1;
        p++;
    }

    while((*p >= '0') && (*p <= '9'))
    {
        whole = (whole * 10) + (int32_t)(*p - '0');
        p++;
    }

    if(*p == '.')
    {
        p++;
        if((*p >= '0') && (*p <= '9'))
        {
            frac = (int32_t)(*p - '0');
        }
    }

    *out = sign * ((whole * 10) + frac);    /* 返回 ×10 的定点值 */
    return true;
}

/*
 * 从 JSON 数组里按顺序取最多 maxCount 个数字（同样返回 ×10 定点值）。
 * 例："temperature_2m_max":[24.3,25.1,23.8] -> { 243, 251, 238 }
 * key 要带上左方括号，避免和 current_units 里同名的标量字段撞上。
 */
static bool JsonArrayX10(const char *json, const char *key,
                         int32_t *out, uint8_t maxCount, uint8_t *count)
{
    const char *p;
    uint8_t found = 0U;

    if((json == NULL) || (out == NULL) || (count == NULL))
    {
        return false;
    }

    p = strstr(json, key);
    if(p == NULL)
    {
        return false;
    }
    p += strlen(key);

    /* 跳过空白再去等左方括号；碰到 '}' 说明这个字段不是数组 */
    while((*p == ' ') || (*p == '\t') || (*p == '\n') || (*p == '\r'))
    {
        p++;
    }
    if(*p != '[')
    {
        return false;
    }
    p++;

    while((*p != '\0') && (*p != ']') && (found < maxCount))
    {
        int32_t sign = 1;
        int32_t whole = 0;
        int32_t frac = 0;

        while((*p != '\0') && (*p != ']') &&
              (*p != '-') && ((*p < '0') || (*p > '9')))
        {
            p++;
        }
        if((*p == '\0') || (*p == ']'))
        {
            break;
        }

        if(*p == '-')
        {
            sign = -1;
            p++;
        }
        while((*p >= '0') && (*p <= '9'))
        {
            whole = (whole * 10) + (int32_t)(*p - '0');
            p++;
        }
        if(*p == '.')
        {
            p++;
            if((*p >= '0') && (*p <= '9'))
            {
                frac = (int32_t)(*p - '0');
                p++;                    /* 别忘了把小数点后那位也吃掉 */
            }
        }

        out[found] = sign * ((whole * 10) + frac);
        found++;
    }

    *count = found;
    return (found > 0U);
}

static bool JsonTime(const char *json, uint8_t *hour, uint8_t *minute)
{
    const char *p;

    p = strstr(json, "\"time\":\"");
    if(p == NULL)
    {
        return false;
    }
    p += 8;

    if(strlen(p) < 16U)
    {
        return false;
    }
    if((p[4] != '-') || (p[7] != '-') || (p[10] != 'T') || (p[13] != ':'))
    {
        return false;
    }

    *hour = (uint8_t)(((p[11] - '0') * 10) + (p[12] - '0'));
    *minute = (uint8_t)(((p[14] - '0') * 10) + (p[15] - '0'));

    return true;
}

/*
 * 从 HTTP 响应头的 "Date:" 里取完整日期和时间。
 *
 * 为什么不直接用它 JSON 里的 "time"：
 *   open-meteo 的 current.time 是"数据采样时刻"，按 15 分钟对齐
 *   （interval = 900 秒），最多会慢 15 分钟。
 *   HTTP 的 Date 头是服务器当前时间，精确到秒，而且带完整日期。
 *
 * 格式：Date: Fri, 11 Dec 2026 03:37:28 GMT    （UTC）
 */
static uint8_t MonthFromName(const char *p)
{
    static const char kMonths[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    uint8_t index;

    for(index = 0U; index < 12U; index++)
    {
        const char *name = &kMonths[index * 3U];

        if((p[0] == name[0]) && (p[1] == name[1]) && (p[2] == name[2]))
        {
            return (uint8_t)(index + 1U);
        }
    }
    return 0U;
}

static uint8_t WeekdayFromName(const char *p)
{
    static const char kDays[] = "SunMonTueWedThuFriSat";
    uint8_t index;

    for(index = 0U; index < 7U; index++)
    {
        const char *name = &kDays[index * 3U];

        if((p[0] == name[0]) && (p[1] == name[1]) && (p[2] == name[2]))
        {
            return index;               /* 0 = 周日，和 ClockTime 一致 */
        }
    }
    return 0U;
}

static bool ParseHttpDate(const char *response, NetFetchResult *out)
{
    const char *p;
    uint8_t h;
    uint8_t m;
    uint8_t s;
    uint8_t month;
    uint8_t day;
    uint16_t year;

    p = strstr(response, "Date:");
    if(p == NULL)
    {
        return false;
    }
    p += 5;
    while((*p == ' ') || (*p == '\t'))
    {
        p++;
    }

    /* "Fri, 11 Dec 2026 03:37:28 GMT" */
    if(strlen(p) < 29U)
    {
        return false;
    }
    if((p[3] != ',') || (p[4] != ' ') || (p[7] != ' ') ||
       (p[11] != ' ') || (p[16] != ' '))
    {
        return false;
    }

    out->weekday = WeekdayFromName(p);

    day = (uint8_t)(((p[5] - '0') * 10) + (p[6] - '0'));
    month = MonthFromName(&p[8]);
    year = (uint16_t)(((p[12] - '0') * 1000) + ((p[13] - '0') * 100) +
                      ((p[14] - '0') * 10) + (p[15] - '0'));

    h = (uint8_t)(((p[17] - '0') * 10) + (p[18] - '0'));
    m = (uint8_t)(((p[20] - '0') * 10) + (p[21] - '0'));
    s = (uint8_t)(((p[23] - '0') * 10) + (p[24] - '0'));

    if((month == 0U) || (day == 0U) || (day > 31U) ||
       (h > 23U) || (m > 59U) || (s > 59U))
    {
        return false;
    }

    /* GMT(UTC) -> 北京时间：+8 小时，跨天要把日期也推进一天 */
    h = (uint8_t)(h + 8U);
    if(h >= 24U)
    {
        h = (uint8_t)(h - 24U);
        day++;
        out->weekday = (uint8_t)((out->weekday + 1U) % 7U);

        /* 简单的月末处理 */
        {
            static const uint8_t kDaysInMonth[12] =
                {31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};
            uint8_t limit = kDaysInMonth[month - 1U];

            if((month == 2U) && (((year % 4U) == 0U) && ((year % 100U) != 0U)))
            {
                limit = 29U;
            }
            if(day > limit)
            {
                day = 1U;
                month++;
                if(month > 12U)
                {
                    month = 1U;
                    year++;
                }
            }
        }
    }

    out->year = year;
    out->month = month;
    out->day = day;
    out->hour = h;
    out->minute = m;
    out->second = s;

    return true;
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
bool NetFetch_Run(Ui_PumpFn pump)
{
    /*
     * HTTP 请求缓冲区。
     *
     * 带 daily + forecast_days 之后整个请求约 258 字节：
     *   GET + 197 字节路径 + HTTP/1.0 + Host + Connection 头
     * 原来只有 200，snprintf 会截断，随后被长度检查判失败
     * —— 现象是"TCP 连上了但发不出去"，屏幕上就是连不上网。
     * 留到 320，以后再加参数也不会溢出。
     */
    static char request[320];

    /*
     * 编译期检查：上面这段请求拼出来必须装得下。
     *
     *   GET + 路径 + " HTTP/1.0\r\n" + "Host: " + 主机 + "\r\n"
     *     + "Connection: close\r\n" + "\r\n"
     *
     * 以后谁再往 URL 里加参数，只要超过缓冲区就直接编译失败，
     * 不会再出现"运行时连不上网、查半天查不出原因"。
     */
    typedef char NetRequestSizeCheck[
        (sizeof(request) >= (4U + (sizeof(NET_PATH) - 1U) + 11U + 6U +
                             (sizeof(NET_HOST) - 1U) + 2U + 19U + 2U))
            ? 1 : -1];
    const char *current;
    int32_t tempX10 = 0;
    int32_t humidity = 0;
    int32_t code = 0;
    int32_t length;
    int written;

    /* 一次建好链路：Esp_Init 内部会做 AT / ATE0 / CWMODE / CIPMUX */
    Esp_Init(SysCtlClockGet(), pump);

    if(!Esp_EnsureWifi(pump))
    {
        Debug_Write("[NET] wifi failed\r\n");
        return false;
    }

    if(!Esp_TcpOpen(NET_HOST, 80U, pump))
    {
        Debug_Write("[NET] tcp failed\r\n");
        Esp_TcpClose(pump);
        return false;
    }

    /* HTTP/1.0 + Connection: close：服务端不会用分块传输 */
    written = snprintf(request, sizeof(request),
                       "GET %s HTTP/1.0\r\n"
                       "Host: %s\r\n"
                       "Connection: close\r\n"
                       "\r\n",
                       NET_PATH, NET_HOST);

    if((written <= 0) || (written >= (int)sizeof(request)))
    {
        Esp_TcpClose(pump);
        return false;
    }

    if(!Esp_TcpSend(request, (uint16_t)written, pump))
    {
        Debug_Write("[NET] send failed\r\n");
        Esp_TcpClose(pump);
        return false;
    }

    length = Esp_TcpReceive(s_payload, (uint16_t)(NET_PAYLOAD_MAX - 1U),
                            ESP_RECV_TIMEOUT_MS, pump);

    Esp_TcpClose(pump);

    if(length <= 0)
    {
        Debug_Write("[NET] no payload\r\n");
        return false;
    }
    s_payload[length] = '\0';

    /* 只看 "current" 之后的内容，避开 current_units 里的同名字段 */
    current = strstr(s_payload, "\"current\":");
    if(current == NULL)
    {
        current = s_payload;
    }

    if(!JsonNumber(current, "\"temperature_2m\":", &tempX10) ||
       !JsonNumber(current, "\"relative_humidity_2m\":", &humidity) ||
       !JsonNumber(current, "\"weather_code\":", &code))
    {
        Debug_Write("[NET] parse failed\r\n");
        return false;
    }

    /*
     * 时间优先用 HTTP Date 头：精确到秒，而且带完整日期。
     * 万一解析不出来（服务器换了格式），退回 JSON 里的时间——但那样只有时分，
     * 日期保持系统原来的值。
     */
    if(!ParseHttpDate(s_payload, &s_result))
    {
        ClockTime old;

        if(!JsonTime(current, &s_result.hour, &s_result.minute))
        {
            Debug_Write("[NET] no time\r\n");
            return false;
        }
        s_result.second = 0U;

        Clock_Get(&old);
        s_result.year = old.year;
        s_result.month = old.month;
        s_result.day = old.day;
        s_result.weekday = old.weekday;
    }

    /*
     * 未来三天：open-meteo 的 daily 是三组等长数组，顺序都是"今天、明天、后天"。
     * 解析失败也不影响当前天气，页面上退回只显示今天。
     */
    {
        const char *daily = strstr(s_payload, "\"daily\":");
        int32_t tmax[3];
        int32_t tmin[3];
        int32_t wcode[3];
        uint8_t nMax = 0U;
        uint8_t nMin = 0U;
        uint8_t nCode = 0U;
        uint8_t i;

        s_result.dayCount = 0U;
        for(i = 0U; i < 3U; i++)
        {
            s_result.dayCode[i] = 0U;
            s_result.dayMax[i] = 0;
            s_result.dayMin[i] = 0;
        }

        if(daily != NULL)
        {
            (void)JsonArrayX10(daily, "\"temperature_2m_max\":", tmax, 3U, &nMax);
            (void)JsonArrayX10(daily, "\"temperature_2m_min\":", tmin, 3U, &nMin);
            (void)JsonArrayX10(daily, "\"weather_code\":", wcode, 3U, &nCode);

            s_result.dayCount = nMax;
            for(i = 0U; i < 3U; i++)
            {
                if(i < nMax)
                {
                    s_result.dayMax[i] = (int8_t)(tmax[i] / 10);
                }
                if(i < nMin)
                {
                    s_result.dayMin[i] = (int8_t)(tmin[i] / 10);
                }
                if(i < nCode)
                {
                    s_result.dayCode[i] = (uint8_t)(wcode[i] / 10);
                }
            }
        }

        Debug_Printf("[NET] daily=%u max=%d/%d/%d min=%d/%d/%d\r\n",
                     (unsigned int)s_result.dayCount,
                     (int)s_result.dayMax[0], (int)s_result.dayMax[1],
                     (int)s_result.dayMax[2],
                     (int)s_result.dayMin[0], (int)s_result.dayMin[1],
                     (int)s_result.dayMin[2]);
    }

    s_result.tempC = (int8_t)(tempX10 / 10);
    s_result.humidity = (uint8_t)humidity;
    s_result.code = (uint8_t)code;
    s_result.valid = true;

    /* 直接把完整日期和时间写进系统时钟，页面不用再自己算 */
    {
        ClockTime t;

        t.year = s_result.year;
        t.month = s_result.month;
        t.day = s_result.day;
        t.weekday = s_result.weekday;
        t.hour = s_result.hour;
        t.minute = s_result.minute;
        t.second = s_result.second;
        Clock_Set(&t);
    }

    Debug_Printf("[NET] ok %04u-%02u-%02u %02u:%02u:%02u  %d.%dC %u%% code=%d\r\n",
                 (unsigned int)s_result.year,
                 (unsigned int)s_result.month,
                 (unsigned int)s_result.day,
                 (unsigned int)s_result.hour,
                 (unsigned int)s_result.minute,
                 (unsigned int)s_result.second,
                 (int)(tempX10 / 10),
                 (int)((tempX10 < 0) ? (-tempX10 % 10) : (tempX10 % 10)),
                 (unsigned int)s_result.humidity,
                 (int)s_result.code);

    return true;
}

const NetFetchResult *NetFetch_Get(void)
{
    return &s_result;
}
