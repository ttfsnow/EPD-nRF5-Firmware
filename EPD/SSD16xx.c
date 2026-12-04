#include "EPD_driver.h"

bool SSD16xx_ReadBusy(epd_model_t* epd) { return EPD_ReadBusy(); }

static void SSD16xx_WaitBusy(uint16_t timeout) { EPD_WaitBusy(true, timeout); }

static void SSD16xx_Update(uint8_t seq) {
    EPD_Write(SSD16xx_DISP_CTRL2, seq);
    EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
}

int8_t SSD16xx_ReadTemp(epd_model_t* epd) {
    SSD16xx_Update(0xB1);
    SSD16xx_WaitBusy(500);
    EPD_WriteCmd(SSD16xx_TSENSOR_READ);
    return (int8_t)EPD_ReadByte();
}

static void SSD16xx_SetWindow(epd_model_t* epd, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    // 2.13寸横屏逆时针(0x18): 可见 122 列位于 RAM X 8..129, 窗口起点 +8
    // (与东山固件 write_ram 的 SetWindow(epd, 8, 0, w, h) 一致), 数据按位密排即可满幅显示
    if (epd->id == SSD1680_213_LANDSCAPE_CCW) x += 8;
    switch (epd->ic) {
        // SSD1680 族小屏 (取自商用固件 v1.10 小屏版): 数据入口 X 递增(0x01), ALT 变体 RAM X 起点 +8
        case DRV_IC_SSD1680:
        case DRV_IC_SSD1680_ALT:
        case DRV_IC_SSD1680_LUT:
            EPD_Write(SSD16xx_ENTRY_MODE, 0x01);
            if (epd->ic == DRV_IC_SSD1680_ALT) x += 8;
            EPD_Write(SSD16xx_RAM_XPOS, x / 8, (x + w - 1) / 8);
            EPD_Write(SSD16xx_RAM_XCOUNT, x / 8);
            EPD_Write(SSD16xx_RAM_YPOS, y % 256, y / 256, (y + h - 1) % 256, (y + h - 1) / 256);
            EPD_Write(SSD16xx_RAM_YCOUNT, y % 256, y / 256);
            return;
        default:
            break;
    }
    EPD_Write(SSD16xx_ENTRY_MODE, 0x03);  // set ram entry mode: x increase, y increase
    switch (epd->ic) {
        case DRV_IC_SSD1677:
            EPD_Write(SSD16xx_RAM_XPOS, x % 256, x / 256, (x + w - 1) % 256, (x + w - 1) / 256);
            EPD_Write(SSD16xx_RAM_XCOUNT, x % 256, x / 256);
            break;
        default:
            EPD_Write(SSD16xx_RAM_XPOS, x / 8, (x + w - 1) / 8);
            EPD_Write(SSD16xx_RAM_YPOS, y % 256, y / 256, (y + h - 1) % 256, (y + h - 1) / 256);
            EPD_Write(SSD16xx_RAM_XCOUNT, x / 8);
            break;
    }
    EPD_Write(SSD16xx_RAM_YPOS, y % 256, y / 256, (y + h - 1) % 256, (y + h - 1) / 256);
    EPD_Write(SSD16xx_RAM_YCOUNT, y % 256, y / 256);
}

// SSD1680 族小屏初始化配置 blob (0x74 模拟 / 0x7e 数字 / 0x2b VCOM / 0x0c 软启动)
static const uint8_t ssd1680_small_cfg[] = {0x54, 0x3b, 0x04, 0x63, 0x8b, 0x9c, 0x96, 0x0f};

// SSD1680_LUT 变体 (0x4d/0x46) 初始化时写入的整段自定义 LUT, 167 字节
static const uint8_t ssd1680_custom_lut[] = {
    0x30, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x15, 0x41,
    0xa8, 0x32, 0x50, 0x2c, 0x0b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

void SSD16xx_Init(epd_model_t* epd) {
    EPD_Reset(true, 10);

    switch (epd->ic) {
        case DRV_IC_SSD1680:
        case DRV_IC_SSD1680_ALT:
        case DRV_IC_SSD1680_LUT: {
            bool is_lut = epd->ic == DRV_IC_SSD1680_LUT;
            if (!is_lut) {
                EPD_WriteCmd(SSD16xx_SW_RESET);
                SSD16xx_WaitBusy(200);
            }
            // Gate 输出控制: 扫描行数 = height - 1
            EPD_Write(SSD16xx_GDO_CTR, (epd->height - 1) & 0xff, (epd->height - 1) >> 8);
            if (epd->ic == DRV_IC_SSD1680) {
                EPD_Write(SSD16xx_ANALOG_BLOCK_CTRL, ssd1680_small_cfg[0]);
                EPD_Write(SSD16xx_DIGITAL_BLOCK_CTRL, ssd1680_small_cfg[1]);
                EPD_Write(SSD16xx_VCOM_CTRL, ssd1680_small_cfg[2], ssd1680_small_cfg[3]);
                EPD_Write(SSD16xx_SOFTSTART, ssd1680_small_cfg[4], ssd1680_small_cfg[5], ssd1680_small_cfg[6],
                          ssd1680_small_cfg[7]);
            }
            if (is_lut) {
                // 整段自定义 LUT (该变体不写边框/温度/DC1, 与参考固件一致)
                EPD_WriteCmd(SSD16xx_WRITE_LUT);
                for (uint16_t i = 0; i < sizeof(ssd1680_custom_lut); i++) EPD_WriteByte(ssd1680_custom_lut[i]);
            } else {
                EPD_Write(SSD16xx_BORDER_CTRL, epd->ic == DRV_IC_SSD1680_ALT ? 0x05 : 0x01);
                EPD_Write(SSD16xx_TSENSOR_CTRL, 0x00);
                EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);
            }
            break;
        }
        default:
            EPD_WriteCmd(SSD16xx_SW_RESET);
            SSD16xx_WaitBusy(200);

            EPD_Write(SSD16xx_BORDER_CTRL, 0x01);
            EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);
            break;
    }

    SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
}

static void SSD16xx_Refresh(epd_model_t* epd) {
    EPD_DEBUG("refresh begin");

    if (epd->ic == DRV_IC_SSD1680_LUT) {
        // 自定义 LUT 变体 (0x4d/0x46): 不写 DC1/不读温度, 直接 0xC4 刷新后补 NOP
        SSD16xx_Update(0xC4);
        SSD16xx_WaitBusy(UINT16_MAX);
        EPD_WriteCmd(0xFF);  // NOP
        EPD_DEBUG("refresh end");
        return;
    }

    EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);

    EPD_DEBUG("temperature: %d", SSD16xx_ReadTemp(epd));
    SSD16xx_Update(0xF7);
    SSD16xx_WaitBusy(UINT16_MAX);
    EPD_DEBUG("refresh end");
    SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);  // DO NOT REMOVE!
}

void SSD16xx_Clear(epd_model_t* epd, bool refresh) {
    uint32_t ram_bytes = ((epd->width + 7) / 8) * epd->height;

    SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);

    if (epd->ic == DRV_IC_SSD1680) {
        // SSD1680 族小屏: 用 0x46/0x47 自动写固定图案清屏 (图案 0xE5)
        EPD_Write(SSD16xx_AUTO_WRITE_RED_RAM, 0xe5);
        SSD16xx_WaitBusy(UINT16_MAX);
        EPD_Write(SSD16xx_AUTO_WRITE_BW_RAM, 0xe5);
        SSD16xx_WaitBusy(UINT16_MAX);
    } else {
        EPD_FillRAM(SSD16xx_WRITE_RAM1, 0xFF, ram_bytes);
        EPD_FillRAM(SSD16xx_WRITE_RAM2, 0xFF, ram_bytes);
    }

    if (refresh) SSD16xx_Refresh(epd);
}

void SSD16xx_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                        uint16_t h) {
    uint16_t wb = (w + 7) / 8;  // width bytes, bitmaps are padded
    x -= x % 8;                 // byte boundary
    w = wb * 8;                 // byte boundary
    if (x + w > epd->width || y + h > epd->height) return;

    SSD16xx_SetWindow(epd, x, y, w, h);
    EPD_WriteCmd(SSD16xx_WRITE_RAM1);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
    }
    // SSD1680_LUT 变体为单 RAM (仅 0x24), 不写 RAM2 (与参考固件一致)
    if (epd->ic == DRV_IC_SSD1680_LUT) return;
    EPD_WriteCmd(SSD16xx_WRITE_RAM2);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < w / 8; j++) {
            if (epd->color == COLOR_BWR)
                EPD_WriteByte(color ? color[j + i * wb] : 0xFF);
            else
                EPD_WriteByte(black[j + i * wb]);
        }
    }
}

void SSD16xx_WriteRam(epd_model_t* epd, bool begin, bool black, uint8_t* data, uint8_t len) {
    // 每个平面(黑/红)开始时都必须重设窗口: 否则第二个 RAM 的地址计数器
    // 会停在上一个平面写完的位置, 红通道数据落不到 RAM 起始处, 画面像没刷新
    if (begin) {
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        if (epd->color == COLOR_BWR)
            EPD_WriteCmd(black ? SSD16xx_WRITE_RAM1 : SSD16xx_WRITE_RAM2);
        else
            EPD_WriteCmd(SSD16xx_WRITE_RAM1);
    }
    EPD_WriteData(data, len);
}

void SSD16xx_Sleep(epd_model_t* epd) {
    EPD_Write(SSD16xx_SLEEP_MODE, 0x01);
    delay(100);
}

static const epd_driver_t epd_drv_ssd16xx = {
    .init = SSD16xx_Init,
    .clear = SSD16xx_Clear,
    .write_image = SSD16xx_WriteImage,
    .write_ram = SSD16xx_WriteRam,
    .refresh = SSD16xx_Refresh,
    .sleep = SSD16xx_Sleep,
    .read_temp = SSD16xx_ReadTemp,
    .read_busy = SSD16xx_ReadBusy,
};

// SSD1619 400x300 Black/White/Red
const epd_model_t epd_ssd1619_420_bwr = {SSD1619_420_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 400, 300};
// SSD1619 400x300 Black/White
const epd_model_t epd_ssd1619_420_bw = {SSD1619_420_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1619, 400, 300};
// SSD1680/SSD1675 128x250 (2.13寸) Black/White/Red, 1bpp 双 RAM 方案
// 注: SSD1680 命令兼容, 驱动复用 SSD1619 (DRV_IC_SSD1619)
const epd_model_t epd_ssd1680_213_portrait = {SSD1680_213_PORTRAIT, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// 同上, 横屏(顺时针 90°)
const epd_model_t epd_ssd1680_213_landscape_cw = {SSD1680_213_LANDSCAPE_CW, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// 同上, 横屏(逆时针 90°)
const epd_model_t epd_ssd1680_213_landscape_ccw = {SSD1680_213_LANDSCAPE_CCW, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// SSD1677 880x528 Black/White/Red
const epd_model_t epd_ssd1677_750_bwr = {SSD1677_750_HD_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1677, 880, 528};
// SSD1677 880x528 Black/White
const epd_model_t epd_ssd1677_750_bw = {SSD1677_750_HD_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1677, 880, 528};

// ============ SSD1680 族小屏 (初始化/清屏/刷新时序取自商用固件 v1.10 小屏版, 型号编号与其一致) ============
// 2.13寸 128x250 (SSD1680 族, 带配置 blob, 清屏 0x46/0x47 自动写)
const epd_model_t epd_ssd1680a_213_bwr = {SSD1680A_213_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 250};
const epd_model_t epd_ssd1680a_213_bw = {SSD1680A_213_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 250};
// 2.13寸(窄边框) 104x212
const epd_model_t epd_ssd1680a_154_bwr = {SSD1680A_154_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680, 104, 212};
const epd_model_t epd_ssd1680a_154_bw = {SSD1680A_154_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680, 104, 212};
// 2.66寸 152x296
const epd_model_t epd_ssd1680a_266_bwr = {SSD1680A_266_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680, 152, 296};
const epd_model_t epd_ssd1680a_266_bw = {SSD1680A_266_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680, 152, 296};
// 2.9寸 128x296
const epd_model_t epd_ssd1680a_290_bwr = {SSD1680A_290_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 296};
const epd_model_t epd_ssd1680a_290_bw = {SSD1680A_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 296};
// 变体 B: 边框 0x05, 窗口 X 偏移 +8
const epd_model_t epd_ssd1680b_213_bwr = {SSD1680B_213_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 128, 250};
const epd_model_t epd_ssd1680b_213_bw = {SSD1680B_213_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 128, 250};
const epd_model_t epd_ssd1680b_266_bwr = {SSD1680B_266_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 152, 296};
const epd_model_t epd_ssd1680b_266_bw = {SSD1680B_266_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 152, 296};
const epd_model_t epd_ssd1680b_290_bwr = {SSD1680B_290_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 128, 296};
const epd_model_t epd_ssd1680b_290_bw = {SSD1680B_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 128, 296};
const epd_model_t epd_ssd1680b_154_bwr = {SSD1680B_154_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 104, 212};
const epd_model_t epd_ssd1680b_154_bw = {SSD1680B_154_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_ALT, 104, 212};
// 变体 C: 初始化写整段自定义 LUT, 刷新 0xC4, 单 RAM, 仅黑白
const epd_model_t epd_ssd1680c_213_bw = {SSD1680C_213_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_LUT, 128, 250};
const epd_model_t epd_ssd1680c_290_bw = {SSD1680C_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680_LUT, 128, 296};
// SSD16xx 通用时序 (与 0x16 同族 1bpp 双 RAM)
const epd_model_t epd_ssd16xx_360_bwr = {SSD16XX_360_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 240, 360};
