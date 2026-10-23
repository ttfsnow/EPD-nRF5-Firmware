## Supported Devices

Theoretically, all electronic shelf labels (ESL) based on `nrf51822` / `nrf51802` / `nrf52811` / `nrf52810` are supported.

Below are several adapted ESL driver boards.

### Laowu 4.2-inch ESL, Black & White Version

- MCU: nrf51822
- RAM: 16K
- ROM: 128K
- Driver: UC8176
- Pin Config: `0508090A0B0C0D`
- Wakeup Pin: `07`

![](images/1.jpg)

### Laowu 4.2-inch ESL, Black White Red 3-Color Version

- MCU: nrf51802
- RAM: 16K
- ROM: 256K
- Driver: UC8176
- Pin Config: `0A0B0C0D0E0F10`
- Wakeup Pin: `09`
- LED Pins: `03/04/05` (Three LEDs available, choose one to use)

![](images/2.jpg)

### Sifei 52810

- MCU: nrf52810
- RAM: 24K
- ROM: 192K

![](images/5.jpg)


### Hema/Alibaba 52811

- MCU: nrf52811
- RAM: 24K
- ROM: 192K
- Screen: 2.13 / 2.9 / 4.2 inch, three-color (BWR)
- EPD Driver: SSD1680-compatible (1bpp BWR, recommended); JD79668-compatible 2bpp variants also available
- Pin Config: `1413060504030207` (MOSI=0x14, SCLK=0x13, CS=0x06, DC=0x05, RST=0x04, BUSY=0x03, BS=0x02, EN=0x07)
- Wakeup Pin: none (`FF`)
- LED Pin: `12` (P0.18)
- EN Pin: `07` (P0.07, panel power control)
- Model ID (web console): `0x18` recommended (2.13 inch BWR, landscape counter-clockwise, plan E3); `0x17` = landscape clockwise, `0x16` = portrait baseline; `0x12`~`0x15` = JD79668 2bpp fallbacks (128x250 RAM / 122 visible)

> **2.13 inch BWR variant notes:**
> - The panel is 122x250 portrait (128-byte RAM rows); the tag mounts it landscape, so recommended model `0x18` / `0x17` render landscape directly. With `0x16` (portrait) the content appears rotated 90 degrees — rotate your image beforehand if you need a landscape layout.
> - Recommended models use the SSD1680 command set with 1bpp BWR data (canvas `2.13 (250x122)` in the web console). If the screen stays blank, try the JD79668-compatible 2bpp models `0x12`~`0x15`: select dither mode `threeColor2bpp` and canvas `2.13 (128x250)`.
> - Refresh timing of the 2bpp models: init sends PSR/CDI/0xE9/TRES only (no power-on); every refresh sends PON first and appends a `0x00` byte after DRF.

![](images/6.jpg)