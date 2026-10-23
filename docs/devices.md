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
- EPD Driver: JD79668 (2bpp)
- Pin Config: `14130605040302` (MOSI=0x14, SCLK=0x13, CS=0x06, DC=0x05, RST=0x04, BUSY=0x03, BS=0x02)
- Wakeup Pin: none (`FF`)
- LED Pin: `12` (P0.18)
- EN Pin: `07` (P0.07, panel power control)
- Model ID (web console): `0x12` (2.13 inch, 128x250 RAM / 122 visible)

> **2.13 inch BWR variant notes:**
> - The panel is 122x250 portrait (128-byte RAM rows); the tag mounts it landscape, so content appears rotated 90 degrees. Rotate your image beforehand if you need a landscape layout.
> - Data format is 2bpp (same as JD79668): select dither mode `threeColor2bpp` and canvas `2.13 (128x250)` in the web console.
> - Refresh timing: init sends PSR/CDI/0xE9/TRES only (no power-on); every refresh sends PON first and appends a `0x00` byte after DRF.

![](images/6.jpg)