#ifndef __EPD_DRIVER_H__
#define __EPD_DRIVER_H__

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "EPD_config.h"
#include "nrf_delay.h"
#include "nrf_gpio.h"
#include "nrf_log.h"

#define EPD_DEBUG(fmt, ...) NRF_LOG_DEBUG("EPD: " fmt "\r\n", ##__VA_ARGS__)

// UC81xx commands
enum {
    UC81xx_PSR = 0x00,    // Panel Setting
    UC81xx_PWR = 0x01,    // Power Setting
    UC81xx_POF = 0x02,    // Power OFF
    UC81xx_PFS = 0x03,    // Power OFF Sequence Setting
    UC81xx_PON = 0x04,    // Power ON
    UC81xx_PMES = 0x05,   // Power ON Measure
    UC81xx_BTST = 0x06,   // Booster Soft Start
    UC81xx_DSLP = 0x07,   // Deep sleep
    UC81xx_DTM1 = 0x10,   // Display Start Transmission 1
    UC81xx_DSP = 0x11,    // Data Stop
    UC81xx_DRF = 0x12,    // Display Refresh
    UC81xx_DTM2 = 0x13,   // Display Start transmission 2
    UC81xx_LUTC = 0x20,   // VCOM LUT (LUTC)
    UC81xx_LUTWW = 0x21,  // W2W LUT (LUTWW)
    UC81xx_LUTBW = 0x22,  // B2W LUT (LUTBW / LUTR)
    UC81xx_LUTWB = 0x23,  // W2B LUT (LUTWB / LUTW)
    UC81xx_LUTBB = 0x24,  // B2B LUT (LUTBB / LUTB)
    UC81xx_PLL = 0x30,    // PLL control
    UC81xx_TSC = 0x40,    // Temperature Sensor Calibration
    UC81xx_TSE = 0x41,    // Temperature Sensor Selection
    UC81xx_TSW = 0x42,    // Temperature Sensor Write
    UC81xx_TSR = 0x43,    // Temperature Sensor Read
    UC81xx_CDI = 0x50,    // Vcom and data interval setting
    UC81xx_LPD = 0x51,    // Lower Power Detection
    UC81xx_TCON = 0x60,   // TCON setting
    UC81xx_TRES = 0x61,   // Resolution setting
    UC81xx_GSST = 0x65,   // GSST Setting
    UC81xx_REV = 0x70,    // Revision
    UC81xx_FLG = 0x71,    // Get Status
    UC81xx_AMV = 0x80,    // Auto Measurement Vcom
    UC81xx_VV = 0x81,     // Read Vcom Value
    UC81xx_VDCS = 0x82,   // VCM_DC Setting
    UC81xx_PTL = 0x90,    // Partial Window
    UC81xx_PTIN = 0x91,   // Partial In
    UC81xx_PTOUT = 0x92,  // Partial Out
    UC81xx_PGM = 0xA0,    // Program Mode
    UC81xx_APG = 0xA1,    // Active Progrmming
    UC81xx_ROTP = 0xA2,   // Read OTP
    UC81xx_CCSET = 0xE0,  // Cascade Setting
    UC81xx_PWS = 0xE3,    // Power Saving
    UC81xx_TSSET = 0xE5,  // Force Temperauture
};

// SSD16xx commands
enum {
    SSD16xx_GDO_CTR = 0x01,             // Driver Output control
    SSD16xx_GDV_CTRL = 0x03,            // Gate Driving voltage Control
    SSD16xx_SDV_CTRL = 0x04,            // Source Driving voltage Control
    SSD16xx_SOFTSTART = 0x0C,           // Booster Soft start Control
    SSD16xx_GSCAN_START = 0x0F,         // Gate scan start position
    SSD16xx_SLEEP_MODE = 0x10,          // Deep Sleep mode
    SSD16xx_ENTRY_MODE = 0x11,          // Data Entry mode setting
    SSD16xx_SW_RESET = 0x12,            // SW RESET
    SSD16xx_HV_RD_DETECT = 0x14,        // HV Ready Detection
    SSD16xx_VCI_DETECT = 0x15,          // VCI Detection
    SSD16xx_TSENSOR_CTRL = 0x18,        // Temperature Sensor Control
    SSD16xx_TSENSOR_WRITE = 0x1A,       // Temperature Sensor Control (Write to temperature register)
    SSD16xx_TSENSOR_READ = 0x1B,        // Temperature Sensor Control (Read from temperature register)
    SSD16xx_TSENSOR_WRITE_EXT = 0x1C,   // Temperature Sensor Control (Write Command to External temperature sensor)
    SSD16xx_MASTER_ACTIVATE = 0x20,     // Master Activation
    SSD16xx_DISP_CTRL1 = 0x21,          // Display Update Control 1
    SSD16xx_DISP_CTRL2 = 0x22,          // Display Update Control 2
    SSD16xx_WRITE_RAM1 = 0x24,          // Write RAM (BW)
    SSD16xx_WRITE_RAM2 = 0x26,          // Write RAM (RED)
    SSD16xx_READ_RAM = 0x27,            // Read RAM
    SSD16xx_VCOM_SENSE = 0x28,          // VCOM Sense
    SSD16xx_VCOM_SENSE_DURATON = 0x29,  // VCOM Sense Duration
    SSD16xx_PRGM_VCOM_OTP = 0x2A,       // Program VCOM OTP
    SSD16xx_VCOM_CTRL = 0x2B,           // Write Register for VCOM Control
    SSD16xx_VCOM_VOLTAGE = 0x2C,        // Write VCOM register
    SSD16xx_READ_OTP_REG = 0x2D,        // OTP Register Read for Display Option
    SSD16xx_READ_USER_ID = 0x2E,        // User ID Read
    SSD16xx_READ_STATUS = 0x2F,         // Status Bit Read
    SSD16xx_PRGM_WS_OTP = 0x30,         // Program WS OTP
    SSD16xx_LOAD_WS_OTP = 0x31,         // Load WS OTP
    SSD16xx_WRITE_LUT = 0x32,           // Write LUT register
    SSD16xx_READ_LUT = 0x33,            // Read LUT
    SSD16xx_CRC_CALC = 0x34,            // CRC calculation
    SSD16xx_CRC_STATUS = 0x35,          // CRC Status Read
    SSD16xx_PRGM_OTP_SELECTION = 0x36,  // Program OTP selection
    SSD16xx_OTP_SELECTION_CTRL = 0x37,  // Write OTP selection
    SSD16xx_USER_ID_CTRL = 0x38,        // Write Register for User ID
    SSD16xx_OTP_PROG_MODE = 0x39,       // OTP program mode
    SSD16xx_DUMMY_LINE = 0x3A,          // Set dummy line period
    SSD16xx_GATE_LINE_WIDTH = 0x3B,     // Set Gate line width
    SSD16xx_BORDER_CTRL = 0x3C,         // Border Waveform Control
    SSD16xx_RAM_READ_CTRL = 0x41,       // Read RAM Option
    SSD16xx_RAM_XPOS = 0x44,            // Set RAM X - address Start / End position
    SSD16xx_RAM_YPOS = 0x45,            // Set Ram Y- address Start / End position
    SSD16xx_AUTO_WRITE_RED_RAM = 0x46,  // Auto Write RED RAM for Regular Pattern
    SSD16xx_AUTO_WRITE_BW_RAM = 0x47,   // Auto Write B/W RAM for Regular Pattern
    SSD16xx_RAM_XCOUNT = 0x4E,          // Set RAM X address counter
    SSD16xx_RAM_YCOUNT = 0x4F,          // Set RAM Y address counter
    SSD16xx_ANALOG_BLOCK_CTRL = 0x74,   // Set Analog Block Control
    SSD16xx_DIGITAL_BLOCK_CTRL = 0x7E,  // Set Digital Block Control
    SSD16xx_NOP = 0x7F,                 // NOP
};

typedef enum {
    COLOR_BW = 1,
    COLOR_BWR = 2,
    COLOR_BWRY = 3,
} epd_color_t;

// EPD driver IC types
typedef enum {
    DRV_IC_UC8159 = 0x10,
    DRV_IC_UC8176 = 0x11,
    DRV_IC_UC8179 = 0x12,
    DRV_IC_SSD1619 = 0x20,
    DRV_IC_SSD1677 = 0x21,
    // SSD1680 兼容小屏 (命令同 SSD16xx, 初始化/清屏时序取自商用固件小屏版)
    DRV_IC_SSD1680 = 0x22,      // SSD1680 族, 初始化带寄存器配置 blob, 清屏走 0x46/0x47 自动写
    DRV_IC_SSD1680_ALT = 0x23,  // SSD1680 族变体: 边框 0x05, 窗口 X 偏移 +8
    DRV_IC_SSD1680_LUT = 0x24,  // SSD1680 族变体: 初始化写入整段自定义 LUT, 刷新走 0xC4, 单 RAM
    DRV_IC_JD79668 = 0x30,
    DRV_IC_JD79665 = 0x31,
    // JD79653 兼容小屏 (UC81xx 命令族): PSR/CDI 按颜色配置, TRES 3 字节, PTL 0x83 七字节窗口
    DRV_IC_JD79653 = 0x32,
} epd_drv_ic_t;

// Do not change the existing IDs!
typedef enum {
    UC8176_420_BW = 0x01,
    UC8176_420_BWR = 0x03,
    SSD1619_420_BWR = 0x02,
    SSD1619_420_BW = 0x04,
    JD79668_420_BWRY = 0x05,
    UC8179_750_BW = 0x06,
    UC8179_750_BWR = 0x07,
    UC8159_750_LOW_BW = 0x08,
    UC8159_750_LOW_BWR = 0x09,
    SSD1677_750_HD_BW = 0x0a,
    SSD1677_750_HD_BWR = 0x0b,
    JD79665_750_BWRY = 0x0c,
    JD79665_583_BWRY = 0x0d,
    UC8159_583_LOW_BWR = 0x0e,
    UC8159_583_LOW_BW = 0x0f,
    UC8179_583_BWR = 0x10,
    UC8179_583_BW = 0x11,
    // JD79668 128x250 (2.13寸) Black/White/Red, 盒马/阿里三色价签 (nRF52811)
    // RAM 宽度 128 (可见 122), 数据为 2bpp 打包, 时序同 JD79668
    JD79668_213_FALLBACK = 0x12,
    // 以下为 2.13寸 128x250 三色的候选初始化方案, 用于实测挑选(初始化命令取自商用固件)
    JD79668_213_MINI = 0x13,  // 最简: PSR=0F 29 / CDI=37 / E9=01
    JD79668_213_FULL = 0x14,  // 4D / PSR / CDI / PWR / PFS / BTST(7B) / TCON / PLL / E7 / E3 / B4 / B5 / E9
    JD79668_213_ALT = 0x15,   // 4D / PSR=0F 09 / CDI / PWR(6B) / PFS / BTST(7B) / TSE / TCON / PLL / GSST / E7 / E3 / E0 / B4 / B5 / E9
    // SSD1680/SSD1675 128x250 (2.13寸) Black/White/Red, 1bpp 双 RAM 方案(若非 UC81xx 系列则用这个)
    SSD1680_213_PORTRAIT = 0x16,       // 不旋转(基线, 与最早验证通过的版本一致)
    SSD1680_213_LANDSCAPE_CW = 0x17,   // 横屏: 顺时针 90°
    SSD1680_213_LANDSCAPE_CCW = 0x18,  // 横屏: 逆时针 90°

    // ============ 以下小屏型号取自商用固件 v1.10 小屏版 (demo/EPD-nRF52811-small.hex), 编号与其保持一致 ============
    // JD79668 兼容 2bpp 三色 (FULL 初始化方案, 同 0x14)
    JD79668_266_FULL = 0x50,   // 2.66寸 152x296 三色
    JD79668_266_FULL_B = 0x55, // 2.66寸 152x296 三色 (备选)
    JD79668_290_FULL = 0x52,   // 2.9寸 128x296 三色
    // JD79668 兼容 2bpp 三色 (ALT 初始化方案, 同 0x15)
    JD79668_266H_ALT = 0x51,   // 184x360 三色
    JD79668_290H_ALT = 0x53,   // 2.9寸 HD 168x384 三色
    JD79668_384_ALT = 0x54,    // 184x384 三色
    // JD79653 兼容 1bpp (UC81xx 命令族, PSR/CDI 按颜色自动配置)
    JD79653_213_BWR = 0x36,    // 2.13寸 128x250 三色
    JD79653_213_BW = 0x37,     // 2.13寸 128x250 黑白
    JD79653_154_BWR = 0x38,    // 2.13寸(窄边框) 104x212 三色
    JD79653_154_BW = 0x39,     // 2.13寸(窄边框) 104x212 黑白
    JD79653_266_BWR = 0x3e,    // 2.66寸 152x296 三色
    JD79653_266_BW = 0x3f,     // 2.66寸 152x296 黑白
    JD79653_290_BWR = 0x42,    // 2.9寸 128x296 三色
    JD79653_290_BW = 0x43,     // 2.9寸 128x296 黑白
    JD79653_35_BWR = 0x56,     // 184x384 三色
    // SSD1680 族 (初始化带配置 blob, 清屏 0x46/0x47 自动写)
    SSD1680A_213_BWR = 0x32,   // 2.13寸 128x250 三色
    SSD1680A_213_BW = 0x33,    // 2.13寸 128x250 黑白
    SSD1680A_154_BWR = 0x34,   // 2.13寸(窄边框) 104x212 三色
    SSD1680A_154_BW = 0x35,    // 2.13寸(窄边框) 104x212 黑白
    SSD1680A_266_BWR = 0x49,   // 2.66寸 152x296 三色
    SSD1680A_266_BW = 0x4a,    // 2.66寸 152x296 黑白
    SSD1680A_290_BWR = 0x44,   // 2.9寸 128x296 三色
    SSD1680A_290_BW = 0x45,    // 2.9寸 128x296 黑白
    // SSD1680 族变体 (边框 0x05 / 窗口 X 偏移 +8)
    SSD1680B_213_BWR = 0x3a,   // 2.13寸 128x250 三色
    SSD1680B_213_BW = 0x3b,    // 2.13寸 128x250 黑白
    SSD1680B_266_BWR = 0x3c,   // 2.66寸 152x296 三色
    SSD1680B_266_BW = 0x3d,    // 2.66寸 152x296 黑白
    SSD1680B_290_BWR = 0x40,   // 2.9寸 128x296 三色
    SSD1680B_290_BW = 0x41,    // 2.9寸 128x296 黑白
    SSD1680B_154_BWR = 0x47,   // 2.13寸(窄边框) 104x212 三色
    SSD1680B_154_BW = 0x48,    // 2.13寸(窄边框) 104x212 黑白
    // SSD1680 族变体 (初始化写整段自定义 LUT, 刷新 0xC4, 单 RAM, 仅黑白)
    SSD1680C_213_BW = 0x4d,    // 2.13寸 128x250 黑白
    SSD1680C_290_BW = 0x46,    // 2.9寸 128x296 黑白
    // SSD16xx 通用时序 (与 0x16 同族, 1bpp 双 RAM)
    SSD16XX_360_BWR = 0x57,    // 240x360 三色
} epd_model_id_t;

struct epd_driver;

typedef struct {
    const epd_model_id_t id;
    const epd_color_t color;
    const struct epd_driver* drv;
    const epd_drv_ic_t ic;
    const uint16_t width;
    const uint16_t height;
} epd_model_t;

/**@brief EPD driver structure.
 *
 * @details This structure contains epd driver functions.
 */
typedef struct epd_driver {
    void (*init)(epd_model_t* epd);                /**< Initialize the e-Paper register */
    void (*clear)(epd_model_t* epd, bool refresh); /**< Clear screen */
    void (*write_image)(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                        uint16_t h);                                              /**< write image */
    void (*write_ram)(epd_model_t* epd, bool begin, bool black, uint8_t* data, uint8_t len); /* write data to epd ram */
    void (*refresh)(epd_model_t* epd);     /**< Sends the image buffer in RAM to e-Paper and displays */
    void (*sleep)(epd_model_t* epd);       /**< Enter sleep mode */
    int8_t (*read_temp)(epd_model_t* epd); /**< Read temperature from driver chip */
    bool (*read_busy)(epd_model_t* epd);   /**< Read busy pin level */
} epd_driver_t;

#define LOW (0x0)
#define HIGH (0x1)

#define DEFAULT (0xFF)
#define INPUT (0x0)
#define OUTPUT (0x1)
#define INPUT_PULLUP (0x2)
#define INPUT_PULLDOWN (0x3)

// Arduino like function wrappers
void pinMode(uint32_t pin, uint32_t mode);
#define digitalWrite(pin, value) nrf_gpio_pin_write(pin, value)
#define digitalRead(pin) nrf_gpio_pin_read(pin)
#define delay(ms) nrf_delay_ms(ms)

// GPIO
void EPD_GPIO_Load(epd_config_t* cfg);
void EPD_GPIO_Init(void);
void EPD_GPIO_Uninit(void);
void EPD_SPI_Suspend(void);
void EPD_SPI_Resume(void);

// SPI
void EPD_SPI_Write(uint8_t* value, uint8_t len);
void EPD_SPI_Read(uint8_t* value, uint8_t len);

// EPD
void EPD_WriteCmd(uint8_t cmd);
void EPD_WriteData(uint8_t* value, uint8_t len);
void EPD_ReadData(uint8_t* value, uint8_t len);
void EPD_WriteByte(uint8_t value);
uint8_t EPD_ReadByte(void);
#define EPD_Write(cmd, ...)                  \
    do {                                     \
        uint8_t _data[] = {__VA_ARGS__};     \
        EPD_WriteCmd(cmd);                   \
        EPD_WriteData(_data, sizeof(_data)); \
    } while (0)
void EPD_FillRAM(uint8_t cmd, uint8_t value, uint32_t len);
void EPD_Reset(bool status, uint16_t duration);
bool EPD_ReadBusy(void);
void EPD_WaitBusy(bool status, uint16_t timeout);

// LED
void EPD_LED_ON(void);
void EPD_LED_OFF(void);
void EPD_LED_Toggle(void);
void EPD_LED_BLINK(void);

// VDD voltage
uint16_t EPD_ReadVoltage(void);

epd_model_t* epd_init(epd_model_id_t id);

#endif
