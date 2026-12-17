# HoloCubic

Final project for Embedded Systems (EIE331 D2), Group 10.

HoloCubic is a small desktop ornament that shows a clock, weather and a few
mini apps inside a beam-splitter prism. There is no touch screen; you move
between pages by tilting the board.

The idea is based on Peng Zhihui's HoloCubic project. This version runs on a
TM4C123G LaunchPad, with an ST7789 display, an MPU6050 IMU and an ESP-01S
Wi-Fi module.

## Features

- Clock page: time, date, weekday and seconds.
- Six apps in a ring: SYNC, WEATHER, CALENDAR, 2048, AQUARIUM and ABOUT.
- Tilt left/right to change page, tilt back to open an app, face down to
  leave the app.
- SYNC connects to Wi-Fi and gets the time and weather in one HTTP request.

## Hardware

| Part | Notes |
|---|---|
| TM4C123G LaunchPad | TM4C123GH6PM, 40 MHz, 256 KB Flash / 32 KB SRAM |
| ST7789 1.54" 240x240 | SPI3, 20 MHz |
| MPU6050 (GY-521) | I2C1, address 0x68 |
| ESP-01S (ESP8266) | UART1, 115200 baud, stock AT firmware |
| Beam-splitter prism | 30 x 30 x 30 mm, sits on top of the screen |

### Pin map

| Signal | MCU pin | Notes |
|---|---|---|
| LCD SCLK | PD0 | SSI3CLK |
| LCD MOSI | PD3 | SSI3TX |
| LCD CS | PB1 | active low |
| LCD DC | PC6 | high = data |
| LCD RES | PE5 | active low |
| LCD BLK | PE4 | backlight |
| IMU SCL | PA6 | I2C1 |
| IMU SDA | PA7 | I2C1 |
| ESP RX | PC4 | U1RX (from ESP TX) |
| ESP TX | PC5 | U1TX (to ESP RX) |
| SW1 | PF4 | button |
| SW2 | PF0 | button |

## Build and flash

The project is set up for Code Composer Studio 12.8.1 with the TI ARM compiler
`ti-cgt-arm_20.2.7.LTS`. TivaWare DriverLib is included in `driverlib/` and
`inc/`.

1. Import the folder into CCS.
2. Set `WIFI_SSID` and `WIFI_PASSWORD` in `config.h`.
3. Build the project and flash it to the LaunchPad.
4. For debug output, open the ICDI serial port at 115200 8-N-1.

The Wi-Fi credentials are placeholders. A 2.4 GHz network is needed, since the
ESP8266 does not support 5 GHz.

## Usage

- Tilt left or right to move between the clock and the six apps.
- Tilt back to open an app's second screen. In SYNC, this starts the connection.
- Turn the device face down for 0.8 s to leave an app.
- SW1 short press = left, SW2 short press = right, SW1 long press = confirm,
  SW2 long press = back.

After a successful SYNC the screen shows `CONNECTED` and the clock is set.
If it fails, the screen shows `FAILED`; you can go back and try again. The
clock resets on power-off and needs SYNC to set it again.

## Main files

- `st7789.c`, `imu.c`: display and IMU drivers
- `esp_uart.c`, `esp_at.c`, `net_fetch.c`: Wi-Fi, AT commands and HTTP
- `ui.c`: page framework
- `page_sync.c`, `page_net.c`, `page_calendar.c`, `page_2048.c`, `aquarium.c`:
  app pages
- `clock.c`, `buttons.c`, `timer_tick.c`: support code

## Credits

- TivaWare Peripheral Driver Library from Texas Instruments, bundled under
  `driverlib/` and `inc/`.
- The ESP UART and AT command code is based on the course Lab 4 implementation.
- The ST7789 init values come from the display module vendor's example code.
- Project idea based on [Peng Zhihui's HoloCubic](https://github.com/peng-zhihui/HoloCubic).
