# 给组员的接入说明

> 面向要在本工程上加功能（尤其 2048 小游戏）的同学。
> 只需要读这一篇，不用看原来的开发过程。

---

## 1. 界面分两种状态

```
┌─────────────────────────┐
│  主界面（APP LIST）      │   左右切换应用，确认才进入
│    <  CLOCK  >          │
│    SW2 TO OPEN          │
└───────────┬─────────────┘
            │ 确认
            ▼
┌─────────────────────────┐
│  应用内（APP MODE）      │   方向键全部归应用，不会误翻页
│   （你画的界面）          │
└───────────┬─────────────┘
            │ 把设备扣过来 800ms（首选）
            │ 或 长按 SW2 700ms（兜底）
            │ 或 应用不消费确认键
            ▼
         回到主界面
```

**关键点：主界面左右是"选应用"，不是"翻页"。进入应用后，左右上下都不会切页。**

---

## 2. 输入事件

不管来源是按键还是陀螺仪，最后都归一成同一种事件：

```c
typedef enum {
    UI_EVENT_NONE = 0,
    UI_EVENT_LEFT,     /* 向左倾 */
    UI_EVENT_RIGHT,    /* 向右倾 */
    UI_EVENT_UP,       /* 向前倾 */
    UI_EVENT_DOWN,     /* 向后仰 */
    UI_EVENT_CONFIRM,  /* SW2 / 后仰保持 300ms */
    UI_EVENT_BACK      /* 长按 SW2 700ms */
} UiEvent;
```

| 物理动作 | 事件 |
|---|---|
| SW1 按下 | `LEFT` |
| SW2 按下 | `CONFIRM` |
| 长按 SW2 700 ms | `BACK` |
| 板子向右倾 >22° | `RIGHT` |
| 板子向左倾 >22° | `LEFT` |
| 板子向前倾 >22° | `UP` |
| 板子向后仰 >22° | `DOWN` |
| 后仰 >37° 保持 300 ms | `CONFIRM` |
| **把设备扣过来（屏幕朝下）800 ms** | **`BACK`** |

倾斜触发后必须**回正**（两轴都回到 10° 以内）才能再次触发。

---

## 3. 加一个应用：四步

### 第一步：写三个函数

```c
/* 进入应用时调用一次：画静态界面 */
static void Page2048_Enter(void)
{
    ST7789_FillScreen(ST7789_BLACK);
    /* 画棋盘、分数 */
}

/* 主循环反复调用：只重画变化的部分，记得自己节流 */
static void Page2048_Update(void)
{
    static uint32_t lastTick = 0U;

    if(!TimerTick_Elapsed(lastTick, 50U)) return;
    lastTick = TimerTick_Millis();

    /* 画变化的东西 */
}

/* 事件钩子：返回 true = 本应用消费了这个事件 */
static bool Page2048_OnEvent(UiEvent event)
{
    switch(event)
    {
        case UI_EVENT_LEFT:
        case UI_EVENT_RIGHT:
        case UI_EVENT_UP:
        case UI_EVENT_DOWN:
            Game2048_Move(event);   /* 你的游戏逻辑 */
            return true;

        case UI_EVENT_CONFIRM:
            Game2048_Restart();
            return true;            /* ← 消费掉，就不会退回主界面 */

        default:
            return false;
    }
}
```

> ⚠️ **确认键要不要消费，决定退出方式：**
> - `return true`：确认键给游戏用（重开），退出只能长按 SW2
> - `return false`：确认键直接退回主界面

### 第二步：加进页面表

`ui.c` 里：

```c
static const UiPage s_pages[] = {
    { "CLOCK",  PageClock_Enter,  PageClock_Update,  NULL },
    { "SENSOR", PageSensors_Enter, PageSensors_Update, NULL },
    { "ABOUT",  PageAbout_Enter,  PageAbout_Update,  NULL },
    { "2048",   Page2048_Enter,   Page2048_Update,   Page2048_OnEvent }
};
```

### 第三步：完事

主界面的 `< 2048 >` 会自动出现，翻到它按 SW2 就进去了。

**不需要改 `main.c`，也不需要写任何分发代码。**

---

## 4. 绘图 API

屏是 240×240，16 位色（RGB565）。

```c
/* 填充矩形 —— 唯一的矩形绘制函数，画什么都可以拼出来 */
void ST7789_FillRect(uint16_t x, uint16_t y,
                     uint16_t width, uint16_t height, uint16_t color);

/* 画一个 5x7 字符，scale 是放大倍数：1 -> 6x8，3 -> 18x24 */
void ST7789_DrawChar(uint16_t x, uint16_t y, char ch,
                     uint16_t fg, uint16_t bg, uint8_t scale);

/* 画字符串，返回结束位置 x */
uint16_t ST7789_DrawString(uint16_t x, uint16_t y, const char *text,
                           uint16_t fg, uint16_t bg, uint8_t scale);

void ST7789_SetBacklight(uint8_t percent);   /* 0-100 */
```

现成颜色：

```c
ST7789_BLACK  ST7789_WHITE  ST7789_RED    ST7789_GREEN
ST7789_BLUE   ST7789_YELLOW ST7789_CYAN   ST7789_MAGENTA
ST7789_ORANGE ST7789_GREY   ST7789_DARKGREY
```

自定义颜色：

```c
#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8) | (((g)&0xFC)<<3) | ((b)>>3)))
```

> ⚠️ **没有画线、画圆、画图的函数**，只有 `FillRect` 和字符。
> 圆角边框可以用 `FillRect` 拼，或者自己在应用里写。

---

## 5. 刷新策略（重要）

整屏刷一次约 **46 ms**。如果 `update` 里每次都全屏重画：

1. 画面卡顿
2. **阻塞输入采样**（重画期间读不到按键和手势）

正确做法：

- **静态内容放 `enter`，变化的部分放 `update`**
- `update` 里用 `TimerTick_Elapsed` 节流，比如 50 ms
- 只重画"这次变了"的那几个格子，不要整盘重画

---

## 6. 2048 的实现建议

### 数据结构

```c
/* 0 = 空，1 = 2，2 = 4，3 = 8 ... 11 = 2048（存指数，省空间） */
static uint8_t s_board[16];
static uint32_t s_score;
```

### 布局

```
棋盘 208×208，左上角 (16, 24)
每格 50×50，间隔 2
格子 (r, c) 左上角 = (16 + c*52, 24 + r*52)
```

### 数字显示

只有 5×7 字库，`DrawChar` 用 scale 2（12×16 像素）能放下 4 位数：

```c
char text[8];
(void)snprintf(text, sizeof(text), "%u", 1U << s_board[index]);
/* 再按格子宽度算 x 偏移，居中画 */
```

### 重画优化

- 一次移动只重画**变化的两个格子**（源格清空 + 目标格新值）
- 4×4 全盘重画 = 16 × 2500 像素 ≈ 80000 字节 ≈ 3.2 ms（硬件 SPI），还能接受；
  但软件 SPI 模式下要 3.5 秒，所以**不要全屏重画**

---

## 7. 三条硬约束

**① 栈只有 2 KB**
不要在大函数里开数组。`uint8_t buf[512]` 就可能把栈打穿。需要缓冲区用 `static`。

**② RAM 剩约 29 KB**
全屏缓冲（240×240×2 = 115 KB）不可能。8 位色缓冲（57 KB）也不行。
**只能直接画到屏上。**

**③ 不要用浮点做主要逻辑**
芯片有 FPU，但 `snprintf` 不支持 `%f`。需要小数就用定点数（乘 100 存整数）。

---

## 8. 调试

串口（UART0，115200，接 ICDI）：

```c
#include "debug_uart.h"

Debug_Write("hello\r\n");
Debug_Printf("score=%u\r\n", (unsigned int)s_score);
```

**串口是唯一的调试窗口**（屏坏了也能用），多加日志没坏处。

---

## 9. 不要改的地方

| 文件 | 原因 |
|---|---|
| `st7789.c` 顶部的宏 | 改了 SPI 就断，除非在排查硬件 |
| `timer_tick.c` | 1 ms 节拍是全局时间基准 |
| `main.c` 主循环 | 输入归一化都在这里，改了容易丢事件 |

**要加东西就新建自己的 `.c/.h`，再在 `ui.c` 的页面表里挂一行。**
工程根目录下的 `.c` 会被 CCS 自动收录编译。
