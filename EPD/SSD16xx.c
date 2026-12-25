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
#if !defined(EPD_FW_SMALL)
static bool s_partial_live = false;      // 4.2 SSD1619 局刷会话保持模拟/时钟开启, 首次初始化已完成
#endif
#if defined(EPD_FW_SMALL)
static uint16_t s_ssd_lut_len = 0; // 2.9 寸 SSD 实测 LUT 寄存器长度 (70/100/120/227)

static bool is_ssd_290(epd_model_t* epd) {
    return epd->ic == DRV_IC_SSD1680 || epd->ic == DRV_IC_SSD1675 || epd->ic == DRV_IC_SSD1608;
}
#else
static bool is_420_ssd1619(epd_model_t* epd) {
    return epd->id == SSD1619_420_BW || epd->id == SSD1619_420_BWR;
}
#endif

static bool partial_target(epd_model_t* epd) {
#if defined(EPD_FW_SMALL)
    return epd->id == SSD1680_213_LANDSCAPE_CCW || is_ssd_290(epd);
#else
    return is_420_ssd1619(epd);
#endif
}

#if defined(EPD_FW_SMALL)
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
#endif

#if !defined(EPD_FW_SMALL)
// 4.2 寸 SSD1619 (0x02/0x04) 局刷波形: 取自同主控 4.2 寸参考固件的 SSD1619 局刷 LUT。
// 前 70 字节写入 0x32, 后 6 字节为配套设置: 0x03 栅压 / 0x04 源压 3 字节 / 0x3a 虚行 / 0x3b 栅宽;
// 另需配套写 VCOM(0x2c)=0x26, 整套参数是参考固件调好的, 不要单独改 LUT/RP 或省掉 VCOM 写入。
// 旧帧写 0x26、新帧写 0x24: 相同像素落在 LUT0/LUT3 不驱动, 仅黑↔白变化走 LUT1/LUT2 脉冲。
static const uint8_t ssd1619_partial_lut[70] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x82, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t ssd1619_partial_cfg[6] = {0x15, 0x41, 0xA8, 0x32, 0x21, 0x06};
#endif

#if defined(EPD_FW_SMALL)
// ---- 2.9 寸 128x296 (SSD1680 / SSD1675 / SSD1608) 时钟局刷波形 ----
// SSD1680 部分刷新 LUT: 70 字节 + 6 字节配套配置 (0x03/0x04/0x2c/0x3a/0x3b)
static const uint8_t ssd1680_290_lut70[76] = {
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x15, 0x41, 0xA8, 0x32, 0x30, 0x0A,
};
// SSD1680 部分刷新 LUT (100 字节 LUT + 7 字节配套配置)
static const uint8_t ssd1680_290_lut100[107] = {
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x15, 0x41, 0xA8, 0x32, 0x50, 0x2C, 0x0B,
};
// SSD1675 部分刷新 LUT (120 字节)
static const uint8_t ssd1675_290_lut120[120] = {
    0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
// SSD1675 部分刷新 LUT 备选 (227 字节 LUT + 7 字节配套配置)
static const uint8_t ssd1675_290_lut227[234] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x9E, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x5E, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x9E,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x5E, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x22, 0x17, 0x41, 0xA8, 0x32, 0x08, 0x04
};
// SSD1608 2.9 寸 30 字节全刷 / 局刷 LUT
static const uint8_t ssd1608_290_lut_full[30] = {
    0x50, 0xAA, 0x55, 0xAA, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
static const uint8_t ssd1608_290_lut_partial[30] = {
    0x10, 0x18, 0x18, 0x08, 0x18, 0x18, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x13, 0x14, 0x44, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
#endif

int8_t SSD16xx_ReadTemp(epd_model_t* epd) {
    static int8_t s_last_temp = 25;
#if defined(EPD_FW_SMALL)
    if (epd->ic == DRV_IC_SSD1608) return 0;
    if (epd->ic == DRV_IC_SSD1680 || epd->ic == DRV_IC_SSD1675) {
        if (s_partial_requested) return s_last_temp;
        EPD_Write(SSD16xx_DISP_CTRL2, 0xB1);
        EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
        delay(500);
        EPD_WriteCmd(SSD16xx_TSENSOR_READ);
        s_last_temp = (int8_t)EPD_ReadByte();
        return s_last_temp;
    }
#else
    // 4.2 SSD1619 局刷会话中不能走 0x22 B1 测温流程, 否则会打断局刷会话;
    // 直接沿用上次全刷读到的温度值。
    if (is_420_ssd1619(epd) && s_partial_requested) return s_last_temp;
#endif
    // 参考固件每次刷新前都执行温度测量(0x1dd10): helper(0xB1) 的 bit4=1, 只写
    // 0x22 0xB1 + 0x20(使能时钟 + 加载温度 + 从 OTP 加载 LUT Mode1 + 关时钟),
    // 不写 0x32; 固定延时 500ms 后 0x1B 读值。温度寄存器不过期, 局刷波形
    // 电压/帧数才准确; 跳过会导致粒子驱动不完全, 多次局刷后红色析出泛红。
    // 大屏 4.2 SSD1619 同样不能写 159 字节 SSD1680 LUT (SSD1619 的 0x32 仅 70 字节),
    // 否则会污染 LUT 寄存器并在后续刷新中表现异常。
    EPD_Write(SSD16xx_DISP_CTRL2, 0xB1);
    EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
    delay(500);  // 参考固件用固定延时, 非 WaitBusy
    EPD_WriteCmd(SSD16xx_TSENSOR_READ);
    s_last_temp = (int8_t)EPD_ReadByte();
    return s_last_temp;
}

static void SSD16xx_SetWindow(epd_model_t* epd, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    // 2.13寸横屏逆时针(0x18): 可见 122 列位于 RAM X 8..129, 窗口起点 +8
    // (与东山固件 write_ram 的 SetWindow(epd, 8, 0, w, h) 一致), 数据按位密排即可满幅显示。
    // 2.9 寸 SSD1675/SSD1680 面板同理: 可见 128 列位于 RAM X 8..135, 窗口必须 +8,
    // 否则整体上移 8 行、顶部被裁掉(日历星期条被切), 底部空出 8 行。
    // SSD1608(128x296 RAM 无多余列) 与 UC8151 不加偏移。
    if (epd->id == SSD1680_213_LANDSCAPE_CCW || epd->ic == DRV_IC_SSD1675 || epd->ic == DRV_IC_SSD1680) x += 8;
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

#if defined(EPD_FW_SMALL)
// 参考固件探测方式: 向 LUT 寄存器写 0xA5 后读回, 首个非 0xA5 位置即该型号 LUT 深度
// (255 字节单次传输, 覆盖 70/100/120/227 四种长度; SDK SPI 单次上限 255)
static uint16_t SSD16xx_DetectLutLen(void) {
    uint8_t buf[255];
    for (uint16_t i = 0; i < sizeof(buf); i++) buf[i] = 0xA5;
    EPD_WriteCmd(SSD16xx_WRITE_LUT);
    EPD_WriteData(buf, sizeof(buf));
    EPD_WriteCmd(SSD16xx_READ_LUT);
    for (uint16_t i = 0; i < sizeof(buf); i++) buf[i] = 0;
    EPD_ReadData(buf, sizeof(buf));
    for (uint16_t i = 0; i < sizeof(buf); i++) {
        if (buf[i] != 0xA5) return i;
    }
    return 0;
}

// 按探测到的 LUT 深度选择 2.9 寸局刷 LUT (仅返回 LUT 本身, 不含表尾的配套配置字节)
static void SSD16xx_GetPartialLut(epd_model_t* epd, const uint8_t** lut, uint8_t* len) {
    if (epd->ic == DRV_IC_SSD1680) {
        bool alt = s_ssd_lut_len == 0x64;
        *lut = alt ? ssd1680_290_lut100 : ssd1680_290_lut70;
        *len = alt ? 100 : 70;
    } else if (s_ssd_lut_len == 0xE3) {
        *lut = ssd1675_290_lut227;
        *len = 227;
    } else {
        *lut = ssd1675_290_lut120;
        *len = (uint8_t)sizeof(ssd1675_290_lut120);
    }
}

// 2.9 寸 SSD 局刷 LUT 写入 + 配套电压/时序配置 (参考固件 0x1ca78 逻辑)
static void SSD16xx_ApplyPartialLut(epd_model_t* epd) {
    EPD_Write(SSD16xx_DISP_CTRL1, 0x00, 0x00);
    const uint8_t* lut;
    uint8_t len;
    SSD16xx_GetPartialLut(epd, &lut, &len);
    if (epd->ic == DRV_IC_SSD1680) {
        bool alt = s_ssd_lut_len == 0x64;
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)lut, len);
        EPD_Write(SSD16xx_GDV_CTRL, lut[len]);
        EPD_Write(SSD16xx_SDV_CTRL, lut[len + 1], lut[len + 2], lut[len + 3]);
        if (alt) {
            EPD_Write(SSD16xx_VCOM_VOLTAGE, lut[len + 4]);
            EPD_Write(SSD16xx_DUMMY_LINE, lut[len + 5]);
            EPD_Write(SSD16xx_GATE_LINE_WIDTH, lut[len + 6]);
        } else {
            EPD_Write(SSD16xx_VCOM_VOLTAGE, 0x26);
            EPD_Write(SSD16xx_DUMMY_LINE, lut[len + 4]);
            EPD_Write(SSD16xx_GATE_LINE_WIDTH, lut[len + 5]);
        }
    } else if (s_ssd_lut_len == 0xE3) {
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)lut, len);
        EPD_Write(0x3F, lut[len]);
        EPD_Write(SSD16xx_GDV_CTRL, lut[len + 1]);
        EPD_Write(SSD16xx_SDV_CTRL, lut[len + 2], lut[len + 3], lut[len + 4]);
        EPD_Write(SSD16xx_VCOM_VOLTAGE, lut[len + 5]);
    } else {
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)lut, len);
    }
    if (epd->color == COLOR_BW) {
        EPD_Write(0x37, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00);
    }
}

// 2.9 寸 SSD1680 / SSD1675 / SSD1608 寄存器配置;
// 全刷初始化与刷新后硬件复位(POR)的局刷初始化都要重发
static void SSD16xx_290_Config(epd_model_t* epd) {
    EPD_Write(SSD16xx_GDO_CTR, (epd->height - 1) & 0xFF, (epd->height - 1) >> 8, 0x00);
    if (epd->ic == DRV_IC_SSD1608) {
        // 单 RAM 经典 2.9 黑白: 不做软复位, 30 字节 LUT 在 refresh 时写入
        EPD_Write(SSD16xx_SOFTSTART, 0xD7, 0xD6, 0x9D);
        EPD_Write(SSD16xx_VCOM_VOLTAGE, 0xA8);
        EPD_Write(SSD16xx_DUMMY_LINE, 0x1A);
        EPD_Write(SSD16xx_GATE_LINE_WIDTH, 0x08);
        EPD_Write(SSD16xx_BORDER_CTRL, 0x03);
    } else {
        if (epd->ic == DRV_IC_SSD1680) {
            EPD_Write(SSD16xx_ANALOG_BLOCK_CTRL, 0x54);
            EPD_Write(SSD16xx_DIGITAL_BLOCK_CTRL, 0x3B);
            EPD_Write(SSD16xx_VCOM_CTRL, 0x04, 0x63);
            EPD_Write(SSD16xx_SOFTSTART, 0x8B, 0x9C, 0x96, 0x0F);
            EPD_Write(SSD16xx_BORDER_CTRL, 0x01);
        } else {
            EPD_Write(SSD16xx_BORDER_CTRL, 0x05);
        }
        EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);
        EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);
    }
}
#endif

void SSD16xx_Init(epd_model_t* epd) {
    s_partial_target = partial_target(epd);
    // 仅分钟局刷沿用上一次的模拟/波形状态, 不做软复位; 全刷(整点/对时/首帧)仍完整复位
    if (s_partial_target && s_partial_awake && s_partial_requested) {
#if defined(EPD_FW_SMALL)
        if (is_ssd_290(epd)) {
            // 上一分钟刷新后已把 RST 拉低释放, 面板回到 POR; SSD1680/SSD1675 需重发
            // 寄存器配置 (SSD1608 走 0xC4 不关模拟/时钟, 未做刷新后复位, 保持只设窗)
            if (epd->ic != DRV_IC_SSD1608) SSD16xx_290_Config(epd);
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
#else
        // 4.2 SSD1619 仿 UC8176: 仅在首次进入局刷会话(POR 后)做一次 SW Reset 和基础配置;
        // 之后会话内不再软/硬件复位, 保持模拟与时钟开启, 只重设窗口(波形/电压由 refresh 重发)。
        if (!s_partial_live) {
            EPD_WriteCmd(SSD16xx_SW_RESET);
            SSD16xx_WaitBusy(200);
            EPD_Write(SSD16xx_BORDER_CTRL, 0x01);
            EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);
            s_partial_live = true;
        }
#endif
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        return;
    }
    s_partial_requested = false;
    s_partial_awake = false;
    s_frame_mode = 0;
#if !defined(EPD_FW_SMALL)
    s_partial_live = false;
#endif

    EPD_Reset(true, 10);
#if defined(EPD_FW_SMALL)
    // ---- 2.9 寸 SSD1680 / SSD1675 / SSD1608 ----
    if (is_ssd_290(epd)) {
        if (epd->ic != DRV_IC_SSD1608) {
            EPD_WriteCmd(SSD16xx_SW_RESET);
            SSD16xx_WaitBusy(200);
            // 读取 LUT 寄存器深度, 用于选择对应的局刷波形表
            s_ssd_lut_len = SSD16xx_DetectLutLen();
        }
        SSD16xx_290_Config(epd);
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        return;
    }
#endif

    EPD_WriteCmd(SSD16xx_SW_RESET);
    SSD16xx_WaitBusy(200);

    EPD_Write(SSD16xx_BORDER_CTRL, 0x01);
    EPD_Write(SSD16xx_TSENSOR_CTRL, 0x80);

    SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
}

static void SSD16xx_Refresh(epd_model_t* epd) {
    EPD_DEBUG("refresh begin");

#if defined(EPD_FW_SMALL)
    if (epd->ic == DRV_IC_SSD1608) {
        // 单 RAM 2.9 黑白: 全刷/局刷切换 30 字节 LUT, 走 0xC4 更新序列
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)(s_partial_requested ? ssd1608_290_lut_partial : ssd1608_290_lut_full), 30);
        SSD16xx_Update(0xC4);
        SSD16xx_WaitBusy(30000);
        EPD_WriteCmd(0xFF);  // NOP
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        s_partial_requested = false;
        s_partial_awake = true;
        EPD_DEBUG("refresh end");
        return;
    }
    if (epd->ic == DRV_IC_SSD1680 || epd->ic == DRV_IC_SSD1675) {
        if (s_partial_requested) {
            SSD16xx_ApplyPartialLut(epd);
            SSD16xx_Update(epd->ic == DRV_IC_SSD1680 ? 0xC7 : 0xFF);
        } else {
            EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);
            SSD16xx_Update(0xF7);
        }
        SSD16xx_WaitBusy(30000);
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
        // 与 2.13 及参考固件 0x1dd8c + 0x1c590 一致: 刷新后补发 0x22 0x83(使能时钟 +
        // Disable Analog + Disable clock) + 本型号局刷 LUT + 0x20 关掉模拟/时钟,
        // 再把 RST 拉低释放做硬件复位, 让面板回到 POR 空闲态; 否则面板停在
        // 关电状态, 下一分钟局刷的寄存器写入不生效, 画面会一次比一次浅。
        // 2.9 的 LUT 长度/内容按 SSD1680/SSD1675 与探测结果选择, 不能写死 159 字节。
        const uint8_t* lut;
        uint8_t len;
        SSD16xx_GetPartialLut(epd, &lut, &len);
        EPD_Write(SSD16xx_DISP_CTRL2, 0x83);
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)lut, len);
        EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
        EPD_GPIO_ResetPanel();
        s_partial_requested = false;
        s_partial_awake = true;
        EPD_DEBUG("refresh end");
        return;
    }
#endif

    // 0x18 / 4.2 SSD1619: 时钟局刷双帧差分
    if (s_partial_target) {
        if (s_partial_requested) {
#if defined(EPD_FW_SMALL)
            // 2.13 寸 (0x18) 局刷: 0x21 00 00 + 0x22 EC + LUT 159 字节 + 0x20
            EPD_Write(SSD16xx_DISP_CTRL1, 0x00, 0x00);
            EPD_Write(SSD16xx_DISP_CTRL2, 0xEC);
            EPD_WriteCmd(SSD16xx_WRITE_LUT);
            EPD_WriteData((uint8_t*)ssd1680_partial_lut, sizeof(ssd1680_partial_lut));
            EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
            SSD16xx_WaitBusy(30000);
#else
            // 4.2 SSD1619 仿 UC8176: 写局刷 LUT/电压后保持模拟与时钟开启, 先 Enable clock+analog
            // 再仅执行 Display Mode 1; 不再用 0xC7 关掉模拟/时钟, 避免每轮关电导致静态区域变浅。
            EPD_Write(SSD16xx_DISP_CTRL1, 0x00, 0x00);
            EPD_WriteCmd(SSD16xx_WRITE_LUT);
            EPD_WriteData((uint8_t*)ssd1619_partial_lut, sizeof(ssd1619_partial_lut));
            EPD_Write(SSD16xx_GDV_CTRL, ssd1619_partial_cfg[0]);
            EPD_Write(SSD16xx_SDV_CTRL, ssd1619_partial_cfg[1], ssd1619_partial_cfg[2],
                      ssd1619_partial_cfg[3]);
            EPD_Write(SSD16xx_VCOM_VOLTAGE, 0x26);
            EPD_Write(SSD16xx_DUMMY_LINE, ssd1619_partial_cfg[4]);
            EPD_Write(SSD16xx_GATE_LINE_WIDTH, ssd1619_partial_cfg[5]);
            SSD16xx_Update(0xC0);
            SSD16xx_WaitBusy(2000);
            SSD16xx_Update(0x04);
            SSD16xx_WaitBusy(30000);
#endif
        } else {
            EPD_Write(SSD16xx_DISP_CTRL1, epd->color == COLOR_BWR ? 0x80 : 0x40, 0x00);
            EPD_Write(SSD16xx_DISP_CTRL2, 0xF7);
            EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
            SSD16xx_WaitBusy(30000);
        }
        SSD16xx_SetWindow(epd, 0, 0, epd->width, epd->height);
#if defined(EPD_FW_SMALL)
        // 与参考固件 0x1dd8c + 0x1c590 一致: 刷新后补发 0x22 0x83(使能时钟 +
        // Disable Analog + Disable clock) + 局刷 LUT + 0x20 关掉模拟/时钟,
        // 再把 RST 拉低释放做硬件复位, 让面板回到 POR 空闲态; 否则面板停在
        // 关电状态, 下一分钟局刷的寄存器写入不生效, 画面会一次比一次浅。
        EPD_Write(SSD16xx_DISP_CTRL2, 0x83);
        EPD_WriteCmd(SSD16xx_WRITE_LUT);
        EPD_WriteData((uint8_t*)ssd1680_partial_lut, sizeof(ssd1680_partial_lut));
        EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
        EPD_GPIO_ResetPanel();
#else
        if (!s_partial_requested) {
            // 全刷收尾仍回 POR 空闲态; 局刷保持模拟/时钟开启, 不做 0x83 关电和 RST 复位
            EPD_Write(SSD16xx_DISP_CTRL2, 0x83);
            EPD_WriteCmd(SSD16xx_WRITE_LUT);
            EPD_WriteData((uint8_t*)ssd1619_partial_lut, sizeof(ssd1619_partial_lut));
            EPD_WriteCmd(SSD16xx_MASTER_ACTIVATE);
            EPD_GPIO_ResetPanel();
            s_partial_live = false;
        }
#endif
        s_partial_requested = false;
        s_partial_awake = true;  // 局刷会话保持: 不拉低 EN, 下一分钟免重新全刷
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

#if defined(EPD_FW_SMALL)
    if (epd->ic == DRV_IC_SSD1608) {
        EPD_FillRAM(SSD16xx_WRITE_RAM1, 0xFF, ram_bytes);
    } else if (epd->ic == DRV_IC_SSD1680) {
        // SSD1680 2.9: 使用 0x46/0x47 自动写固定图案清屏
        EPD_Write(SSD16xx_AUTO_WRITE_RED_RAM, 0xE5);
        SSD16xx_WaitBusy(UINT16_MAX);
        EPD_Write(SSD16xx_AUTO_WRITE_BW_RAM, 0xE5);
        SSD16xx_WaitBusy(UINT16_MAX);
    } else
#endif
    {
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

#if defined(EPD_FW_SMALL)
    // 单 RAM 2.9 黑白 (SSD1608): 仅写 0x24; 局刷第二遍旧帧重绘直接忽略
    if (epd->ic == DRV_IC_SSD1608) {
        if (s_partial_target && s_frame_mode == 2) return;
        EPD_WriteCmd(SSD16xx_WRITE_RAM1);
        for (uint16_t i = 0; i < h; i++) {
            for (uint16_t j = 0; j < w / 8; j++) EPD_WriteByte(black ? black[j + i * wb] : 0xFF);
        }
        return;
    }
#endif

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
#if !defined(EPD_FW_SMALL)
    s_partial_live = false;
#endif
    EPD_Write(SSD16xx_SLEEP_MODE, 0x01);
    delay(100);
}

// 仅丢弃局刷会话状态, 不操作面板 (供 BLE 流式传图等上下文使用)
void SSD16xx_InvalidatePartial(epd_model_t* epd) {
    if (!partial_target(epd)) return;
    s_partial_requested = false;
    s_partial_awake = false;
    s_frame_mode = 0;
#if !defined(EPD_FW_SMALL)
    s_partial_live = false;
#endif
}

void SSD16xx_Sleep(epd_model_t* epd) {
    s_partial_awake = false;
    s_partial_requested = false;
    s_frame_mode = 0;
#if !defined(EPD_FW_SMALL)
    s_partial_live = false;
#endif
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

#if defined(EPD_FW_SMALL)
// SSD1680/SSD1675 128x250 (2.13寸) Black/White/Red, 1bpp 双 RAM 方案
// 注: SSD1680 命令兼容, 驱动复用 SSD1619 (DRV_IC_SSD1619)
const epd_model_t epd_ssd1680_213_portrait = {SSD1680_213_PORTRAIT, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// 同上, 横屏(顺时针 90°)
const epd_model_t epd_ssd1680_213_landscape_cw = {SSD1680_213_LANDSCAPE_CW, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// 同上, 横屏(逆时针 90°)
const epd_model_t epd_ssd1680_213_landscape_ccw = {SSD1680_213_LANDSCAPE_CCW, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 128, 250};
// SSD16xx 通用时序 (与 0x16 同族 1bpp 双 RAM)
const epd_model_t epd_ssd16xx_360_bwr = {SSD16XX_360_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 240, 360};
// 2.9 寸 128x296 黑白 / 三色 (横屏 270° 紧凑排版在 epd_service 中处理)
const epd_model_t epd_ssd1675_290_bwr = {SSD1675_290_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1675, 128, 296};
const epd_model_t epd_ssd1675_290_bw = {SSD1675_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1675, 128, 296};
const epd_model_t epd_ssd1680_290_bwr = {SSD1680_290_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 296};
const epd_model_t epd_ssd1680_290_bw = {SSD1680_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1680, 128, 296};
const epd_model_t epd_ssd1608_290_bw = {SSD1608_290_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1608, 128, 296};
#else
// SSD1619 400x300 Black/White/Red
const epd_model_t epd_ssd1619_420_bwr = {SSD1619_420_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1619, 400, 300};
// SSD1619 400x300 Black/White
const epd_model_t epd_ssd1619_420_bw = {SSD1619_420_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1619, 400, 300};
// SSD1677 880x528 Black/White/Red
const epd_model_t epd_ssd1677_750_bwr = {SSD1677_750_HD_BWR, COLOR_BWR, &epd_drv_ssd16xx, DRV_IC_SSD1677, 880, 528};
// SSD1677 880x528 Black/White
const epd_model_t epd_ssd1677_750_bw = {SSD1677_750_HD_BW, COLOR_BW, &epd_drv_ssd16xx, DRV_IC_SSD1677, 880, 528};
#endif
