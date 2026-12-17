# HoloCubic MVP —— 工程说明与调试手册

> 目标：用课程主控板（TM4C123GH6PM LaunchPad）做一个"透明桌面摆件"，
> 先交付一个能跑的最小闭环（时钟 + 传感器 + 交互），再往上加功能。
>
> 当前版本：v0.1（2026-12）
> 编译状态：0 error 0 warning，FLASH ≈ 19.8 KB / 256 KB，SRAM ≈ 2.9 KB / 32 KB

---

## 1. 硬件与接线

### 1.1 主控

| 项 | 参数 |
|---|---|
| 型号 | TM4C123GH6PM（EK-TM4C123GXL LaunchPad） |
| 内核 | Cortex-M4F @ 80 MHz |
| Flash / SRAM | 256 KB / 32 KB |

### 1.2 显示屏（1.54" 240×240 ST7789，8 针）

| 屏 | 板子 | 说明 |
|---|---|---|
| GND | GND | |
| VCC | 3.3V | |
| SCL | **PD0** | SSI3CLK |
| SDA | **PD3** | SSI3TX |
| RES | **PE5** | 复位，低有效 |
| DC | **PC6** | 高=数据，低=命令 |
| CS | **PB1** | 片选，低有效 |
| BLK | **PE4** | 背光，M0PWM4 |

### 1.3 MPU6050（GY-521）

| 模块 | 板子 | 说明 |
|---|---|---|
| VCC | **3.3V** | ⚠️ 禁止接 5V，会烧 PA6/PA7 |
| GND | GND | |
| SCL | **PA6** | I2C1 |
| SDA | **PA7** | I2C1 |
| AD0 | **GND** | 决定从机地址 0x68 |

### 1.4 按键与调试口

| 功能 | 引脚 | 说明 |
|---|---|---|
| SW1 | PF4 | 下一页 |
| SW2 | PF0 | 确认（切背光） |
| 调试串口 | PA0 / PA1 | UART0，115200-8-N-1，接 ICDI 虚拟串口 |

---

## 2. 代码结构

```
main.c        初始化 + 主循环，把各种输入归一成 UiEvent
ui.c/h        页面表、事件分发、三个页面（时钟/传感器/关于）
clock.c/h     本地走时（2000-01-01 起算，支持闰年和星期）
buttons.c/h   按键消抖（含 PF0 解锁）
imu.c/h       MPU6050 驱动 + 手势判断（移植自 HoloCubic 原版）
st7789.c/h    屏驱动（可选择硬件 SSI 或软件模拟 SPI）
debug_uart.c/h  UART0 调试输出
timer_tick.c/h  1 ms 系统节拍
delay.c/h     微秒/毫秒延时
font5x7.c/h   5×7 ASCII 字库
```

### 分层关系

```
        main.c
          │
   ┌──────┴──────┐
  ui.c        buttons.c / imu.c / clock.c
   │                   │
 st7789.c          timer_tick.c
```

页面用函数指针表注册，**加一页只改 `ui.c` 里的 `s_pages[]` 一行**：

```c
static const UiPage s_pages[] = {
    { "CLOCK",  PageClock_Enter,  PageClock_Update  },
    { "SENSOR", PageSensors_Enter, PageSensors_Update },
    { "ABOUT",  PageAbout_Enter,  PageAbout_Update  }
};
```

---

## 3. 编译与烧录

### 3.1 CCS（推荐）

1. 打开 CCS，工作区选 `C:\Users\XIAO\Desktop\TM4\CCS projects`
2. `Project → Import CCS Projects` → 选 `final porject` 文件夹 → `Finish`
3. 选中工程 → 点**锤子**编译
4. 点**虫子**下载 → 点 **Resume**（F8）

> 第一次编译会把 `driverlib` 一起编，需要 1–2 分钟。

### 3.2 命令行（备用，用于快速验证）

```powershell
$cc  = 'D:\CCS\ccs\tools\compiler\ti-cgt-arm_20.2.7.LTS\bin\armcl.exe'
$proj = 'C:\Users\XIAO\Desktop\TM4\CCS projects\final porject'
$out  = "$proj\Debug"
# 编译参数与 CCS 完全一致，逐个文件编译后再链接 driverlib.lib
```

（完整脚本见会话记录；CCS 内编译结果与命令行一致。）

---

## 4. 上电自检流程

烧录后按 **RESET**，串口应依次输出：

```
=== HoloCubic MVP v0.1 ===
[IMU] MPU6050 OK              ← 或 NOT FOUND
[UI] init
[UI] ready, enter loop
```

屏幕应显示**时钟页面**：黑底、白色七段数字时间、日期、星期、秒进度条、底部三个页码点。

按 SW1 → 串口打印 `[KEY] SW1 -> NEXT`，屏幕切页。
摇动板子 → 打印 `[IMU] NEXT` / `[IMU] PREV`。

---

## 5. 排错表

| 现象 | 可能原因 | 处理 |
|---|---|---|
| 屏幕全黑，背光在呼吸 | 信号线没通、屏坏 | 查 5 根信号线；换线；换屏 |
| 屏幕全黑，背光也不动 | 程序没跑 | 看串口有没有开机行；查烧录 |
| 花屏/彩色噪点 | SPI 太快或线太长 | `ST7789_SPI_HZ` 降到 6 MHz |
| 画面偏移 | 地址窗口或面板偏移 | 240×240 应无偏移，确认型号 |
| 颜色红蓝互换 | BGR 屏 | `ST7789_MADCTL_VALUE` 改 `0x08` |
| 画面上下颠倒 | 扫描方向 | `ST7789_MADCTL_VALUE` 改 `0xC0` |
| 串口无输出 | 端口选错 | 选 `XDS110 Class Application/User UART` |
| 串口有输出但按 SW1 没反应 | 刷屏阻塞导致丢按键 | 见"已知问题" |

---

## 6. 两个可切换的编译开关

`st7789.c` 顶部：

```c
/* 1 = 软件模拟 SPI（逐位翻转 GPIO）；0 = 硬件 SSI */
#define ST7789_USE_BITBANG   0

/* 硬件 SSI 时钟 */
#define ST7789_SPI_HZ        12500000U
```

- 排查屏问题时用 `1`，可以排除 SSI 外设配置的嫌疑
- 正常使用用 `0`，满帧约 74 ms；软件模拟约 1.2 s

---

## 7. 已知问题

### 7.1 显示模块无法点亮（阻塞）

现状：固件确认在跑（串口 `[UI] ready`、背光 PWM 呼吸、按键事件正常），
但屏幕始终全黑。**已排除软件原因**（初始化序列与厂家逐条一致、
两种传输方式都试过、程序完整执行到主循环）。

最可能：模块排针手工焊接后虚焊或断线。**建议直接换一块同型号屏**。

### 7.2 刷屏期间丢按键

软件模拟 SPI 时，切页重画要 1.2 s，这期间不采样按键。
切到硬件 SSI 后缩短到约 0.15 s，影响大幅减小；如需彻底解决，
应把重画拆成条带、条带之间重新采样输入。

### 7.3 手势未验证

MPU6050 尚未接到板上（串口报 `NOT FOUND`）。接好后需要重新标定轴映射：
`imu.c` 中的 `IMU_TILT_VALUE` / `IMU_PRESS_VALUE` 两个宏。

---

## 8. 后续计划

1. 屏修好后：验证颜色/方向，切到硬件 SPI，测实际帧率
2. 手势标定：确定安装方向后调整轴映射和阈值
3. 结构件：棱镜托架、屏支架、底板（30 mm 分光棱镜）
4. 联网：ESP8266 + AT 指令取天气/校时（状态机、断网不影响主功能）
5. 图片：4 bpp 图标，存 Flash（256 KB 可放约 20 张 240×240）

---

## 9. 参考资料

- 原项目：<https://github.com/peng-zhihui/HoloCubic>
- 屏幕资料：`_ref/`（规格书、原理图、取模工具，原压缩包在 `_ref/*.zip`）
