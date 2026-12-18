#include "EPD_driver.h"

bool SSD16xx_ReadBusy(epd_model_t* epd) { return EPD_ReadBusy(); }

static void SSD16xx_WaitBusy(uint16_t timeout) { EPD_WaitBusy(true, timeout); }

static void SSD16xx_Update(uint8_t seq) {
    EPD_Write(SSD16xx_DISP_CTRL2, seq);
    EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
}

// ---- 时钟分钟局刷状态 (0x18 / 4.2 SSD1619 0x02/0x04) ----
// 新帧写 0x24; 上一分钟的完整画面写 0x26; 整屏做差分, 无需区域帧缓存。
static bool s_partial_target = false;    // 当前型号支持局刷
static bool s_partial_requested = false; // 本次 refresh 走局刷
static bool s_partial_awake = false;     // 上次刷新后面板保持供电, 双 RAM 内容仍可信
static uint8_t s_frame_mode = 0;         // 0=正常双写, 1=只写新帧0x24, 2=只写旧帧0x26

static bool is_420_ssd1619(epd_model_t* epd) {
    return epd->id == SSD1619_420_BW || epd->id == SSD1619_420_BWR;
}

static bool partial_target(epd_model_t* epd) {
    return epd->id == SSD1680_213_LANDSCAPE_CCW || is_420_ssd1619(epd);
}

// 东山 2020 参考固件 (盒马 2.13寸 SSD1680) 的局刷波形 LUT, 159 字节
// (从参考固件 Flash 0x29064 的 LZSS 压缩流按 0x1a036 算法解压验证, 与此逐字节一致)
static const uint8_t ssd1680_partial_lut[159] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAA, 0xAA, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x06, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x22, 0x22, 0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x00, 0x22, 0x17, 0x41, 0xB0, 0x32, 0x36,
};

// 4.2 寸 SSD1619 (0x02/0x04) 局刷波形: 取自同主控 4.2 寸参考固件的 SSD1619 局刷 LUT。
// 前 70 字节写入 0x32, 后 6 字节为配套设置: 0x03 栅压 / 0x04 源压 3 字节 / 0x3a 虚行 / 0x3b 栅宽。
// 旧帧写 0x26、新帧写 0x24: 相同像素落在 LUT0/LUT3 不驱动, 仅黑↔白变化走 LUT1/LUT2 脉冲。
static const uint8_t ssd1619_partial_lut[70] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x82, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t ssd1619_partial_cfg[6] = {0x15, 0x41, 0xA8, 0x32, 0x21, 0x06};

int8_t SSD16xx_ReadTemp(epd_model_t* epd) {
    static int8_t s_last_temp = 25;
    // 4.2 SSD1619 局刷会话中不能走 0x22 B1 + 写 159 字节 SSD1680 LUT 的测温流程,
    // 否则会打断局刷会话; 直接沿用上次全刷读到的温度值。
    if (is_420_ssd1619(epd) && s_partial_requested) return s_last_temp;
    // 参考固件每次刷新前都执行温度测量(0x1dd10): 0x22 B1 + LUT + 0x20,
    // 固定延时 500ms 后 0x1B 读值。温度寄存器不过期, 局刷波形电压/帧数
    // 才准确; 跳过会导致粒子驱动不完全, 多次局刷后红色析出泛红。
    EPD_Write(SSD16xx_DISP_CTRL2, 0xB1);
    EPD_WriteCmd(SSD16xx_WRITE_LUT);
    EPD_WriteData((uint8_t*)ssd1680_partial_lut, sizeof(ssd1680_partial_lut));
    EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
    delay(500);  // 参考固件用固定延时, 非 WaitBusy
    EPD_WriteCmd(SSD16xx_TSENSOR_READ);
    s_last_temp = (int8_t)EPD_ReadByte();
    return s_last_temp;
}

static void SSD16xx_SetWindow(epd_model_t* epd, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    // 2.13寸横屏逆时针(0x18): 可见 122 列位于 RAM X 8..129, 窗口起点 +8
    // (与东山固件 write_ram 的 SetWindow(epd, 8, 0, w, h) 一致), 数据按位密排即可满幅显示
    if (epd->id == SSD1680_213_LANDSCAPE_CCW) x += 8;
    // 参考固件每次设窗前发 0x11(DATA_STOP, 参数 0x03) 结束上一段 RAM 传输
    EPD_Write(SSD16xx_DATA_STOP, 0x03);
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


bool SSD16xx_SetPartialRefresh(bool enable) {
    // 只有上一次刷新后未断电/未深睡, 0x26 里的上一帧才可信; 否则先全刷重建
    s_partial_requested = enable && s_partial_awake;
    return s_partial_requested;
}

void SSD16xx_SetPartialFrameMode(epd_model_t* epd, uint8_t mode) {
    if (partial_target(epd)) s_frame_mode = mode;
}

void SSD16xx_Init(epd_model_t* epd) {
    s_partial_target = partial_target(epd);
    // 仅分钟局刷沿用上一次的模拟/波形状态, 不做软复位; 全刷(整点/对时/首帧)仍完整复位
    if (s_partial_target && s_partial_awake && s_partial_requested) {
        if (is_420_ssd1619(epd)) {
            // 4.2 SSD1619 局刷: 保持上次刷新的寄存器与供电状态, 只恢复数据入口/窗口;
            // 局刷波形与电压由下一次 refresh 重新写入
            SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
            return;
        }
        // 与参考固件 mode!=0 分支一致: 补发 VCOM/驱动电压/边框/温度配置
        EPD_Write(SSD16xx_ENTRY_MODE, 0x03);  // Entry mode: X/Y 计数递增
        EPD_Write(SSD16xx_VCOM_VOLTAGE, 0x78);
        EPD_Write(SSD16xx_GDV_CTRL, 0x03);
        EPD_Write(SSD16xx_SDV_CTRL, 0x4B, 0xA8, 0x3A);
        EPD_Write(SSD16xx_BORDER_CTRL, 0x60);
        EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        return;
    }
    s_partial_requested = false;
    s_partial_awake = false;
    s_frame_mode = 0;

    EPD_Reset(true, 10);

    EPD_WriteCmd(SSD16xx_SW_RESET);
    SSD16xx_WaitBusy(200);

    EPD_Write(SSD16xx_BORDER_CTRL, 0x01);
    EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);

    SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
}

static void SSD16xx_Refresh(epd_model_t* epd) {
    EPD_DEBUG("refresh begin");

    // 0x18: 逐字节复刻东山 2020 参考固件 (0x1dd30 + 0x1dee0)。
    // 参考 0x1dee0 按 seq 的 bit4 分流: bit4==0(局刷 0xEC)先写 0x32 用户 LUT;
    // bit4==1(全刷 0xF7)跳过 LUT, 直接用面板 OTP 出厂全刷波形(含红粒子
    // 复位相位)。若全刷误用局刷 LUT, 红粒子无复位, 背景会逐次泛红。
    // 局刷: 0x21 00 00 + 0x22 EC + LUT + 0x20, 等 BUSY;
    // 全刷: 0x21 40/80 00 + 0x22 F7 + 0x20 (不写 LUT), 等 BUSY;
    // 之后仅重设窗口。参考固件无 0x83 收尾(0x1dd8c 为死代码, 勿模仿)。
    if (s_partial_target) {
        if (s_partial_requested) {
            if (is_420_ssd1619(epd)) {
                // 4.2 SSD1619 局刷: 0x21 00 00 + 70 字节局刷 LUT 与配套电压/时序 + 0x22 C7 + 0x20
                EPD_Write(SSD16xx_DISP_CTRL1, 0x00, 0x00);
                EPD_WriteCmd(SSD16xx_WRITE_LUT);
                EPD_WriteData((uint8_t*)ssd1619_partial_lut, sizeof(ssd1619_partial_lut));
                EPD_Write(SSD16xx_GDV_CTRL, ssd1619_partial_cfg[0]);
                EPD_Write(SSD16xx_SDV_CTRL, ssd1619_partial_cfg[1], ssd1619_partial_cfg[2],
                          ssd1619_partial_cfg[3]);
                EPD_Write(SSD16xx_VCOM_VOLTAGE, 0x26);
                EPD_Write(SSD16xx_DUMMY_LINE, ssd1619_partial_cfg[4]);
                EPD_Write(SSD16xx_GATE_LINE_WIDTH, ssd1619_partial_cfg[5]);
                SSD16xx_Update(0xC7);
                SSD16xx_WaitBusy(30000);
            } else {
                EPD_Write(SSD16xx_DISP_CTRL1, 0x00, 0x00);
                EPD_Write(SSD16xx_DISP_CTRL2, 0xEC);
                EPD_WriteCmd(SSD16xx_WRITE_LUT);
                EPD_WriteData((uint8_t*)ssd1680_partial_lut, sizeof(ssd1680_partial_lut));
                EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
                SSD16xx_WaitBusy(30000);
            }
        } else {
            EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);
            EPD_Write(SSD16xx_DISP_CTRL2, 0xF7);
            EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
            SSD16xx_WaitBusy(30000);
        }
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        s_partial_requested = false;
        s_partial_awake = true;  // 不发 0x10 深睡、不拉低 RST/EN, 下一分钟免复位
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

    EPD_FillRAM(SSD16xx_WRITE_RAM1, 0xFF, ram_bytes);
    EPD_FillRAM(SSD16xx_WRITE_RAM2, 0xFF, ram_bytes);

    if (refresh) SSD16xx_Refresh(epd);
}

void SSD16xx_WriteImage(epd_model_t* epd, uint8_t* black, uint8_t* color, uint16_t x, uint16_t y, uint16_t w,
                        uint16_t h) {
    uint16_t wb = (w + 7) / 8;  // width bytes, bitmaps are padded
    x -= x % 8;                 // byte boundary
    w = wb * 8;                 // byte boundary
    if (x + w > epd->width || y + h > epd->height) return;

    SSD16xx_SetWindow(epd, x, y, w, h);

    // 参考固件 frame_mode: 1=新帧只写 0x24, 2=旧帧只写 0x26(黑色数据), 0=正常双写
    if (s_partial_target && s_frame_mode == 2) {
        EPD_WriteCmd(SSD16xx_WRITE_RAM2);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
        }
        return;
    }

    EPD_WriteCmd(SSD16xx_WRITE_RAM1);
    for (uint16_t i = 0; i < h; i++) {
        for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
    }

    // 局刷第一遍(mode 1): 0x24 新帧写完后把 0x26 本区域填白(与参考固件一致)。
    // 随后第二遍(mode 2)会用旧帧覆盖; 若第二遍意外不完整, 填白可保证差分
    // 残留区域为"白→白"不驱动, 而不是用陈旧数据错误驱动
    if (s_partial_target && s_frame_mode == 1) {
        EPD_WriteCmd(SSD16xx_WRITE_RAM2);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(0xFF);
        }
        return;
    }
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
        // BLE 流式传图绕过 GUI 渲染, 必须退出局刷会话, 下次重新完整初始化
        if (black) SSD16xx_InvalidatePartial(epd);
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        if (epd->color == COLOR_BWR)
            EPD_WriteCmd(black ? SSD16xx_WRITE_RAM1 : SSD16xx_WRITE_RAM2);
        else
            EPD_WriteCmd(SSD16xx_WRITE_RAM1);
    }
    EPD_WriteData(data, len);
}

void SSD16xx_ReleasePartial(epd_model_t* epd) {
    if (!partial_target(epd)) return;
    s_partial_requested = false;
    s_partial_awake = false;
    s_frame_mode = 0;
    EPD_Write(SSD16xx_SLEEP_MODE, 0x01);
    delay(100);
}

// 仅丢弃局刷会话状态, 不操作面板 (供 BLE 流式传图等上下文使用)
void SSD16xx_InvalidatePartial(epd_model_t* epd) {
    if (!partial_target(epd)) return;
    s_partial_requested = false;
    s_partial_awake = false;
    s_frame_mode = 0;
}

void SSD16xx_Sleep(epd_model_t* epd) {
    s_partial_awake = false;
    s_partial_requested = false;
    s_frame_mode = 0;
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
// SSD16xx 通用时序 (与 0x16 同族 1bpp 双 RAM)
const epd_model_t epd_ssd16xx_360_bwr = {SSD16XX_360_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 240, 360};
