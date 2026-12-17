# 网络方案变更：改用 AT 指令（待执行）

> 状态：**已决策，未实施**
> 记录时间：2026-12-11

---

## 一、为什么改

原来用的是组员的自定义 ESP8266 固件（`holo_weather.ino`），把联网全部放在 ESP 端。
实测串口日志：

```
[NET] rx=0 bad=0      ← 连续 40+ 次，MCU 一个字节都没收到
```

但这个 `rx=0` **不能说明 ESP 坏了**——AT 固件是静默的，你不问它，它不说话；
而我们的 MCU 跑的是自定义协议，从不发 AT 指令，所以没数据是**正常的**。

三条理由支持改回课堂方案：

1. **模块很可能还带着出厂 AT 固件**（那次刷机从未验证成功）
2. **open-meteo 支持明文 HTTP**（已实测），AT 固件能直接取天气
3. **LAB4 的 AT 代码是亲手调通过的**，移植风险最低

附带好处：答辩时"和课堂方案不一样"的顾虑直接消失。

---

## 二、实测数据（2026-12-11）

```
GET http://api.open-meteo.com/v1/forecast
    ?latitude=39.9&longitude=116.4
    &current=temperature_2m,relative_humidity_2m,weather_code
    &timezone=Asia/Shanghai

→ HTTP 200，无重定向，约 430 字节
```

响应：

```json
{"latitude":39.89455,
 "utc_offset_seconds":28800,
 "timezone":"Asia/Shanghai",
 "current":{"time":"2026-12-11T09:00",
            "temperature_2m":-9.3,
            "relative_humidity_2m":67,
            "weather_code":1}}
```

**关键点：一次请求同时拿到本地时间和天气**，不需要再单独调淘宝时间接口。

---

## 三、待办清单

### 步骤 0：验证 AT 固件（2 分钟，先做这个）

1. ESP-01S 插回 ESPPROG 烧录座
2. USR-TCP232-Test → CH340 的 COM 口 → **115200**
3. 发送 `AT`（勾"加回车换行"）

| 回复 | 结论 |
|---|---|
| `OK` | 出厂固件在，继续步骤 1 |
| 无回复 | 需先刷回 AT 固件（另找官方 bin） |

### 步骤 1：移植 LAB4 的 AT 驱动

从 `..\LAB4\` 复制并适配：

- `esp_uart.c/h` —— UART1 中断收发（PC4/PC5）
- `esp_at.c/h` —— AT 指令封装（连热点、建 TCP、CIPSEND、解析 +IPD）

注意：现有 `ext_net.c` 已经占了 UART1 和 PC4/PC5，**两者只能留一个**。

### 步骤 2：替换传输层

- `ext_net.c` 里的字节流接收 → 改成 AT 交互状态机
- 保留 `ExtNet_IsOnline()` / `ExtNet_HasTime()` 等对外接口，页面代码不用动

### 步骤 3：JSON 取值

在收到响应后，用"找关键字 + 取后面第一个数字"的方式提取：

```
"temperature_2m"  → 温度
"relative_humidity_2m" → 湿度
"weather_code" → 天气代码（WMO）
"time":"2026-12-11T09:00" → 年月日时分
```

组员在 `ext_weather.c` 里写过类似的 `valueAfter()`，思路可复用，只是从逗号分隔改成 JSON。

### 步骤 4：联调

- 天气页显示数据
- 时钟页时间被校准
- 断网时不影响主功能（超时回落）

---

## 四、不动的部分

| 文件 | 说明 |
|---|---|
| `page_weather.c` | 显示逻辑不变 |
| `ext_weather.c` | 数据结构不变，只换输入来源 |
| `ui.c` 页面表 | 不变 |
| `st7789.c` / `imu.c` | 完全无关 |

---

## 五、风险

| 风险 | 应对 |
|---|---|
| AT 固件可能已被刷坏 | 步骤 0 先验证 |
| AT 固件的 TCP 缓冲区小 | 430 字节响应，`+IPD` 分 1-2 段，可接受 |
| 解析 JSON 增加代码量 | 只需扫 4 个字段约 60 行 |
| 原来那条自定义协议代码 | 保留在 `_archive` 里，不删 |
