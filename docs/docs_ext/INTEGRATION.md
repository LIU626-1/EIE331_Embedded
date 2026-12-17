# 扩展功能包 —— 集成说明

> 目标：在**不改动原有逻辑**的前提下，加入 **天气 / 日历 / 2048** 三个应用，
> 并且全部用**手势（倾斜 + 晃动）**操作。

---

## 1. 文件清单

全部是**新增文件**，直接放到工程根目录（和 `main.c` 同级）：

| 文件 | 作用 |
|---|---|
| `ext_cfg.h` | 所有可调参数（引脚、阈值、超时）集中在这里 |
| `ext_gesture.c/.h` | 晃动检测 + 带自动重复的持续倾斜（只调 `IMU_Read()`） |
| `ext_net.c/.h` | UART1 接收中断 + 环形缓冲 + `$T`/`$W` 行解析 |
| `ext_weather.c/.h` | 天气数据结构与 WMO 代码映射 |
| `page_weather.c/.h` | 天气页面 |
| `game2048.c/.h` | 2048 纯逻辑（无绘图） |
| `page_2048.c/.h` | 2048 页面 |
| `page_calendar.c/.h` *(第二批)* | 日历页面 |
| `ext_lunar.c/.h` *(第二批)* | 农历 / 节气算法 |
| `ext_font_cn.c/.h` *(第二批)* | 中文子集字库（16×16） |
| `esp8266/holo_weather/holo_weather.ino` | ESP-01S 端固件 |

> CCS 会自动收录工程根目录下的 `.c`，所以**不用手工加文件**。

---

## 2. 唯一需要改动的地方：`ui.c`（6 行，删 0 行）

### 2.1 顶部加 3 行 include

在第 22 行 `#include "timer_tick.h"` 之后插入：

```c
#include "page_weather.h"
#include "page_calendar.h"      /* 第二批 */
#include "page_2048.h"
```

### 2.2 页面表末尾加 3 行

现有：

```c
static const UiPage s_pages[] =
{
    { "CLOCK",   PageClock_Enter,   PageClock_Update,   NULL },
    { "SENSOR",  PageSensors_Enter, PageSensors_Update, NULL },
    { "ABOUT",   PageAbout_Enter,   PageAbout_Update,   NULL }
};
```

改成：

```c
static const UiPage s_pages[] =
{
    { "CLOCK",    PageClock_Enter,    PageClock_Update,    NULL },
    { "SENSOR",   PageSensors_Enter,  PageSensors_Update,  NULL },
    { "ABOUT",    PageAbout_Enter,    PageAbout_Update,    NULL },
    { "WEATHER",  PageWeather_Enter,  PageWeather_Update,  NULL },
    { "CALENDAR", PageCalendar_Enter, PageCalendar_Update, NULL },
    { "2048",     Page2048_Enter,     Page2048_Update,     Page2048_OnEvent }
};
```

**就这些。** `main.c`、`imu.c`、`st7789.c`、`clock.c`、`buttons.c`、`delay.c`、`font5x7.c`、`timer_tick.c`、`debug_uart.c` 全部原样不动。

`PAGE_COUNT` 由 `sizeof` 自动算出 6，主界面的页码点会自动变成 6 个，
`DrawPageDots()` 里 `120 - 16 + index * 16` 最多到 184，仍然在 240 像素以内，不用改。

---

## 3. 为什么不改 `main.c` 也能收到数据

`ext_net` 的接收是**中断驱动**的：ESP 发来的字节先进 256 B 环形缓冲，
不依赖主循环。`ExtNet_Poll()` 只在我们的页面里被调用，负责把缓冲拼成整行并解析。

- 环形缓冲 256 B ÷ 每 10 分钟约 40 B ≈ **能缓存 6 小时的消息**
- 打开一次天气/日历页，缓冲里的消息会依次解析，**最后一条生效**
- 校时同样：打开页面时若缓冲里有 `$T`，会立刻调用 `Clock_Set()` 校准

### 可选的一行优化

如果希望**任何时候都在解析**（不打开页面也能校时），在 `main.c` 的
`while(1)` 里加一行即可 —— 但这属于修改你的代码，**默认不做**：

```c
Ui_Update();
ExtNet_Poll();      /* ← 可选 */
```

---

## 4. 手势映射

| 场景 | 动作 | 效果 |
|---|---|---|
| 主界面 | 左/右倾斜 | 切换应用（原有） |
| 主界面 | 后仰 37° 保持 0.3 s | 进入应用（原有） |
| **2048** | 快速甩一下 | 朝那个方向走一步 |
| **2048** | 保持倾斜 | 朝那个方向连续移动（170 ms 自动重复，不必回正） |
| **2048** | 晃动 | 重开一局 |
| **2048** | 短按 SW2 | 重开一局 |
| **天气** | 左/右倾斜 | 主视图 ⇄ 数据详情 |
| **天气** | 晃动 | 立即重画 |
| **日历** | 左/右倾斜 | 换月 |
| **日历** | 晃动 | 回到本月 |
| 任意应用 | 扣屏 0.8 s | 退回主界面（原有） |
| 任意应用 | 长按 SW2 0.7 s | 退回主界面（原有） |

> ⚠️ 2048 页面**消费了确认键**（用来重开），所以进去以后 SW2 短按不会退出，
> 退出请用「扣屏」或「长按 SW2」——和 `GUIDE_FOR_TEAM.md` 里说的一致。

### 4.1 甩动的标定（硬件到手后要做的第一件事）

甩动和倾斜是两套并行判定，靠"快慢"区分：

| 现象 | 调哪个 |
|---|---|
| 轻轻歪一下就被当成甩动 | `EXT_FLICK_DELTA` 调大（现在 7000） |
| 用力甩也不触发 | `EXT_FLICK_DELTA` 调小 |
| 一次甩动走了两格 | `EXT_FLICK_COOLDOWN_MS` 或 `EXT_FLICK_SUPPRESS_MS` 调大 |
| 甩完歪着不动却连走 | `EXT_FLICK_RELEASE` 调大 |

嫌甩动不好把握，把 `EXT_FLICK_ENABLE` 改成 `0`，就退回纯倾斜，一行的事。

---

## 5. 为什么另起一套手势

原有的 `IMU_Update()` 有两个特点不适合玩游戏：

1. 判定周期 50 ms，且**倾斜触发后必须回正到 10° 以内才解锁**，玩 2048 要反复回正
2. 没有"晃动"这个事件

所以 `ext_gesture.c` 自己调 `IMU_Read()`（公开 API），做了一套"按住自动重复"的版本，
并且用三轴加速度的**帧间变化量**判晃动。两套并行运行、互不干扰：

- 原有 `IMU_Update()` 继续负责主界面的翻页和确认（逻辑一行没改）
- `ext_gesture` 只在我们的三个页面里被 `Poll()`，离开页面就不读 I2C，不占时间

---

## 6. 接线（ESP-01S）

| ESP-01S | TM4C | 说明 |
|---|---|---|
| VCC | 3.3 V | ⚠️ 并 100 µF + 0.1 µF，峰值 300 mA |
| GND | GND | 必须共地 |
| TX | **PC4** (U1RX) | |
| RX | **PC5** (U1TX) | |
| CH_PD | 3.3 V | 不拉高不启动 |
| RST | 3.3 V（10 kΩ） | 悬空会随机复位 |
| GPIO0 | 空 | 刷机时拉低 |
| GPIO2 | 空 | 模块内部已上拉 |

> 调试阶段建议让 ESP 留在 USB 底板上，只用 3 根线（GND/TX/RX）接 LaunchPad，
> 供电由底板的 AMS1117 负责，能避开一大半"上电就重启"的坑。

---

## 7. 上电自检顺序

1. 先不接 ESP，进天气页应显示 `NO DATA / ESP OFFLINE`
2. 接上 ESP，串口（UART0 那个调试口）应该每隔一会儿看到 ESP 的调试信息？
   —— 不会，ESP 接的是 UART1，要用**第二个** USB-TTL 才能单独看 ESP 日志
3. 进天气页，若 ESP 正常，2~3 秒内应出现温度；`TILT L/R` 可切到 `LINK STATUS` 看
   `PKT / BAD / TIME` 计数

排错对照：

| 现象 | 原因 |
|---|---|
| 一直 `NO DATA`，`PKT` 不涨 | ESP 没联网 / 波特率不对 / 线接反 |
| `PKT` 涨但 `BAD` 也涨 | 校验错，多半是波特率或干扰，检查共地 |
| `TIME` 一直 `NONE` | NTP 没通（教室网络常封 UDP 123） |
| 温度正常但时间不对 | 忘了设 `TZ_OFFSET`，或 `$T` 没解析 |

---

## 8. 第二批（日历）需要额外准备的

- `ext_lunar.c`：1900–2100 的农历表（约 804 B）+ 24 节气算法
- `ext_font_cn.c`：**只包含用到的那些汉字**（农历月/日、天干地支、节气名、星期），
  16×16 点阵，100 字约 3.2 KB
- `page_calendar.c`：月历网格 + 底部农历/节气信息

合计约 4 KB Flash，对 256 KB 的芯片完全没有压力。
