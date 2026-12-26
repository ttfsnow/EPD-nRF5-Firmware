#include "EPD_driver.h"

// ---- 4.2 寸 UC8176 (0x01 黑白 / 0x03 三色) 时钟分钟局刷状态 ----
// 局刷时切到 UC8176 黑白双帧模式(PSR BWR=1): DTM1=旧帧, DTM2=新帧;
// 相同像素走 LUTWW/LUTBB 不驱动, 仅黑↔白变化走 LUTBW/LUTWB 脉冲。
static bool s_uc_partial_target = false;
static bool s_uc_partial_requested = false;
static bool s_uc_partial_awake = false;
static uint8_t s_uc_frame_mode = 0;  // 0=正常双写, 1=只写新帧, 2=只写旧帧

static bool uc_partial_target(epd_model_t* epd) {
#if defined(EPD_FW_SMALL)
    return epd->id == UC8151_290_BW || epd->id == UC8151_290_BWR;
#else
    return epd->id == UC8176_420_BW || epd->id == UC8176_420_BWR;
#endif
}

bool UC81xx_SetPartialRefresh(bool enable) {
    s_uc_partial_requested = enable && s_uc_partial_awake;
    return s_uc_partial_requested;
}

void UC81xx_SetPartialFrameMode(epd_model_t* epd, uint8_t mode) {
    if (uc_partial_target(epd)) s_uc_frame_mode = mode;
}

void UC81xx_InvalidatePartial(epd_model_t* epd) {
    if (!uc_partial_target(epd)) return;
    s_uc_partial_requested = false;
    s_uc_partial_awake = false;
    s_uc_frame_mode = 0;
}

// UC8176 局刷 LUT (取自同主控 4.2 寸参考固件的 UC8176 局刷参数):
// 每组 6 字节 [level, F0, F1, F2, F3, RP], 7 组共 42 字节; 仅第 0 组有效其余补 0。
// LUTC 额外 2 字节 ST_XON/ST_CHV, 44 字节。
// 0x00=GND/VCM_DC(不驱动), 0x10=VDH(正脉冲), 0x20=VDL(负脉冲)。
static const uint8_t uc8176_partial_lutc[44] = {
    0x00, 0x01, 0x20, 0x01, 0x00, 0x01,
};
static const uint8_t uc8176_partial_lutww[42] = {
    0x00, 0x01, 0x20, 0x01, 0x00, 0x01,
};
#if defined(EPD_FW_SMALL)
static const uint8_t uc8176_partial_lutbw[42] = {
    0x20, 0x01, 0x20, 0x01, 0x00, 0x01,  // 小屏 B→W: VDL 32 帧
};
static const uint8_t uc8176_partial_lutwb[42] = {
    0x10, 0x01, 0x20, 0x01, 0x00, 0x01,  // 小屏 UC8151 保持 W→B: VDH 32 帧
};
#else
static const uint8_t uc8176_partial_lutbw[42] = {
    // 4.2 UC8176 加速版多相位 B→W: 缩短预驱动/放松并压缩写白帧数, 加快旧笔画消除
    // VDH 8 帧预驱动 → GND 8 帧放松 → VDL 96 帧写白(总 112 帧)
    // level=0x48: phase0=01(VDH), phase1=00(GND), phase2=10(VDL), phase3=00
    0x48, 0x08, 0x08, 0x60, 0x00, 0x01,
};
static const uint8_t uc8176_partial_lutwb[42] = {
    // 4.2 UC8176 加速版多相位 W→B: 大幅缩短预驱动/放松, 让新笔画从第 120 帧提前到第 32 帧出现
    // VDL 24 帧预驱动 → GND 8 帧放松 → VDH 48 帧写黑(总 80 帧)
    // level=0x84: phase0=10(VDL), phase1=00(GND), phase2=01(VDH), phase3=00
    0x84, 0x18, 0x08, 0x30, 0x00, 0x01,
};
#endif
static const uint8_t uc8176_partial_lutbb[42] = {
    0x00, 0x01, 0x20, 0x01, 0x00, 0x01,
};

bool UC81xx_ReadBusy(epd_model_t* epd) { return EPD_ReadBusy() == false; }

static void UC81xx_WaitBusy(uint16_t timeout) { EPD_WaitBusy(false, timeout); }

static void UC81xx_PowerOn(epd_model_t* epd) {
    EPD_WriteCmd(UC81xx_PON);
    UC81xx_WaitBusy(200);
}

static void UC81xx_PowerOff(epd_model_t* epd) {
    EPD_WriteCmd(UC81xx_POF);
    if (epd->color == COLOR_BWRY) EPD_WriteByte(0x00);
    UC81xx_WaitBusy(200);
}

// Read temperature from driver chip
int8_t UC81xx_ReadTemp(epd_model_t* epd) {
    EPD_WriteCmd(UC81xx_TSC);
    UC81xx_WaitBusy(100);
    return (int8_t)EPD_ReadByte();
}

static void UC81xx_SetWindow(epd_model_t* epd, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    switch (epd->ic) {
#if defined(EPD_FW_SMALL)
        case DRV_IC_UC8151: {
            uint16_t xe = (x + w - 1) | 0x0007;
            uint16_t ye = y + h - 1;
            x &= 0xFFF8;
            EPD_Write(UC81xx_PTL,  // UC8151 7 字节窗口: HRST/HRED/VRST/VRED/PT_SCAN
                      x & 0xFF, xe & 0xFF, y / 256, y % 256, ye / 256, ye % 256, 0x01);
        } break;
#else
        case DRV_IC_JD79668:
        case DRV_IC_JD79665:
            EPD_Write(0x83,  // partial window
                      x / 256, x % 256, (x + w - 1) / 256, (x + w - 1) % 256, y / 256, y % 256, (y + h - 1) / 256,
                      (y + h - 1) % 256, 0x01);
            break;
        default: {
            uint16_t xe = (x + w - 1) | 0x0007;  // byte boundary inclusive (last byte)
            uint16_t ye = y + h - 1;
            x &= 0xFFF8;           // byte boundary
            EPD_Write(UC81xx_PTL,  // partial window
                      x / 256, x % 256, xe / 256, xe % 256, y / 256, y % 256, ye / 256, ye % 256, 0x00);
        } break;
#endif
    }
}

// UC8176 局刷配置: 切黑白模式(REG_EN=1, BWR=1) + 寄存器 LUT + 配套电压/时序
static void UC8176_PartialConfig(void) {
    EPD_Write(UC81xx_PWR, 0x03, 0x00, 0x2B, 0x2B);
    EPD_Write(UC81xx_BTST, 0x17, 0x17, 0x17);
    EPD_Write(UC81xx_PLL, 0x3C);
    EPD_Write(UC81xx_VDCS, 0x12);
    EPD_Write(UC81xx_PSR, 0x3F);  // LUT 来自寄存器(REG_EN=1), 黑白模式(BWR=1)
    EPD_Write(UC81xx_CDI, 0x97);
    EPD_WriteCmd(UC81xx_LUTC);
    EPD_WriteData((uint8_t*)uc8176_partial_lutc, sizeof(uc8176_partial_lutc));
    EPD_WriteCmd(UC81xx_LUTWW);
    EPD_WriteData((uint8_t*)uc8176_partial_lutww, sizeof(uc8176_partial_lutww));
    EPD_WriteCmd(UC81xx_LUTBW);
    EPD_WriteData((uint8_t*)uc8176_partial_lutbw, sizeof(uc8176_partial_lutbw));
    EPD_WriteCmd(UC81xx_LUTWB);
    EPD_WriteData((uint8_t*)uc8176_partial_lutwb, sizeof(uc8176_partial_lutwb));
    EPD_WriteCmd(UC81xx_LUTBB);
    EPD_WriteData((uint8_t*)uc8176_partial_lutbb, sizeof(uc8176_partial_lutbb));
}

void UC81xx_Refresh(epd_model_t* epd) {
    EPD_DEBUG("refresh begin");

    if (s_uc_partial_target) {
        if (s_uc_partial_requested) {
            UC8176_PartialConfig();
            UC81xx_SetWindow(epd, 0, 0, epd->width, epd->height);
            UC81xx_PowerOn(epd);
        } else {
            UC81xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        }
        EPD_WriteCmd(UC81xx_DRF);
        if (epd->color == COLOR_BWRY) EPD_WriteByte(0x00);
        delay(100);
        UC81xx_WaitBusy(UINT16_MAX);
        s_uc_partial_requested = false;
        s_uc_partial_awake = true;  // 不 POF/DSLP, 保持面板供电, 下一分钟免复位
        EPD_DEBUG("refresh end");
        return;
    }

    UC81xx_SetWindow(epd, 0, 0, epd->width, epd->height);

    EPD_WriteCmd(UC81xx_DRF);
    if (epd->color == COLOR_BWRY) EPD_WriteByte(0x00);
    delay(100);
    UC81xx_WaitBusy(UINT16_MAX);

    EPD_DEBUG("refresh end");
}

static void UC81xx_InitByIc(epd_model_t* epd);

void UC81xx_Init(epd_model_t* epd) {
    s_uc_partial_target = uc_partial_target(epd);
    if (s_uc_partial_target && s_uc_partial_awake && s_uc_partial_requested) {
        // 局刷: 保持面板供电与寄存器状态, 不做硬件复位;
        // 先切黑白双帧模式并设 CDI, 确保随后 DTM1=旧帧 / DTM2=新帧 写入正确
        EPD_Write(UC81xx_PSR, 0x3F);
        EPD_Write(UC81xx_CDI, 0x97);
        return;
    }
    s_uc_partial_requested = false;
    s_uc_partial_awake = false;
    s_uc_frame_mode = 0;

    EPD_Reset(true, 50);
    UC81xx_InitByIc(epd);
    UC81xx_PowerOn(epd);
    UC81xx_SetWindow(epd, 0, 0, epd->width, epd->height);
}

static void UC81xx_InitByIc(epd_model_t* epd) {
    switch (epd->ic) {
#if defined(EPD_FW_SMALL)
        case DRV_IC_UC8151:
            EPD_Write(UC81xx_PSR, epd->color == COLOR_BWR ? 0x0F : 0x1F);
            EPD_Write(UC81xx_CDI, epd->color == COLOR_BWR ? 0x77 : 0x97);
            // UC8151 TRES 3 字节: 宽度(1 字节) + 高度(2 字节)
            EPD_Write(UC81xx_TRES, epd->width & 0xFF, epd->height / 256, epd->height % 256);
            break;
#else
        case DRV_IC_UC8159:
            EPD_Write(UC81xx_PWR, 0x37, 0x00);
            EPD_Write(UC81xx_PSR, 0xCF, 0x08);
            EPD_Write(UC81xx_PLL, 0x3A);
            EPD_Write(UC81xx_VDCS, 0x28);
            EPD_Write(UC81xx_BTST, 0xc7, 0xcc, 0x15);
            EPD_Write(UC81xx_CDI, 0x77);
            EPD_Write(UC81xx_TCON, 0x22);
            EPD_Write(0x65, 0x00);  // FLASH CONTROL
            EPD_Write(0xe5, 0x03);  // FLASH MODE
            EPD_Write(UC81xx_TRES, epd->width >> 8, epd->width & 0xff, epd->height >> 8, epd->height & 0xff);
            break;
        case DRV_IC_JD79668:
            EPD_Write(0x4D, 0x78);
            EPD_Write(UC81xx_PSR, 0x0F, 0x29);
            EPD_Write(UC81xx_BTST, 0x0D, 0x12, 0x24, 0x25, 0x12, 0x29, 0x10);
            EPD_Write(UC81xx_PLL, 0x08);
            EPD_Write(UC81xx_CDI, 0x37);
            EPD_Write(UC81xx_TRES, epd->width / 256, epd->width % 256, epd->height / 256, epd->height % 256);
            EPD_Write(0xAE, 0xCF);
            EPD_Write(0xB0, 0x13);
            EPD_Write(0xBD, 0x07);
            EPD_Write(0xBE, 0xFE);
            EPD_Write(0xE9, 0x01);
            break;
        case DRV_IC_JD79665:
            EPD_Write(0x4D, 0x78);
            EPD_Write(UC81xx_PSR, 0x2F, 0x29);
            EPD_Write(UC81xx_BTST, 0x0F, 0x8B, 0x93, 0xA1);
            EPD_Write(UC81xx_TSE, 0x00);
            EPD_Write(UC81xx_CDI, 0x37);
            EPD_Write(UC81xx_TCON, 0x02, 0x02);
            EPD_Write(UC81xx_TRES, epd->width / 256, epd->width % 256, epd->height / 256, epd->height % 256);
            EPD_Write(0x62, 0x98, 0x98, 0x98, 0x75, 0xCA, 0xB2, 0x98, 0x7E);
            if (epd->id == JD79665_750_BWRY)
                EPD_Write(UC81xx_GSST, 0x00, 0x00, 0x00, 0x00);
            else
                EPD_Write(UC81xx_GSST, 0x00, 0x10, 0x00, 0x00);
            EPD_Write(0xE7, 0x1C);
            EPD_Write(UC81xx_PWS, 0x00);
            EPD_Write(0xE9, 0x01);
            EPD_Write(UC81xx_PLL, 0x08);
            break;
        default:
            EPD_Write(UC81xx_PSR, epd->color == COLOR_BWR ? 0x0F : 0x1F);
            EPD_Write(UC81xx_CDI, epd->color == COLOR_BWR ? 0x77 : 0x97);
            break;
#endif
    }
}

void UC81xx_Clear(epd_model_t* epd, bool refresh) {
    uint32_t wb = (epd->width + 7) / 8;
    switch (epd->ic) {
#if !defined(EPD_FW_SMALL)
        case DRV_IC_UC8159:
            EPD_WriteCmd(UC81xx_DTM1);
            for (uint32_t j = 0; j < epd->height; j++) {
                for (uint32_t i = 0; i < wb; i++) {
                    for (uint8_t k = 0; k < 4; k++) {
                        EPD_WriteByte(0x33);
                    }
                }
            }
            break;
        case DRV_IC_JD79668:
        case DRV_IC_JD79665:
            wb = (epd->width + 3) / 4;  // 2bpp
            EPD_WriteCmd(UC81xx_DTM1);
            for (uint16_t i = 0; i < epd->height; i++) {
                for (uint16_t j = 0; j < wb; j++) {
                    EPD_WriteByte(0x55);
                }
            }
            break;
#endif
        default:
            EPD_FillRAM(UC81xx_DTM1, 0xFF, wb * epd->height);
            EPD_FillRAM(UC81xx_DTM2, 0xFF, wb * epd->height);
            break;
    }
    if (refresh) UC81xx_Refresh(epd);
}

void UC8176_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                       uint16_t h) {
    uint16_t wb = (w + 7) / 8;  // width bytes, bitmaps are padded
    x -= x % 8;                 // byte boundary
    w = wb * 8;                 // byte boundary
    if (x + w > epd->width || y + h > epd->height) return;

    EPD_WriteCmd(UC81xx_PTIN);  // partial in
    UC81xx_SetWindow(epd, x, y, w, h);

    // 局刷双帧: B/W 模式下 DTM1=OLD 旧帧, DTM2=NEW 新帧
    if (s_uc_partial_target && s_uc_frame_mode == 2) {
        EPD_WriteCmd(UC81xx_DTM1);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
        }
        EPD_WriteCmd(UC81xx_PTOUT);  // partial out
        return;
    }
    if (s_uc_partial_target && s_uc_frame_mode == 1) {
        EPD_WriteCmd(UC81xx_DTM2);  // 新帧
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
        }
        // 旧帧先填白, 第二遍(mode 2)会覆盖; 若第二遍不完整则残留区域为"白→白"不驱动
        EPD_WriteCmd(UC81xx_DTM1);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(0xFF);
        }
        EPD_WriteCmd(UC81xx_PTOUT);  // partial out
        return;
    }

    if (epd->color == COLOR_BWR || epd->ic == DRV_IC_UC8151) {
        EPD_WriteCmd(UC81xx_DTM1);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
        }
    }
    EPD_WriteCmd(UC81xx_DTM2);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < w / 8; j++) {
            if (epd->color == COLOR_BWR)
                EPD_WriteByte(color ? color[j + i * wb] : 0xFF);
            else
                EPD_WriteByte(black[j + i * wb]);
        }
    }
    EPD_WriteCmd(UC81xx_PTOUT);  // partial out
}

#if !defined(EPD_FW_SMALL)
static void UC8159_SendPixel(uint8_t black_data, uint8_t color_data) {
    uint8_t data;
    for (uint8_t j = 0; j < 8; j++) {
        if ((color_data & 0x80) == 0x00)
            data = 0x04;  // red
        else if ((black_data & 0x80) == 0x00)
            data = 0x00;  // black
        else
            data = 0x03;  // white
        data = (data << 4) & 0xFF;
        black_data = (black_data << 1) & 0xFF;
        color_data = (color_data << 1) & 0xFF;
        j++;
        if ((color_data & 0x80) == 0x00)
            data |= 0x04;  // red
        else if ((black_data & 0x80) == 0x00)
            data |= 0x00;  // black
        else
            data |= 0x03;  // white
        black_data = (black_data << 1) & 0xFF;
        color_data = (color_data << 1) & 0xFF;
        EPD_WriteByte(data);
    }
}

void UC8159_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                       uint16_t h) {
    uint16_t wb = (w + 7) / 8;  // width bytes, bitmaps are padded
    x -= x % 8;                 // byte boundary
    w = wb * 8;                 // byte boundary
    if (x + w > epd->width || y + h > epd->height) return;

    EPD_WriteCmd(UC81xx_PTIN);  // partial in
    UC81xx_SetWindow(epd, x, y, w, h);
    EPD_WriteCmd(UC81xx_DTM1);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < w / 8; j++) {
            uint8_t black_data = 0xFF;
            uint8_t color_data = 0xFF;
            if (black) black_data = black[j + i * wb];
            if (color) color_data = color[j + i * wb];
            UC8159_SendPixel(black_data, color_data);
        }
    }
    EPD_WriteCmd(UC81xx_PTOUT);  // partial out
}

void JD79668_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                        uint16_t h) {
    uint16_t wb = (w + 3) / 4;  // width bytes, bitmaps are padded
    x -= x % 4;                 // byte boundary
    w = wb * 4;                 // byte boundary
    if (x + w > epd->width || y + h > epd->height) return;

    UC81xx_SetWindow(epd, x, y, w, h);
    EPD_WriteCmd(UC81xx_DTM1);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < wb; j++) {
            // black buffer contains the packed 2bpp data
            // If black is NULL, write 0x55 (White: 01 01 01 01)
            EPD_WriteByte(black ? black[j + i * wb] : 0x55);
        }
    }
}

#endif

void UC81xx_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                       uint16_t h) {
    switch (epd->ic) {
#if !defined(EPD_FW_SMALL)
        case DRV_IC_UC8159:
            UC8159_WriteImage(epd, black, color, x, y, w, h);
            break;
        case DRV_IC_JD79668:
        case DRV_IC_JD79665:
            JD79668_WriteImage(epd, black, color, x, y, w, h);
            break;
#endif
        default:
            UC8176_WriteImage(epd, black, color, x, y, w, h);
            break;
    }
}

void UC81xx_WriteRam(epd_model_t* epd, bool begin, bool black, uint8_t* data, uint8_t len) {
    // BLE 流式传图绕过 GUI 渲染, 必须退出局刷会话, 下次重新完整初始化
    if (begin) UC81xx_InvalidatePartial(epd);
    if (begin && black) UC81xx_SetWindow(epd, 0, 0, epd->width, epd->height);
    switch (epd->ic) {
        case DRV_IC_UC8159:
        case DRV_IC_JD79665:
        case DRV_IC_JD79668:
            if (begin) EPD_WriteCmd(UC81xx_DTM1);
            EPD_WriteData(data, len);
            break;
        default:
            if (begin) {
                if (epd->color == COLOR_BWR)
                    EPD_WriteCmd(black ? UC81xx_DTM1 : UC81xx_DTM2);
                else
                    EPD_WriteCmd(UC81xx_DTM2);
            }
            EPD_WriteData(data, len);
            break;
    }
}

void UC81xx_Sleep(epd_model_t* epd) {
    s_uc_partial_requested = false;
    s_uc_partial_awake = false;
    s_uc_frame_mode = 0;
    UC81xx_PowerOff(epd);
    delay(100);
    EPD_Write(UC81xx_DSLP, 0xA5);
}

void UC81xx_ReleasePartial(epd_model_t* epd) {
    if (!uc_partial_target(epd)) return;
    UC81xx_Sleep(epd);
}

// Declare driver and models
static const epd_driver_t epd_drv_uc81xx = {
    .init = UC81xx_Init,
    .clear = UC81xx_Clear,
    .write_image = UC81xx_WriteImage,
    .write_ram = UC81xx_WriteRam,
    .refresh = UC81xx_Refresh,
    .sleep = UC81xx_Sleep,
    .read_temp = UC81xx_ReadTemp,
    .read_busy = UC81xx_ReadBusy,
};

#if defined(EPD_FW_SMALL)
// UC8151 2.9 寸 128x296 三色 / 黑白
const epd_model_t epd_uc8151_290_bwr = {UC8151_290_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8151, 128, 296};
const epd_model_t epd_uc8151_290_bw = {UC8151_290_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8151, 128, 296};
#else
// UC8176 400x300 Black/White
const epd_model_t epd_uc8176_420_bw = {UC8176_420_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8176, 400, 300};
// UC8176 400x300 Black/White/Red
const epd_model_t epd_uc8176_420_bwr = {UC8176_420_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8176, 400, 300};
// UC8159 600x448 Black/White
const epd_model_t epd_uc8159_583_bw = {UC8159_583_LOW_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8159, 600, 448};
// UC8159 600x448 Black/White/Red
const epd_model_t epd_uc8159_583_bwr = {UC8159_583_LOW_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8159, 600, 448};
// UC8159 640x384 Black/White
const epd_model_t epd_uc8159_750_bw = {UC8159_750_LOW_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8159, 640, 384};
// UC8159 640x384 Black/White/Red
const epd_model_t epd_uc8159_750_bwr = {UC8159_750_LOW_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8159, 640, 384};
// UC8179 648x480 Black/White
const epd_model_t epd_uc8179_583_bw = {UC8179_583_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8179, 648, 480};
// UC8179 648x480 Black/White/Red
const epd_model_t epd_uc8179_583_bwr = {UC8179_583_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8179, 648, 480};
// UC8179 800x480 Black/White
const epd_model_t epd_uc8179_750_bw = {UC8179_750_BW, COLOR_BW, &epd_drv_uc81xx, DRV_IC_UC8179, 800, 480};
// UC8179 800x480 Black/White/Red
const epd_model_t epd_uc8179_750_bwr = {UC8179_750_BWR, COLOR_BWR, &epd_drv_uc81xx, DRV_IC_UC8179, 800, 480};
// JD79668 400x300 Black/White/Red/Yellow
const epd_model_t epd_jd79668_420_bwry = {JD79668_420_BWRY, COLOR_BWRY, &epd_drv_uc81xx, DRV_IC_JD79668, 400, 300};
// JD79665 800x480 Black/White/Red/Yellow
const epd_model_t epd_jd79665_750_bwry = {JD79665_750_BWRY, COLOR_BWRY, &epd_drv_uc81xx, DRV_IC_JD79665, 800, 480};
// JD79665 648x480 Black/White/Red/Yellow
const epd_model_t epd_jd79665_583_bwry = {JD79665_583_BWRY, COLOR_BWRY, &epd_drv_uc81xx, DRV_IC_JD79665, 648, 480};
#endif
