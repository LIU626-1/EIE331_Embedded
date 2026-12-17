/**
 * net_fetch.h
 *
 * 用 LAB4 的 AT 栈（esp_at / esp_uart）做一次 HTTP GET，
 * 从 open-meteo 一次取回「天气 + 当地时间」。
 *
 * 为什么换掉 LAB4 原来的 net_time：
 *   LAB4 用的是淘宝时间接口（api.m.taobao.com），那个域名现在已经解析不到了。
 *   open-meteo 返回的 JSON 里同时有时间和天气，一次请求两样都拿到。
 */

#ifndef NET_FETCH_H_
#define NET_FETCH_H_

#include <stdbool.h>
#include <stdint.h>

#include "ui_pump.h"

typedef struct
{
    bool     valid;         /* 是否拿到过有效数据 */
    int8_t   tempC;         /* 温度 */
    uint8_t  humidity;      /* 湿度 % */
    uint8_t  code;          /* WMO 天气代码 */
    uint16_t year;          /* 完整日期，来自 HTTP Date 头 */
    uint8_t  month;
    uint8_t  day;
    uint8_t  weekday;       /* 0 = 周日 */
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;

    /*
     * 未来三天（含今天）的日预报，来自 open-meteo 的 daily 字段。
     * dayCount == 0 表示这次响应里没解析到日预报，页面应该退回只显示今天。
     */
    uint8_t  dayCount;
    uint8_t  dayCode[3];
    int8_t   dayMax[3];
    int8_t   dayMin[3];
} NetFetchResult;

/**
 * 执行一次完整流程：
 *   确认 Wi-Fi -> 建 TCP -> 发 GET -> 收 +IPD -> 解析 -> 关连接
 * 阻塞，正常 10-20 秒。pump 在等待期间被周期性调用。
 *
 * 成功时会直接把日期和时间写进系统时钟（clock.c），
 * 调用方不用再自己 Clock_Set。
 */
bool NetFetch_Run(Ui_PumpFn pump);

/** 取最近一次的结果（valid == false 表示还没成功过）。 */
const NetFetchResult *NetFetch_Get(void);

#endif /* NET_FETCH_H_ */
