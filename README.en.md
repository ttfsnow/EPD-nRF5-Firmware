# TTF E-Paper Assistant · E-Paper Calendar / Price Tag Firmware

[中文](README.md) | **English**

Low-power e-paper firmware based on the Nordic nRF5 series: displays a calendar (lunar dates, solar terms, statutory holidays and make-up workdays), clock, to-do lists / class schedules; supports image upload over Bluetooth, price tag templates and image slideshow, and lets you switch screen model, pins and color mode online through the web host tool.

- Supported MCUs: `nRF51822` / `nRF51802` / `nRF52811` / `nRF52810`
- Supported drivers: `UC81xx` series, `SSD16xx` series, `JD7966x` series (black & white / tri-color / quad-color)
- Custom pin mapping, sleep / wake-up, Bluetooth OTA upgrade

> **Online host tool**: <https://epd.ttfde.top/> (Web Bluetooth, Chrome / Edge required)
>
> **tsl0922 host tool**: <https://epdiy.cn/> (this firmware is also compatible with the original tsl0922 web host tool)
>
> **Source repository**: <https://gitee.com/ttfsnow/epd-n-rf5-firmware> (Gitee)

![4.2" tri-color e-paper calendar](docs/images/3.jpg)
![4.2" calendar-clock combined mode (real hardware)](docs/images/11.jpg)
![Price tag display modes: clock / calendar / custom graphics](docs/images/0.png)

---

## Key Features

| Feature             | Description                                                                                                                                                                                                                                                              |
| ------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Calendar            | Monthly calendar + lunar dates + solar terms + statutory holidays and make-up workdays, auto-refreshes daily at midnight                                                                                                                                                |
| Clock               | Large digital time; models supporting partial refresh update every minute with partial refresh (only changed strokes are driven); the first frame / top of the hour / time sync / mode switch triggers a full refresh to clear ghosting. See "Screen Models & Pins" for supported models |
| Calendar + Clock (4.2") | New combined mode: left side shows a widened monthly calendar (weekday header + large dates + lunar date / festivals / holiday adjustments / rounded highlight for today); right side top shows hardware ID and battery level (aligned with the weekday row), below that the red year-month-day, weekday + temperature, large digital time; bottom shows two columns × three rows for sexagenary cycle & week number / lunar month & day / solar term countdown. Supports 4.2" `0x01/0x02/0x03/0x04`, also with per-minute partial refresh and hourly full refresh |
| Image transfer      | Bluetooth image upload with multiple dithering algorithms, freehand drawing, text, rotate / crop / scale                                                                                                                                                                |
| Templates           | Built-in to-do list, class schedule, business card, WiFi connection and QR code templates; fill in variables for live preview, generate to canvas then send                                                                                                               |
| Price tag templates | Host generates product name / price / barcode layouts, one-click push to price tags                                                                                                                                                                                      |
| Image slideshow     | Push multiple images online from the host and loop at a set interval                                                                                                                                                                                                     |
| Online screen switch | Select screen model and pins in the web page; saved to the device and kept across power cycles                                                                                                                                                                          |
| Power saving        | Auto sleep after refresh (models supporting partial refresh keep the panel powered in clock mode for per-minute partial refresh); the LED is lit only while Bluetooth is connected                                                                                      |

---

## Build (Keil MDK)

The firmware is split into two Keil projects by screen size (they share the same source tree, isolated by compile macros):

- **Large / medium screen project**: `Keil/EPD-nRF52.uvprojx` (macro `EPD_FW_LARGE`)
  - Supports 4.2 / 5.83 / 7.5 inch (`0x01`–`0x11`)
  - Default model: `0x02` (4.2" tri-color SSD1619)
  - Output directory: `Keil/_build_nRF52/` (`EPD-nRF52-full.hex`, `EPD-nRF52.hex`, `EPD-nRF52-ota.zip`)
- **Small screen project**: `Keil/EPD-nRF52-Small.uvprojx` (macro `EPD_FW_SMALL`)
  - Supports 2.13" (`0x16/0x17/0x18/0x57`) and 2.9" (`0x40`–`0x46`)
  - Default model: `0x18` (2.13" tri-color SSD1680 landscape counter-clockwise, unchanged)
  - Output directory: `Keil/_build_nRF52_small/` (`EPD-nRF52-Small-full.hex`, `EPD-nRF52-Small.hex`, `EPD-nRF52-Small-ota.zip`)

Build steps:

1. Install Keil MDK 5.36 and the Nordic `nRF_DeviceFamilyPack`; open the `.uvprojx` matching your screen size
2. For daily development use Target `nRF52811_xxAA` (application firmware, F7 to build / F8 to download); `flash_softdevice` is the S112 7.3.0 SoftDevice, needed once on a new board or after a full chip erase — **do not build it**
3. The `*-full.hex` output contains **SoftDevice + Bootloader + application + parameter area**, so one flash is enough; `-ota.zip` is for Bluetooth OTA
4. For a release, update both version numbers in sync (use the actual value in code; both must match), otherwise OTA will be rejected by the version check: `APP_VERSION` in `EPD/EPD_service.h` and `fw_ver` in `tools/make-ota-nrf52.bat` (both are currently `0x24`)

---

## Flashing

Tools: J-Link (recommended) or DAPLink; Hema price tags need an adapter board or a pogo-pin probe.

**Route A (recommended, all-in-one)**

1. Create a project in JFlash and select chip `nRF52811_xxAA`
2. `Erase Chip` → `Program & Verify`, flashing `EPD-nRF52-full.hex`
3. Power cycle; the LED blinks once and the firmware starts

**Route B (without bootloader)**

1. `Erase Chip`
2. Flash `SDK/17.1.0_ddde560/components/softdevice/s112/hex/s112_nrf52_7.3.0_softdevice.hex`
3. Flash `Keil/_build_nRF52/EPD-nRF52.hex`

**Bluetooth OTA**:

- Web host tool: after connecting the device, go to "Device → Bluetooth OTA Upgrade" and select the matching `EPD-nRF52-ota.zip` (large/medium screens) or `EPD-nRF52-Small-ota.zip` (small screens), click "Start Upgrade", and wait for the device to enter DFU and reboot automatically as prompted.
- Alternatively, use nRF Connect on your phone → connect to the device → DFU → select the matching `-ota.zip`.
- Both firmware builds share the same bootloader and flash layout but support different models — **do not flash an OTA package across firmware types**.

> If flashing fails or verification fails, it is usually a contact issue: lower the J-Link speed to 1000 kHz or 500 kHz and try again.

---

## Host Tool Usage (Web Version)

**Online version**: open <https://epd.ttfde.top/> directly (in a browser supporting Web Bluetooth, such as Chrome / Edge).

> Compatibility note: this firmware also works with the web host tool of the original [tsl0922/EPD-nRF5](https://github.com/tsl0922/EPD-nRF5) at <https://epdiy.cn/>; use whichever you prefer.

**Local run**: the host tool is a pure front-end page; Web Bluetooth requires the page to be opened over https or localhost:

```bash
cd html
python -m http.server 8000
# open http://localhost:8000 in your browser
```

The UI has three tabs: **Content** (with three sub-tabs: Image / Template / Price Tag), **Display**, and **Device**. All screenshots below use the Hema 2.13" tri-color price tag as an example.

### Connecting and selecting a model (required the first time)

Click "Connect Device" in the upper right and select `NRF_EPD_xxxx`. The device card on the left shows the name, model, firmware version, MTU and battery voltage.

In "Device → Screen Model", choose according to your hardware; **for the Hema 2.13" tri-color price tag select "SSD1680 · Landscape CCW ★ Recommended"**, then click "Apply Model / Pins". The model is written to device flash and survives power loss. The same page also lets you change the pin string, transfer parameters (MTU, acknowledgment interval), and perform device operations such as reboot / sleep / clear configuration.

![Host tool · Device tab: screen model, pins and transfer settings](docs/images/9.png)

### Calendar / Clock

On the "Display" tab, pick the first day of the week (Sunday / Monday…), then click "Calendar Mode" or "Clock Mode" and the device redraws using the current time; the four 4.2" screens (`0x01/0x02/0x03/0x04`) also offer a "Calendar Clock" button for the combined calendar + clock mode (full monthly calendar and large time on one screen, with complete information from both the calendar and clock modes, plus per-minute partial refresh). Below is **Time Settings**: the time field defaults to the current time (any date/time can be set), and together with the display mode dropdown on the right, click "Sync to Selected Time" — useful for time calibration or for "setting" the time to a specific moment during a demo. For to-do lists and class schedules, go to "Content → Template", generate to canvas, then send.

![Host tool · Display tab: Calendar / Clock / Calendar Clock](docs/images/8.png)

### Image transfer

"Content → Image": select canvas size / screen model (one-to-one with the device model; the color mode follows automatically after switching), color mode and dithering algorithm; after importing an image you can draw freehand, add text, rotate and crop, then click "Send to Device".

![Host tool · Content tab: image and canvas editing (example shows a template generated to canvas)](docs/images/7.png)

### Other features

![Host tool · Template tab: to-do / class schedule / business card / WiFi / QR code](docs/images/10.png)

- **Templates** ("Content → Template"): inspired by the epdiy.cn template feature, with 5 built-in template types: to-do list, class schedule, business card, WiFi connection and QR code. After choosing a template, fill in the variables (the class schedule is a Monday–Friday × 8-period grid; prefix a to-do item with `x ` to show it as completed), with live preview on the right and buttons to fill defaults / clear variables. Click "Generate to Canvas" to jump to the "Image" tab, then click "Send to Device". Templates lay out automatically according to the canvas size of the current screen model; tri-color / quad-color screens use red accents automatically, while black & white screens fall back to black.
- **Price tag templates** ("Content → Price Tag"): 7 built-in layouts (Classic White / Promo Red Tag / Flash Price / Member Exclusive / Big Price / New Arrival / Minimal B&W); layouts scale to fill the canvas for any size (landscape or portrait). Thumbnails show sample data when the form is empty, live preview once filled, plus a "Fill Example" button; colored layouts require a tri-color or quad-color screen, and generation prompts you to switch color mode. Fill in product name, spec, price, original price, unit, barcode (Code39), promo text, etc., click "Generate to Canvas" — it jumps to the "Image" tab with the canvas — then click "Send to Device". Barcode width auto-scales with canvas width; on 2.13" (250×122) pixels are limited, so keep SKU to 6 digits or fewer, otherwise the barcode becomes too dense to scan.
- **Image slideshow** ("Content → Image → Image Slideshow"): select multiple images, set the interval in seconds, and click "Start Slideshow". The slideshow is pushed online by the host, so **the Bluetooth connection must stay active** (the Hema board has no external flash, so images cannot be stored on the device).

---

## FAQ

| Symptom                        | Cause / Fix                                                                                                                                        |
| ------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------- |
| Web page cannot find device    | Browser does not support Web Bluetooth (use Chrome / Edge); not opened via https / localhost; or the device is already asleep (power cycle it)    |
| LED does not light on power-up | Application is not running: confirm you flashed `full.hex`, or reflash SoftDevice + application via Route B                                        |
| Vertical stripes on screen     | Model / canvas size mismatch; reselect the model as described in "Host Tool Usage → Connecting and selecting a model"                              |
| Screen does not refresh at all | Model / canvas size mismatch: first click "Apply Model / Pins" again on the "Device" tab, then transfer the image; if it still fails, check wiring and model |
| Image upside down              | Swap `0x18` ↔ `0x17`                                                                                                                               |
| Image rotated 90°              | A portrait model (`0x16`) was selected                                                                                                             |
| Auto sleep after refresh       | Normal behavior (power-saving design); power cycle or connect the wake-up pin to refresh again                                                     |
| Price tag barcode won't scan   | SKU too long makes the barcode too dense; shorten it to 6 digits or fewer                                                                          |
| Image transfer is very slow    | Increase MTU (negotiated value on phone / PC), or check that `rle=1` appears in the notification                                                 |
| Calendar does not refresh      | Time must be synced first (clicking "Calendar Mode" syncs it)                                                                                      |
| Clock still full-refreshes every minute | Partial refresh is not enabled for the current model: on 4.2" only `0x01/0x03` (UC8176) and `0x02/0x04` (SSD1619) support it; other models still full-refresh |
| Red turns black during partial refresh on tri-color screens | On 4.2" tri-color screens partial refresh borrows the red RAM to store the old frame, so per-minute partial refresh renders in black & white; hourly full refresh is still tri-color |
| Calendar Clock mode unavailable | This mode only supports 4.2" `0x01/0x02/0x03/0x04`; for other models use Calendar / Clock mode, and make sure the matching new firmware is flashed |

---

## Screen Models & Pins

The IDs in "Device → Screen Model" of the web host tool correspond one-to-one with `epd_model_id_t` in `EPD/EPD_driver.h`:

| Size / Resolution                 | Models & Notes                                                                                                                                                                                              |
| --------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **2.13"** 128×250                 | **`0x18` Hema price tag · Landscape (CCW) ★ Recommended**; `0x17` landscape (CW, use when the image is upside down); `0x16` portrait baseline; `0x57` SSD16xx 240×360 tri-color — all based on the SSD1680 / SSD16xx command family |
| **2.9"** 128×296                  | `0x44` tri-color / `0x45` B&W (SSD1680); `0x40` tri-color / `0x41` B&W (SSD1675); `0x42` tri-color / `0x43` B&W (UC8151); `0x46` B&W (SSD1608, single RAM); all use landscape 296×128 layout with the compact 2.13" layout |
| **4.2"** 400×300                  | `0x01` B&W / `0x03` tri-color (UC8176); `0x04` B&W / `0x02` tri-color (SSD1619); `0x05` quad-color (B&W/red/yellow, JD79668)                                                                              |
| **5.83"** 600×448 / 648×480       | `0x0f` B&W / `0x0e` tri-color (UC8159, low-res); `0x11` B&W / `0x10` tri-color (UC8179); `0x0d` quad-color (B&W/red/yellow, JD79665)                                                                       |
| **7.5"** 800×480 / 640×384 / 880×528 | `0x06` B&W / `0x07` tri-color (UC8179); `0x0c` quad-color (B&W/red/yellow, JD79665); `0x08` B&W / `0x09` tri-color (UC8159, low-res); `0x0a` B&W / `0x0b` tri-color (SSD1677, HD)                 |

> The 2.13" tri-color screen is a **122×250 portrait panel** (mounted sideways in the Hema price tag housing), and the panel RAM width is 128. In landscape orientation, the extra 6 columns fall on one edge of the screen (top or bottom depending on rotation direction) and are invisible; leave a few pixels of margin when composing. The 2.9" panel is 128×296 portrait with all 128 columns visible; the firmware lays it out as landscape 296×128 (270°), so choose `296×128` (2.9" option) for canvas / image transfer in the host tool and it rotates automatically when sending.

**Models supporting partial refresh in clock mode:**

- 2.13" SSD1680: `0x18` (landscape CCW, recommended)
- 2.9": `0x44` / `0x45` (SSD1680), `0x40` / `0x41` (SSD1675), `0x42` / `0x43` (UC8151), `0x46` (SSD1608 B&W)
- 4.2" SSD1619: `0x04` (B&W), `0x02` (tri-color)
- 4.2" UC8176: `0x01` (B&W), `0x03` (tri-color)

For the models above, in clock mode / the 4.2" Calendar Clock combined mode: the first frame after entering, the top of each hour, time sync and mode switches trigger a full refresh; every other minute uses two-frame differential partial refresh, keeping the panel powered between partial refreshes. 4.2" tri-color models (`0x02` / `0x03`) and 2.9" tri-color models render in black & white during per-minute partial refresh (red elements participate in the diff as black), while the hourly full refresh is still tri-color; long-term partial refresh on tri-color screens may accelerate ghosting / aging, so switch to black & white models if that is a concern. All other models (such as `0x05` quad-color JD79668, 5.83" / 7.5") still full-refresh every minute in clock mode and do not support the 4.2" combined calendar-clock UI.

### Default Pins (nRF52811 Hema Board)

The default configuration at the top of `EPD/EPD_service.c`, in the order **MOSI, SCLK, CS, DC, RST, BUSY, BS, Model, Wake-up, LED, EN**:

```c
#define EPD_CFG_52811 {0x14, 0x13, 0x06, 0x05, 0x04, 0x03, 0x02, 0x18, 0xFF, 0x12, 0x07}
```

That is: MOSI=P0.20, SCLK=P0.19, CS=P0.06, DC=P0.05, RST=P0.04, BUSY=P0.03, BS=P0.02, LED=P0.18, EN=P0.07; default model `0x18` (Hema price tag · Landscape (CCW) ★ Recommended), no wake-up pin. On first power-up (when no configuration record exists) it already renders in 2.13" landscape, so no reconfiguration in the host tool is needed.

> When changing boards or screens, you can change the pins in "Device → Pins" on the web page, or change the defaults here.

---

## Directory Structure

```
EPD-nRF5/
├─ EPD/            Screen drivers (EPD_driver.c/h, UC81xx.c, SSD16xx.c, EPD_config.c/h, EPD_service.c/h, EPD_flash.c/h)
├─ GUI/            Calendar / clock / list UI (Adafruit_GFX + u8g2 fonts + lunar calendar)
├─ html/           Web host tool (index.html + css + js, Web Bluetooth)
├─ Keil/           Keil projects: EPD-nRF52.uvprojx (large/medium screens), EPD-nRF52-Small.uvprojx (2.13/2.9 small screens), DFU-nRF52.uvprojx (DFU); plus EPD-nRF51.uvprojx / DFU-nRF51.uvprojx (nRF51 version) and Listings/
├─ SDK/            Nordic SDK 17.1.0 (S112 SoftDevice)
├─ tools/          OTA packaging scripts, bootloader, nrfutil
├─ docs/           Documents, screen materials, images
├─ main.c          Entry point: Bluetooth, timers, scheduling
└─ emulator.c      Windows emulator (UI preview without flashing)
```

---

## Communication Protocol (for Secondary Development)

BLE service `62750001-...`, write characteristic `62750002-...`, version characteristic `62750003-...`.

| Command                    | Value             | Description                                                                                           |
| -------------------------- | ----------------- | ----------------------------------------------------------------------------------------------------- |
| `SET_PINS`                 | `0x00`            | Set pins: MOSI / SCLK / CS / DC / RST / BUSY / BS (7 required), optional EN (8th byte)               |
| `INIT`                     | `0x01`            | Initialize; argument is the model ID (omitted: use stored model)                                      |
| `CLEAR`                    | `0x02`            | Clear screen                                                                                          |
| `SEND_CMD` / `SEND_DATA`   | `0x03` / `0x04`   | Write screen registers directly                                                                       |
| `REFRESH`                  | `0x05`            | Refresh                                                                                               |
| `SLEEP`                    | `0x06`            | Put screen to sleep                                                                                   |
| `SET_TIME`                 | `0x20`            | Timestamp + time zone + mode (0 Image / 1 Calendar / 2 Clock / 3 To-do / 4 Class schedule / 5 4.2" Calendar Clock) |
| `SET_WEEK_START`           | `0x21`            | First day of the week (0 = Sunday)                                                                    |
| `WRITE_IMG`                | `0x30`            | Image data (RLE supported)                                                                            |
| `SET_LIST`                 | `0xA0`            | To-do / class schedule text: `[off_hi, off_lo, data…]`, `FF FF` to commit                             |
| `SLOT`                     | `0xA1`            | External flash slot read/write (the Hema board has no external flash, rarely needed)                 |
| `SET_CONFIG`               | `0x90`            | Write full configuration package                                                                      |
| `SYS_RESET` / `SYS_SLEEP`  | `0x91` / `0x92`   | Reboot / sleep                                                                                        |
| `CFG_ERASE`                | `0x99`            | Clear configuration and reboot                                                                        |

The device reports via notifications: `mtu=<n> rle=1`, `t=<timestamp>`, `v=<voltage>`.

---

## Secondary Development

**Adding a screen** (three steps):

1. `EPD/EPD_driver.h`: add an ID to `epd_model_id_t`
2. `EPD/UC81xx.c` or `EPD/SSD16xx.c`: define `epd_model_t` (size, colors, IC)
3. `EPD/EPD_driver.c`: add an `extern` declaration and add it to `epd_models[]`, then add an option in `html/index.html`

**Changing the UI**: `GUI/GUI.c`. Small landscape screens with width ≥200 and height <160 automatically use `compact_layout()`.

**Emulator** (preview without flashing): install MinGW, run `make` in the project root, then run `emulator.exe`.

---

## Source Code

- Gitee: <https://gitee.com/ttfsnow/epd-n-rf5-firmware> (main repository, fast access in China)

---

## Credits

- [tsl0922/EPD-nRF5](https://github.com/tsl0922/EPD-nRF5) — the foundation for this firmware's secondary development
- [ZinggJM/GxEPD2](https://github.com/ZinggJM/GxEPD2)
- [waveshareteam/e-Paper](https://github.com/waveshareteam/e-Paper)
- [atc1441/ATC_TLSR_Paper](https://github.com/atc1441/ATC_TLSR_Paper)
