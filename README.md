# HoloCubic

Final project for Embedded Systems (EIE331 D2).

**Authors:** Liu Haoxuan and Xiao Weixiang

HoloCubic is a small desktop ornament that shows a clock, weather and several
mini apps inside a 30 x 30 x 30 mm beam-splitter prism. The 1.54 inch display
is mounted below the prism, and its image is reflected so that it appears to
float in the glass. The device has no touch screen; pages and apps are
controlled by tilting the board.

The firmware runs on a TM4C123G LaunchPad and uses an ST7789 240 x 240 display,
an MPU6050 accelerometer and an ESP-01S ESP8266 module for Wi-Fi. The project is
written in C and built with Code Composer Studio. TivaWare DriverLib is included
in the repository.

## Features

### Clock

- The clock is the home page and is not one of the six app pages.
- Hours and minutes are drawn with large seven-segment digits. The colon
  blinks.
- The page also shows the date, weekday and a seconds progress bar.
- The clock is kept in software and supports leap years. After power-up it
  starts at 2026-12-08 20:00 until SYNC sets the time from the network.

### SYNC

- SYNC is the only page that starts a network request.
- With the ESP-01S in AT command mode, the board joins the Wi-Fi network in
  `config.h` and opens a TCP connection to `api.open-meteo.com`.
- One HTTP GET request returns the current temperature, humidity and weather
  code, plus three days of daily weather data (weather code, maximum and minimum
  temperature). The time comes from the HTTP `Date` header and is converted from
  GMT to UTC+8.
- The fetched data is stored in `net_fetch.c`. The WEATHER page reads the same
  result, so it does not use the ESP-01S itself.
- The cover page shows `CONNECT?`. Tilting back starts the connection and shows
  `CONNECTING`. On success the clock is updated and the screen shows
  `CONNECTED` with the sync date and time. On failure it shows `FAILED` with a
  `Check ESP and WiFi` hint, and the user can go back and retry.
- The network request is blocking and usually takes 10 to 20 seconds.
- After a successful sync, SYNC does not start another request until the board
  is restarted.

### WEATHER

- WEATHER only displays the data fetched by SYNC.
- The first view shows the current weather icon, temperature, humidity, date and
  a short weather tip.
- The next two views show the forecast for tomorrow and the day after: weather
  icon, maximum temperature and date. Left and right tilts change the view.
- If SYNC has not run yet, the page shows `No data` and `Run Sync first`.

### CALENDAR

- The app has a cover page and a month view.
- The month view shows the Gregorian year and month, today's date, the lunar
  year, Chinese weekday headings and a 6 x 7 day grid. The current day is
  highlighted.
- The lunar date and lunar festival, when there is one, are shown below the
  grid. Lunar calendar conversion is done in `ext_lunar.c`; a small 16 x 16
  Chinese font is stored in `ext_font_cn.c`.
- In the month view, left and right tilts change the month. Shaking the board
  returns to the current month. Turning the board face down goes back to the
  cover.

### 2048

- The app has a cover page and a 4 x 4 game board. A new game starts after a
  3-2-1 countdown.
- Tilt left or right to slide the tiles left or right. Tilt forward to slide
  down and tilt back to slide up.
- The current score is shown at the top. `WIN` appears when a 2048 tile is made.
  If no move is possible, `LOSER` and the final score are shown.
- Inside the game, tilt back is used as the up move, so use the face-down
  gesture to return to the 2048 cover. After the game over screen has been
  shown for at least 1.5 seconds, tilt back returns to the cover.

### AQUARIUM

- The app has a cover page and an animated tank.
- The tank contains three pixel-art fish and eight bubbles. The fish swim around
  and turn, and their sprites bend while moving.
- Left, right, up/down and confirm gestures are ignored while the tank is
  running. Face down returns to the cover.

### ABOUT

- ABOUT has three subpages.
- The first page shows the `HOLO CUBIC` logo and version `V1.0`.
- The second page shows the course, the project date and the two authors.
- The third page shows live MPU6050 values (`AX`, `AY`, `AZ`) and the last
  detected gesture event.
- Left and right tilts change the subpage. Face down returns to the ABOUT cover.

## Hardware

| Part | Notes |
|---|---|
| TM4C123G LaunchPad | TM4C123GH6PM, Cortex-M4F, 256 KB Flash / 32 KB SRAM |
| ST7789 1.54 inch | 240 x 240 display, SPI3 at 20 MHz |
| MPU6050 (GY-521) | I2C1, address 0x68 |
| ESP-01S (ESP8266) | UART1, 115200 baud, stock AT firmware |
| Beam-splitter prism | 30 x 30 x 30 mm, sits on top of the display |
| Debug UART | UART0 through the LaunchPad ICDI virtual COM port |

### Pin map

| Signal | MCU pin | Notes |
|---|---|---|
| LCD SCLK | PD0 | SSI3CLK |
| LCD MOSI | PD3 | SSI3TX |
| LCD CS | PB1 | active low |
| LCD DC | PC6 | high = data |
| LCD RES | PE5 | active low |
| LCD BLK | PE4 | backlight, PWM0 |
| IMU SCL | PA6 | I2C1 clock |
| IMU SDA | PA7 | I2C1 data |
| ESP RX | PC4 | U1RX, receives data from the ESP TX pin |
| ESP TX | PC5 | U1TX, sends data to the ESP RX pin |
| Debug UART RX | PA0 | U0RX, ICDI virtual COM port |
| Debug UART TX | PA1 | U0TX, ICDI virtual COM port |
| SW1 | PF4 | button, active low |
| SW2 | PF0 | button, active low; PF0 is unlocked in `buttons.c` |

### Hardware notes

- The MPU6050 AD0 pin is tied to GND, so the I2C address is 0x68.
- The display image is mirrored vertically because the prism reflects it.
  `ST7789_MADCTL_VALUE` is set to `0x80`, and `ST7789_SetWindow()` uses an
  80-row offset.
- The MPU6050 is mounted upside down under the prism. The Z-axis sign is
  corrected with `IMU_SIGN_AZ = -1` in `imu.c`.
- The ESP-01S uses 3.3 V and shares ground with the LaunchPad. UART1 on PC4 and
  PC5 is used instead of the default UART1 pins because PB1 is the LCD chip
  select.
- On power-up the firmware prints the reset cause and IMU status to UART0. The
  MPU6050 is zero-calibrated at start-up; keep the device level and still during
  this short calibration.

## Controls

The main input is the tilt of the board. The two LaunchPad buttons can be used
for the same actions when testing on a desk.

| Action | Tilt | Button |
|---|---|---|
| Previous page | tilt left | SW1 short press |
| Next page | tilt right | SW2 short press |
| Confirm / open app | tilt back | SW1 long press (700 ms) |
| Back | face down for 0.8 s | SW2 long press (700 ms) |

- On the clock page, only left and right are used. They enter the first or last
  app page. From either end of the app order, tilting outward returns to the
  clock.
- On an app cover page, tilt back enters the app. Left and right change the app.
  In the second view, face down normally returns to the cover. The SYNC
  CONNECTED page has only one view; use left or right to switch to another app.
- Some apps use the tilt directions themselves. 2048 uses all four directions
  to move tiles, so the face-down gesture is used to leave the game. CALENDAR
  uses left and right to change months. AQUARIUM ignores tilt while the tank is
  running.
- The board recognizes left, right, forward/back and face-down gestures. It also
  recognizes a shake gesture on the CALENDAR page.

## Gesture detection

The MPU6050 is sampled every 50 ms. The main gesture detector in `imu.c` uses
the following values:

| Item | Value |
|---|---|
| Low-pass filter | `filtered = (3 * old + new) / 4` |
| Left/right and forward/back tilt | more than 3000 counts (about 10.5 degrees) for 3 samples |
| Re-arm after a tilt | triggered axis drops below 2600 counts (about 9.1 degrees) |
| Cooldown between events | 300 ms |
| Tilt back / confirm | X axis above 6000 counts (about 21.5 degrees) for 2 samples |
| Face down | Z axis below -8000 counts for 800 ms |
| Level after face down | Z axis above 10000 counts for 300 ms before the next trigger |

The CALENDAR page also polls the shake detector in `ext_gesture.c`. A shake is
4 rapid samples within 400 ms, followed by an 800 ms cooldown.

At start-up, after an 800 ms wait, the IMU calibration takes 64 samples at
10 ms intervals. The calibration is skipped if the X or Y range moves by more
than 3000 counts during the sample window.

## Build and flash

Requirements:

- Code Composer Studio 12.8.1
- TI ARM compiler `ti-cgt-arm_20.2.7.LTS`
- TM4C123G LaunchPad with the on-board ICDI debugger
- ST7789, MPU6050 and ESP-01S connected as shown above
- ESP-01S with AT firmware at 115200 baud

Steps:

1. Import the repository folder into CCS as an existing CCS project.
2. Open `config.h` and set `WIFI_SSID` and `WIFI_PASSWORD`.
3. Build the project.
4. Connect the LaunchPad, start a debug session and run the firmware.
5. For debug output, open the ICDI serial port at 115200, 8 data bits, no
   parity and 1 stop bit.

TivaWare DriverLib is already included in `driverlib/` and `inc/`, so it does
not need to be installed separately. The project uses the TI ARM compiler
configured in `.cproject`. Only a 2.4 GHz Wi-Fi network can be used, because the
ESP8266 does not support 5 GHz.

The firmware prints debug messages on UART0. After a successful start, the last
boot message is `[UI] ready, enter loop`. Button presses and detected gestures
are also printed with `[KEY]` and `[IMU]` prefixes.

## Configuration

- `config.h`: Wi-Fi SSID and password, debug UART selection, ESP UART selection
  and network timeouts. The Wi-Fi values are placeholders:

```c
#define WIFI_SSID       "YOUR_WIFI_SSID"
#define WIFI_PASSWORD   "YOUR_WIFI_PASSWORD"
```

- `net_fetch.c`: Open-Meteo host and request path. The current request uses
  latitude 22.20 and longitude 113.54. There is no API key. Change these values
  to use another location.
- `st7789.c`: display transfer mode and SPI clock. `ST7789_USE_BITBANG = 0`
  selects hardware SPI3 at 20 MHz. Set it to 1 to use bit-banged SPI when
  checking display wiring.
- `imu.c`: accelerometer sign, gesture thresholds, filter and sample interval.
- `ext_cfg.h`: network buffers and timeouts, shake detection, and the extended
  tilt/flick settings.

## Firmware structure

| File(s) | Role |
|---|---|
| `main.c` | Initialisation and main loop; converts button and IMU input into UI events |
| `ui.c` | Page table, page switching, view groups, clock and ABOUT pages |
| `clock.c` | Software clock, date conversion and weekday names |
| `st7789.c` | Display driver, drawing helpers, backlight PWM and font output |
| `imu.c` | MPU6050 driver and main gesture detection |
| `ext_gesture.c` | Shake detection for the CALENDAR page |
| `buttons.c` | Debounced SW1/SW2 input and PF0 unlock |
| `esp_uart.c`, `esp_at.c` | ESP-01S UART ring buffer and AT command layer |
| `net_fetch.c` | HTTP request and JSON parsing; stores weather and sync time |
| `page_sync.c` | SYNC page |
| `page_net.c` | WEATHER page |
| `page_calendar.c` | CALENDAR page |
| `page_2048.c`, `game2048.c` | 2048 page and game logic |
| `aquarium.c`, `aquarium_bg.c` | AQUARIUM animation and background image |
| `ext_lunar.c`, `ext_font_cn.c`, `ext_cn_text.h` | Lunar calendar conversion and Chinese font data |
| `timer_tick.c`, `delay.c` | 1 ms system tick and delay functions |
| `debug_uart.c` | UART0 debug output |
| `font5x7.c` | 5 x 7 ASCII font |
| `driverlib/`, `inc/` | TivaWare Peripheral Driver Library |
| `docs/`, `preview/` | Development notes and UI preview images |

The UI page table is `s_pages[]` in `ui.c`. Each entry gives the page name, an
enter function, an update function and an optional event handler. The clock is
drawn separately as the home page.

## Notes

- There is no RTC or backup battery. The clock starts at 2026-12-08 20:00 on
  every power-up until SYNC runs again.
- SYNC blocks the main loop while the ESP-01S is connecting and while the HTTP
  response is being received. The page does not redraw during this time.
- Weather data is kept in RAM. After a successful sync, SYNC does not fetch new
  data again until the board is restarted.
- The CALENDAR page uses Chinese characters for the weekday headings and lunar
  date. The other pages use English text.
- The displayed image is mirrored by hardware in the display controller because
  the image seen through the prism is reflected.

## Credits

- TivaWare Peripheral Driver Library from Texas Instruments, bundled under
  `driverlib/` and `inc/`.
- The UART ring buffer and AT command code in `esp_uart.c` and `esp_at.c` are
  based on the course Lab 4 implementation.
- The ST7789 power-on register values come from the ZJY154T-PG04 display module
  example code. The transport layer and drawing functions are in `st7789.c`.
- The project idea is based on the open-source
  [HoloCubic](https://github.com/peng-zhihui/HoloCubic) project.
