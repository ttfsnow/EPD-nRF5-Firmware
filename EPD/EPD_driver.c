#include "EPD_driver.h"

#include "app_error.h"
#include "nrf_drv_spi.h"

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define BUFFER_SIZE 128

extern void app_feed_wdt(void);  // Feed the watchdog timer (main.c)

// GPIO Pins
static uint32_t EPD_MOSI_PIN = 5;
static uint32_t EPD_SCLK_PIN = 8;
static uint32_t EPD_CS_PIN = 9;
static uint32_t EPD_DC_PIN = 10;
static uint32_t EPD_RST_PIN = 11;
static uint32_t EPD_BUSY_PIN = 12;
static uint32_t EPD_BS_PIN = 13;
static uint32_t EPD_EN_PIN = 0xFF;
static uint32_t EPD_LED_PIN = 0xFF;

#define SPI_INSTANCE 0                                               /**< SPI instance index. */
static const nrf_drv_spi_t spi = NRF_DRV_SPI_INSTANCE(SPI_INSTANCE); /**< SPI instance. */

#if defined(S112)
#define HAL_SPI_INSTANCE spi.u.spi.p_reg
#else
#define HAL_SPI_INSTANCE spi.p_registers
nrf_gpio_pin_dir_t nrf_gpio_pin_dir_get(uint32_t pin) {
    NRF_GPIO_Type* reg = nrf_gpio_pin_port_decode(&pin);
    return (nrf_gpio_pin_dir_t)((reg->PIN_CNF[pin] & GPIO_PIN_CNF_DIR_Msk) >> GPIO_PIN_CNF_DIR_Pos);
}
#endif

// Arduino like function wrappers
void pinMode(uint32_t pin, uint32_t mode) {
    switch (mode) {
        case INPUT:
            nrf_gpio_cfg_input(pin, NRF_GPIO_PIN_NOPULL);
            break;
        case INPUT_PULLUP:
            nrf_gpio_cfg_input(pin, NRF_GPIO_PIN_PULLUP);
            break;
        case INPUT_PULLDOWN:
            nrf_gpio_cfg_input(pin, NRF_GPIO_PIN_PULLDOWN);
            break;
        case OUTPUT:
            nrf_gpio_cfg_output(pin);
            break;
        case DEFAULT:
        default:
            nrf_gpio_cfg_default(pin);
            break;
    }
}

// GPIO
static uint16_t m_driver_refs = 0;
static nrf_drv_spi_config_t m_spi_cfg;
static bool m_spi_suspended = false;
// LED 仅在蓝牙连接期间点亮 (定时局刷不闪灯)
static bool m_led_enabled = false;

// 外置 Flash 与屏幕共用 SCK/MOSI 时, 需要临时释放/恢复硬件 SPI
void EPD_SPI_Suspend(void) {
    if (m_driver_refs == 0 || m_spi_suspended) return;
    nrf_drv_spi_uninit(&spi);
    m_spi_suspended = true;
}

void EPD_SPI_Resume(void) {
    if (m_driver_refs == 0 || !m_spi_suspended) return;
#if defined(S112)
    APP_ERROR_CHECK(nrf_drv_spi_init(&spi, &m_spi_cfg, NULL, NULL));
#else
    APP_ERROR_CHECK(nrf_drv_spi_init(&spi, &m_spi_cfg, NULL));
#endif
    m_spi_suspended = false;
}

void EPD_GPIO_Load(epd_config_t* cfg) {
    if (cfg == NULL) return;
    EPD_MOSI_PIN = cfg->mosi_pin;
    EPD_SCLK_PIN = cfg->sclk_pin;
    EPD_CS_PIN = cfg->cs_pin;
    EPD_DC_PIN = cfg->dc_pin;
    EPD_RST_PIN = cfg->rst_pin;
    EPD_BUSY_PIN = cfg->busy_pin;
    EPD_BS_PIN = cfg->bs_pin;
    EPD_EN_PIN = cfg->en_pin;
    EPD_LED_PIN = cfg->led_pin;
}

void EPD_GPIO_Init(void) {
    if (m_driver_refs++ > 0) {
#if defined(EPD_FW_SMALL)
        // 重复 Init(如蓝牙连接期间每次刷新)不会重配 SPI, 但必须确保 RST/EN 为高、
        // LED 跟随连接状态: 否则刷新收尾把 RST 释放为默认态后, 面板可能停在复位态,
        // 下一次刷新 BUSY 卡死(闪灯但不刷屏), 重连后 LED 也不会常亮。
        // 仅小屏固件需要, 大屏固件保持原直接返回逻辑不变。
        if (EPD_EN_PIN != 0xFF) {
            pinMode(EPD_EN_PIN, OUTPUT);
            digitalWrite(EPD_EN_PIN, HIGH);
        }
        pinMode(EPD_RST_PIN, OUTPUT);
        digitalWrite(EPD_RST_PIN, HIGH);
        if (EPD_LED_PIN != 0xFF) {
            pinMode(EPD_LED_PIN, OUTPUT);
            if (m_led_enabled)
                EPD_LED_ON();
            else
                EPD_LED_OFF();
        }
#endif
        return;
    }

    pinMode(EPD_DC_PIN, OUTPUT);
    pinMode(EPD_RST_PIN, OUTPUT);
    pinMode(EPD_BUSY_PIN, INPUT);

    nrf_drv_spi_config_t spi_config = NRF_DRV_SPI_DEFAULT_CONFIG;
    spi_config.sck_pin = EPD_SCLK_PIN;
    spi_config.mosi_pin = EPD_MOSI_PIN;
    spi_config.ss_pin = EPD_CS_PIN;
    m_spi_cfg = spi_config;
#if defined(S112)
    APP_ERROR_CHECK(nrf_drv_spi_init(&spi, &spi_config, NULL, NULL));
#else
    APP_ERROR_CHECK(nrf_drv_spi_init(&spi, &spi_config, NULL));
#endif
    m_spi_suspended = false;

    if (EPD_BS_PIN != 0xFF) {
        pinMode(EPD_BS_PIN, OUTPUT);
        digitalWrite(EPD_BS_PIN, LOW);
    }
    if (EPD_EN_PIN != 0xFF) {
        pinMode(EPD_EN_PIN, OUTPUT);
        digitalWrite(EPD_EN_PIN, HIGH);
    }

    digitalWrite(EPD_DC_PIN, LOW);
    digitalWrite(EPD_RST_PIN, HIGH);

    if (EPD_LED_PIN != 0xFF) pinMode(EPD_LED_PIN, OUTPUT);

    // 未连接蓝牙时保持熄灭, 局刷间隙不闪灯
    if (m_led_enabled)
        EPD_LED_ON();
    else
        EPD_LED_OFF();
}

void EPD_GPIO_Uninit(void) {
    if (--m_driver_refs > 0) return;

    EPD_LED_OFF();

    if (!m_spi_suspended) nrf_drv_spi_uninit(&spi);
    m_spi_suspended = false;

    digitalWrite(EPD_DC_PIN, LOW);
    digitalWrite(EPD_CS_PIN, LOW);
    digitalWrite(EPD_RST_PIN, LOW);
    if (EPD_EN_PIN != 0xFF) digitalWrite(EPD_EN_PIN, LOW);

    // reset pin state
    pinMode(EPD_MOSI_PIN, DEFAULT);
    pinMode(EPD_SCLK_PIN, DEFAULT);
    pinMode(EPD_CS_PIN, DEFAULT);
    pinMode(EPD_DC_PIN, DEFAULT);
    pinMode(EPD_RST_PIN, DEFAULT);
    pinMode(EPD_BUSY_PIN, DEFAULT);
    pinMode(EPD_BS_PIN, DEFAULT);
    pinMode(EPD_EN_PIN, DEFAULT);
    pinMode(EPD_LED_PIN, DEFAULT);
}

void EPD_GPIO_UninitEx(bool keep_panel_power) {
    if (!keep_panel_power) {
        EPD_GPIO_Uninit();
        return;
    }
    if (--m_driver_refs > 0) return;

    EPD_LED_OFF();
    if (!m_spi_suspended) nrf_drv_spi_uninit(&spi);
    m_spi_suspended = false;

    // 局刷会话期间 RST/EN 必须保持高电平, 否则面板寄存器与波形状态丢失,
    // 下一分钟局刷会 BUSY 卡死。仅释放 SPI 与空闲引脚。
    digitalWrite(EPD_DC_PIN, LOW);
    digitalWrite(EPD_CS_PIN, HIGH);
    pinMode(EPD_MOSI_PIN, DEFAULT);
    pinMode(EPD_SCLK_PIN, DEFAULT);
    pinMode(EPD_CS_PIN, DEFAULT);
    pinMode(EPD_DC_PIN, DEFAULT);
    pinMode(EPD_BUSY_PIN, DEFAULT);
    pinMode(EPD_BS_PIN, DEFAULT);
}

#if defined(EPD_FW_SMALL)
// 刷新结束后做一次硬件复位脉冲并保持 RST 高电平(POR 空闲态), 让面板 IC 寄存器复位。
// 不能把 RST 留在 DEFAULT/浮空: 蓝牙连接期间 EPD_GPIO_Init 引用计数>0 会提前返回,
// 若 RST 停在低电平, 面板会一直处于复位态, 下一次刷新 BUSY 卡死(闪灯但不刷屏)。
// 注意: 不触碰 EN 引脚, 保持面板供电。仅小屏固件(2.13/2.9 局刷)使用。
void EPD_GPIO_ResetPanel(void) {
    pinMode(EPD_RST_PIN, OUTPUT);
    digitalWrite(EPD_RST_PIN, LOW);
    delay(10);
    digitalWrite(EPD_RST_PIN, HIGH);
    delay(10);
}
#endif

// SPI
void EPD_SPI_Write(uint8_t* value, uint8_t len) {
    nrf_gpio_pin_dir_t dir = nrf_gpio_pin_dir_get(EPD_MOSI_PIN);
    if (dir != NRF_GPIO_PIN_DIR_OUTPUT) {
        pinMode(EPD_MOSI_PIN, OUTPUT);
        nrf_spi_pins_set(HAL_SPI_INSTANCE, EPD_SCLK_PIN, EPD_MOSI_PIN, NRF_SPI_PIN_NOT_CONNECTED);
    }
    APP_ERROR_CHECK(nrf_drv_spi_transfer(&spi, value, len, NULL, 0));
}

void EPD_SPI_Read(uint8_t* value, uint8_t len) {
    nrf_gpio_pin_dir_t dir = nrf_gpio_pin_dir_get(EPD_MOSI_PIN);
    if (dir != NRF_GPIO_PIN_DIR_INPUT) {
        pinMode(EPD_MOSI_PIN, INPUT);
        nrf_spi_pins_set(HAL_SPI_INSTANCE, EPD_SCLK_PIN, NRF_SPI_PIN_NOT_CONNECTED, EPD_MOSI_PIN);
    }
    APP_ERROR_CHECK(nrf_drv_spi_transfer(&spi, NULL, 0, value, len));
}

// EPD
void EPD_WriteCmd(uint8_t cmd) {
    digitalWrite(EPD_DC_PIN, LOW);
    EPD_SPI_Write(&cmd, 1);
}

void EPD_WriteData(uint8_t* value, uint8_t len) {
    digitalWrite(EPD_DC_PIN, HIGH);
    EPD_SPI_Write(value, len);
}

void EPD_ReadData(uint8_t* value, uint8_t len) {
    digitalWrite(EPD_DC_PIN, HIGH);
    EPD_SPI_Read(value, len);
}

void EPD_WriteByte(uint8_t value) {
    digitalWrite(EPD_DC_PIN, HIGH);
    EPD_SPI_Write(&value, 1);
}

uint8_t EPD_ReadByte(void) {
    uint8_t value;
    digitalWrite(EPD_DC_PIN, HIGH);
    EPD_SPI_Read(&value, 1);
    return value;
}

void EPD_FillRAM(uint8_t cmd, uint8_t value, uint32_t len) {
    uint8_t buffer[BUFFER_SIZE];
    for (uint8_t i = 0; i < BUFFER_SIZE; i++) buffer[i] = value;

    EPD_WriteCmd(cmd);
    uint16_t remaining = len;
    while (remaining > 0) {
        uint16_t chunk_size = (remaining > BUFFER_SIZE) ? BUFFER_SIZE : remaining;
        EPD_WriteData(buffer, chunk_size);
        remaining -= chunk_size;
    }
}

void EPD_Reset(bool status, uint16_t duration) {
    digitalWrite(EPD_RST_PIN, status);
    delay(duration);
    digitalWrite(EPD_RST_PIN, status ? LOW : HIGH);
    delay(duration);
    digitalWrite(EPD_RST_PIN, status);
    delay(duration);
}

bool EPD_ReadBusy(void) { return digitalRead(EPD_BUSY_PIN); }

void EPD_WaitBusy(bool status, uint16_t timeout) {
    // LED 受蓝牙连接状态控制: 未连接时不做任何翻转, 避免定时局刷期间闪灯
    uint32_t led_status = 0;
    if (m_led_enabled && EPD_LED_PIN != 0xFF) led_status = digitalRead(EPD_LED_PIN);

    EPD_DEBUG("check busy");
    while (EPD_ReadBusy() == status) {
        if (timeout % 100 == 0) {
            app_feed_wdt();
            if (m_led_enabled) EPD_LED_Toggle();
        }
        delay(1);
        timeout--;
        if (timeout == 0) {
            EPD_DEBUG("busy timeout!");
            break;
        }
    }
    EPD_DEBUG("busy release");

    // restore led status
    if (m_led_enabled && EPD_LED_PIN != 0xFF) {
        if (led_status == LOW)
            EPD_LED_ON();
        else
            EPD_LED_OFF();
    }
}

void EPD_LED_SetEnabled(bool enabled) {
    m_led_enabled = enabled;
    if (!enabled && EPD_LED_PIN != 0xFF) digitalWrite(EPD_LED_PIN, HIGH);
}

// lED
void EPD_LED_ON(void) {
    if (EPD_LED_PIN != 0xFF) digitalWrite(EPD_LED_PIN, LOW);
}

void EPD_LED_OFF(void) {
    if (EPD_LED_PIN != 0xFF) digitalWrite(EPD_LED_PIN, HIGH);
}

void EPD_LED_Toggle(void) {
    if (EPD_LED_PIN != 0xFF) nrf_gpio_pin_toggle(EPD_LED_PIN);
}

void EPD_LED_BLINK(void) {
    if (EPD_LED_PIN != 0xFF) {
        pinMode(EPD_LED_PIN, OUTPUT);
        digitalWrite(EPD_LED_PIN, LOW);
        delay(100);
        digitalWrite(EPD_LED_PIN, HIGH);
        delay(100);
        pinMode(EPD_LED_PIN, DEFAULT);
    }
}

uint16_t EPD_ReadVoltage(void) {
#if defined(S112)
    volatile int16_t value = 0;
    NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_10bit;
    NRF_SAADC->ENABLE = (SAADC_ENABLE_ENABLE_Enabled << SAADC_ENABLE_ENABLE_Pos);
    NRF_SAADC->CH[0].CONFIG =
        ((SAADC_CH_CONFIG_RESP_Bypass << SAADC_CH_CONFIG_RESP_Pos) & SAADC_CH_CONFIG_RESP_Msk) |
        ((SAADC_CH_CONFIG_RESP_Bypass << SAADC_CH_CONFIG_RESN_Pos) & SAADC_CH_CONFIG_RESN_Msk) |
        ((SAADC_CH_CONFIG_GAIN_Gain1_6 << SAADC_CH_CONFIG_GAIN_Pos) & SAADC_CH_CONFIG_GAIN_Msk) |
        ((SAADC_CH_CONFIG_REFSEL_Internal << SAADC_CH_CONFIG_REFSEL_Pos) & SAADC_CH_CONFIG_REFSEL_Msk) |
        ((SAADC_CH_CONFIG_TACQ_3us << SAADC_CH_CONFIG_TACQ_Pos) & SAADC_CH_CONFIG_TACQ_Msk) |
        ((SAADC_CH_CONFIG_MODE_SE << SAADC_CH_CONFIG_MODE_Pos) & SAADC_CH_CONFIG_MODE_Msk);
    NRF_SAADC->CH[0].PSELN = SAADC_CH_PSELN_PSELN_NC;
    NRF_SAADC->CH[0].PSELP = SAADC_CH_PSELP_PSELP_VDD;
    NRF_SAADC->RESULT.PTR = (uint32_t)&value;
    NRF_SAADC->RESULT.MAXCNT = 1;
    NRF_SAADC->TASKS_START = 0x01UL;
    while (!NRF_SAADC->EVENTS_STARTED);
    NRF_SAADC->EVENTS_STARTED = 0x00UL;
    NRF_SAADC->TASKS_SAMPLE = 0x01UL;
    while (!NRF_SAADC->EVENTS_END);
    NRF_SAADC->EVENTS_END = 0x00UL;
    NRF_SAADC->TASKS_STOP = 0x01UL;
    while (!NRF_SAADC->EVENTS_STOPPED);
    NRF_SAADC->EVENTS_STOPPED = 0x00UL;
    if (value < 0) value = 0;
    NRF_SAADC->ENABLE = (SAADC_ENABLE_ENABLE_Disabled << SAADC_ENABLE_ENABLE_Pos);
#else
    NRF_ADC->ENABLE = 1;
    NRF_ADC->CONFIG = (ADC_CONFIG_RES_10bit << ADC_CONFIG_RES_Pos) |
                      (ADC_CONFIG_INPSEL_SupplyOneThirdPrescaling << ADC_CONFIG_INPSEL_Pos) |
                      (ADC_CONFIG_REFSEL_VBG << ADC_CONFIG_REFSEL_Pos) |
                      (ADC_CONFIG_PSEL_Disabled << ADC_CONFIG_PSEL_Pos) |
                      (ADC_CONFIG_EXTREFSEL_None << ADC_CONFIG_EXTREFSEL_Pos);
    NRF_ADC->TASKS_START = 1;
    while (!NRF_ADC->EVENTS_END);
    NRF_ADC->EVENTS_END = 0;
    uint16_t value = NRF_ADC->RESULT;
    NRF_ADC->TASKS_STOP = 1;
    NRF_ADC->ENABLE = 0;
#endif
    EPD_DEBUG("ADC value: %d", value);
    return (value * 3600) / (1 << 10);
}

// EPD models
#if defined(EPD_FW_SMALL)
extern epd_model_t epd_ssd1680_213_portrait;
extern epd_model_t epd_ssd1680_213_landscape_cw;
extern epd_model_t epd_ssd1680_213_landscape_ccw;
extern epd_model_t epd_ssd16xx_360_bwr;
extern epd_model_t epd_uc8151_290_bwr;
extern epd_model_t epd_uc8151_290_bw;
extern epd_model_t epd_ssd1675_290_bwr;
extern epd_model_t epd_ssd1675_290_bw;
extern epd_model_t epd_ssd1680_290_bwr;
extern epd_model_t epd_ssd1680_290_bw;
extern epd_model_t epd_ssd1608_290_bw;

static epd_model_t* epd_models[] = {
    &epd_ssd1680_213_landscape_ccw, &epd_ssd1680_213_landscape_cw, &epd_ssd1680_213_portrait,
    &epd_ssd16xx_360_bwr,           &epd_ssd1675_290_bwr,          &epd_ssd1675_290_bw,
    &epd_uc8151_290_bwr,            &epd_uc8151_290_bw,            &epd_ssd1680_290_bwr,
    &epd_ssd1680_290_bw,            &epd_ssd1608_290_bw,
};
#else
extern epd_model_t epd_uc8176_420_bw;
extern epd_model_t epd_uc8176_420_bwr;
extern epd_model_t epd_uc8159_583_bw;
extern epd_model_t epd_uc8159_583_bwr;
extern epd_model_t epd_uc8159_750_bw;
extern epd_model_t epd_uc8159_750_bwr;
extern epd_model_t epd_uc8179_583_bw;
extern epd_model_t epd_uc8179_583_bwr;
extern epd_model_t epd_uc8179_750_bw;
extern epd_model_t epd_uc8179_750_bwr;
extern epd_model_t epd_ssd1619_420_bwr;
extern epd_model_t epd_ssd1619_420_bw;
extern epd_model_t epd_ssd1677_750_bwr;
extern epd_model_t epd_ssd1677_750_bw;
extern epd_model_t epd_jd79668_420_bwry;
extern epd_model_t epd_jd79665_750_bwry;
extern epd_model_t epd_jd79665_583_bwry;

static epd_model_t* epd_models[] = {
    &epd_uc8176_420_bw,    &epd_uc8176_420_bwr,   &epd_uc8159_583_bw,   &epd_uc8159_583_bwr, &epd_uc8159_750_bw,
    &epd_uc8159_750_bwr,   &epd_uc8179_583_bw,    &epd_uc8179_583_bwr,  &epd_uc8179_750_bw,  &epd_uc8179_750_bwr,
    &epd_ssd1619_420_bwr,  &epd_ssd1619_420_bw,   &epd_ssd1677_750_bwr, &epd_ssd1677_750_bw, &epd_jd79668_420_bwry,
    &epd_jd79665_750_bwry, &epd_jd79665_583_bwry,
};
#endif

epd_model_t* epd_init(epd_model_id_t id) {
    epd_model_t* epd = NULL;
    for (uint8_t i = 0; i < ARRAY_SIZE(epd_models); i++) {
        if (epd_models[i]->id == id) {
            epd = epd_models[i];
        }
    }
    if (epd == NULL) epd = epd_models[0];
    epd->drv->init(epd);
    return epd;
}

static bool epd_is_ssd_partial_model(epd_model_id_t id) {
#if defined(EPD_FW_SMALL)
    return id == SSD1680_213_LANDSCAPE_CCW || id == SSD1675_290_BWR || id == SSD1675_290_BW ||
           id == SSD1680_290_BWR || id == SSD1680_290_BW || id == SSD1608_290_BW;
#else
    return id == SSD1619_420_BW || id == SSD1619_420_BWR;
#endif
}

static bool epd_is_uc81_partial_model(epd_model_id_t id) {
#if defined(EPD_FW_SMALL)
    return id == UC8151_290_BWR || id == UC8151_290_BW;
#else
    return id == UC8176_420_BW || id == UC8176_420_BWR;
#endif
}

bool EPD_SetPartialRefresh(epd_model_id_t id, bool enable) {
    if (epd_is_ssd_partial_model(id)) return SSD16xx_SetPartialRefresh(enable);
    if (epd_is_uc81_partial_model(id)) return UC81xx_SetPartialRefresh(enable);
    return false;
}

void EPD_SetPartialFrameMode(epd_model_t* epd, uint8_t mode) {
    if (epd_is_ssd_partial_model(epd->id))
        SSD16xx_SetPartialFrameMode(epd, mode);
    else if (epd_is_uc81_partial_model(epd->id))
        UC81xx_SetPartialFrameMode(epd, mode);
}

void EPD_ReleasePartial(epd_model_t* epd) {
    if (epd_is_ssd_partial_model(epd->id))
        SSD16xx_ReleasePartial(epd);
    else if (epd_is_uc81_partial_model(epd->id))
        UC81xx_ReleasePartial(epd);
}
