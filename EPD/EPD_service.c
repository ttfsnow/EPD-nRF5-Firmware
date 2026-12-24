/* Copyright (c) 2012 Nordic Semiconductor. All Rights Reserved.
 *
 * The information contained herein is property of Nordic Semiconductor ASA.
 * Terms and conditions of usage are described in detail in NORDIC
 * SEMICONDUCTOR STANDARD SOFTWARE LICENSE AGREEMENT.
 *
 * Licensees are granted free, non-transferable use of the information. NO
 * WARRANTY of ANY KIND is provided. This heading must NOT be removed from
 * the file.
 *
 */

#include "EPD_service.h"

#include <stdio.h>
#include <string.h>

#include "strfmt.h"

#include "EPD_flash.h"
#include "EPD_driver.h"
#include "app_scheduler.h"
#include "ble_srv_common.h"
#include "main.h"
#include "nrf_delay.h"
#include "nrf_gpio.h"
#include "nrf_log.h"
#include "nrf_pwr_mgmt.h"
#include "sdk_macros.h"

#if defined(S112)
#if defined(EPD_FW_SMALL)
// 小屏固件默认 0x18 = SSD1680_213_LANDSCAPE_CCW (盒马价签 2.13寸 横屏逆时针)
#define EPD_CFG_52811 {0x14, 0x13, 0x06, 0x05, 0x04, 0x03, 0x02, 0x18, 0xFF, 0x12, 0x07}
#define EPD_CFG_52810 {0x14, 0x13, 0x12, 0x11, 0x10, 0x0F, 0x0E, 0x18, 0xFF, 0x0D, 0x02}
#else
// 大中屏固件默认 0x02 = SSD1619_420_BWR (4.2 寸三色 1619)
#define EPD_CFG_52811 {0x14, 0x13, 0x06, 0x05, 0x04, 0x03, 0x02, 0x02, 0xFF, 0x12, 0x07}
#define EPD_CFG_52810 {0x14, 0x13, 0x12, 0x11, 0x10, 0x0F, 0x0E, 0x02, 0xFF, 0x0D, 0x02}
#endif
#else
#define EPD_CFG_DEFAULT {0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x03, 0x09, 0x03}
// #define EPD_CFG_DEFAULT {0x05, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x01, 0x07}
#endif

// 外置 Flash / 槽位轮播状态
static epd_flash_cfg_t m_flash_cfg;
static bool m_flash_ready = false;
static uint8_t m_car_enabled = 0;
static uint8_t m_car_mask = 0;
static uint8_t m_car_slot = 0;
static uint16_t m_car_interval = 600;
static uint32_t m_car_last = 0;
static bool m_gui_pending = false;  // 防止多次切换模式时积压刷新任务

static bool flash_ensure(void) {
    if (m_flash_ready) return true;
    epd_flash_cfg_read(&m_flash_cfg);
    if (epd_flash_begin(&m_flash_cfg)) {
        m_flash_ready = true;
        return true;
    }
    return false;
}

static uint32_t rle_decompress_from(const uint8_t* src, uint32_t src_len, uint32_t* src_pos, uint8_t* dst,
                                    uint32_t dst_len) {
    uint32_t dst_pos = 0;
    while (*src_pos < src_len && dst_pos < dst_len) {
        uint8_t control = src[*src_pos];  // peek, don't consume yet
        if (control & 0x80) {             // repeat run
            uint32_t count = (control & 0x7F) + 3;
            if (*src_pos + 1 >= src_len) break;    // need value byte
            if (dst_pos + count > dst_len) break;  // won't fit — retry later
            (*src_pos)++;                          // consume control
            (*src_pos)++;                          // consume value
            uint8_t value = src[*src_pos - 1];
            for (uint32_t j = 0; j < count; j++) dst[dst_pos++] = value;
        } else {  // literal run
            uint32_t count = control + 1;
            if (*src_pos + 1 + count > src_len) break;  // need all literal bytes
            if (dst_pos + count > dst_len) break;       // won't fit — retry later
            (*src_pos)++;                               // consume control
            for (uint32_t j = 0; j < count; j++) dst[dst_pos++] = src[(*src_pos)++];
        }
    }
    return dst_pos;
}

// 2.13寸 JD79668 2bpp 三色型号已随 Flash 精简移除, 固件内不再有 2bpp 型号

#if defined(EPD_FW_SMALL)
static bool epd_is_290_model(epd_model_id_t id) {
    return id >= SSD1675_290_BWR && id <= SSD1608_290_BW;
}
#endif

// 面板物理竖装、实际横屏观看的型号: 返回 GFX_Rotate (0/1/2/3 = 0/90/180/270)
static uint8_t epd_model_rotation(epd_model_t* epd) {
#if defined(EPD_FW_SMALL)
    switch (epd->id) {
        case SSD1680_213_LANDSCAPE_CCW:
            return 3;  // 270: 日历/图片按横屏排版, 写屏时自动转 90°
        case SSD1680_213_LANDSCAPE_CW:
            return 1;  // 90: 反方向(画面上下颠倒时改用它)
        default:
            return epd_is_290_model(epd->id) ? 3 : 0;  // 2.9 寸横屏 270°; 0x16 不旋转
    }
#else
    return 0;
#endif
}

// 支持时钟模式局刷的型号: 小屏 2.13/2.9; 大中屏 4.2 SSD1619 / UC8176
static bool epd_partial_model(epd_model_t* epd) {
#if defined(EPD_FW_SMALL)
    return epd->id == SSD1680_213_LANDSCAPE_CCW || epd_is_290_model(epd->id);
#else
    return epd->id == SSD1619_420_BW || epd->id == SSD1619_420_BWR || epd->id == UC8176_420_BW ||
           epd->id == UC8176_420_BWR;
#endif
}

// 时钟类模式: 时钟模式与 4.2 寸日历时钟合并模式都按分钟刷新/局刷
static bool epd_mode_is_clock(uint8_t mode) { return mode == MODE_CLOCK || mode == MODE_CALENDAR_CLOCK; }

static void epd_gui_update(void* p_event_data, uint16_t event_size) {
    epd_gui_update_event_t* event = (epd_gui_update_event_t*)p_event_data;
    ble_epd_t* p_epd = event->p_epd;

    // 事件排队期间可能已经切到图片/槽位模式, 不要再覆盖屏幕
    if (p_epd->config.display_mode == MODE_PICTURE) {
        m_gui_pending = false;
        return;
    }
    // 用执行时的最新时间/模式, 避免排队后画出旧界面
    uint32_t now = timestamp();

    // 与参考固件调度器一致: 时钟类模式每分钟局刷; 整点(timestamp % 3600 == 0)及强制重绘全刷。
    bool is_clock = epd_mode_is_clock(p_epd->config.display_mode);
    bool want_partial = event->partial && is_clock && !event->force_full && (now % 3600 != 0);
    EPD_GPIO_Init();
    // 必须在 epd_init 前告知驱动本次是否局刷: 局刷走免软复位的模拟配置分支
    bool partial_ready = EPD_SetPartialRefresh((epd_model_id_t)p_epd->config.model_id, is_clock && want_partial);
    epd_model_t* epd = epd_init((epd_model_id_t)p_epd->config.model_id);
    p_epd->epd = epd;  // 供断连/切模式/BLE 命令正确结束局刷会话
    uint8_t rotation = epd_model_rotation(epd);
    bool rot90 = (rotation & 1) != 0;
#if defined(EPD_FW_SMALL)
    // 0x18 与东山固件一致: 窗口 X+8 后可见列 8..129 全部可用, 排版满幅 250x122, 无四周间隙
    // 2.9 寸 128x296 全 128 列可见, 横屏排版满幅 296x128 (紧凑布局同 2.13 寸)
    bool is_213_ccw = epd->id == SSD1680_213_LANDSCAPE_CCW;
    bool is_290 = epd_is_290_model(epd->id);
    bool full_bleed = is_213_ccw || is_290;
#else
    bool is_213_ccw = false;
    bool full_bleed = false;
#endif
    // 4.2 SSD1619 / UC8176 时钟局刷同样按双帧差分执行; 局刷期间禁止休眠/复位, 保持面板供电
    bool partial_model = epd_partial_model(epd);
    bool use_partial = partial_model && is_clock && partial_ready;
    gui_data_t data = {
        .mode = (display_mode_t)p_epd->config.display_mode,
        // 4.2 三色屏局刷借用红色 RAM 存旧帧, 时钟界面按黑白渲染(红色元素显示为黑色),
        // 保证黑/白两帧差分逻辑完整; 2.13 紧凑时钟本身不含红色, 保持原 3c 渲染不变
        .color = (use_partial && epd->id != SSD1680_213_LANDSCAPE_CCW && epd->color == COLOR_BWR)
                     ? COLOR_BW
                     : epd->color,
        // 旋转时排版尺寸取横屏(长边 x 可见短边), 面板仍按 128x250 / 128x296 初始化
        .width = rot90 ? (full_bleed ? epd->height : epd->height - 4) : epd->width,  // 旧方案左右各留 2px
        .height = rot90 ? (is_213_ccw ? epd->width - 6 : (full_bleed ? epd->width : 119))
                        : epd->height,  // 2.13 扣 6 列不可见; 2.9 满幅 128; 旧方案下移 9px
        .panel_width = rot90 ? epd->width : 0,
        .panel_height = rot90 ? epd->height : 0,
        .rotation = rotation,
        // 满幅方案边距清零(窗口已 +8); 旧方案: 128 RAM 列中不可见的列下移 9px 避开, 左右各留 2px
        .margin_x = (rot90 && !full_bleed) ? 2 : 0,
        .margin_y = (rot90 && !full_bleed) ? 9 : 0,
        .timestamp = now,
        .week_start = p_epd->config.week_start,
        .list = epd_list_buf(),
        .list_len = epd_list_length(),
        .temperature = epd->drv->read_temp(epd),
        .voltage = EPD_ReadVoltage(),
    };

    uint16_t dev_name_len = sizeof(data.ssid);
    uint32_t err_code = sd_ble_gap_device_name_get((uint8_t*)data.ssid, &dev_name_len);
    if (err_code == NRF_SUCCESS && dev_name_len > 0) data.ssid[dev_name_len] = '\0';

    // 时钟局刷: 当前画面写新帧 RAM, 上一分钟画面写旧帧 RAM, 由面板做新旧帧差分,
    // 整屏只更新变化的笔画。无需区域窗口或全帧缓存。
    // (SSD16xx: 新帧 0x24 / 旧帧 0x26; UC8176 黑白模式: 新帧 DTM2 / 旧帧 DTM1)
    if (partial_model && is_clock) {
        EPD_SetPartialRefresh(epd->id, use_partial);
        EPD_SetPartialFrameMode(epd, use_partial ? 1 : 0);
    } else {
        EPD_SetPartialRefresh(epd->id, false);
        EPD_SetPartialFrameMode(epd, 0);
    }

    DrawGUI(&data, (buffer_callback)epd->drv->write_image, epd);
    if (use_partial) {
        // 第二遍只重绘"上一分钟": 顶部日期/温度等保持当前值, 与参考固件做法一致
        data.timestamp = now - 60;
        EPD_SetPartialFrameMode(epd, 2);
        DrawGUI(&data, (buffer_callback)epd->drv->write_image, epd);
        EPD_SetPartialFrameMode(epd, 1);
    }
    epd->drv->refresh(epd);
    EPD_SetPartialFrameMode(epd, 0);

    if (partial_model && is_clock) {
        // 局刷/全刷后都保持面板供电与 RST 高, 仅释放 SPI; 下次定时更新免复位
        EPD_GPIO_UninitEx(true);
    } else {
        epd->drv->sleep(epd);
        nrf_delay_ms(200);  // for sleep
        EPD_GPIO_Uninit();
    }

    m_gui_pending = false;
    app_feed_wdt();
}

/**@brief Function for handling the @ref BLE_GAP_EVT_CONNECTED event from the S110 SoftDevice.
 *
 * @param[in] p_epd     EPD Service structure.
 * @param[in] p_ble_evt Pointer to the event received from BLE stack.
 */
static void on_connect(ble_epd_t* p_epd, ble_evt_t* p_ble_evt) {
    p_epd->conn_handle = p_ble_evt->evt.gap_evt.conn_handle;
    EPD_LED_SetEnabled(true);  // 连接期间允许 LED 指示
    EPD_GPIO_Init();
}

/**@brief Function for handling the @ref BLE_GAP_EVT_DISCONNECTED event from the S110 SoftDevice.
 *
 * @param[in] p_epd     EPD Service structure.
 * @param[in] p_ble_evt Pointer to the event received from BLE stack.
 */
static void on_disconnect(ble_epd_t* p_epd, ble_evt_t* p_ble_evt) {
    UNUSED_PARAMETER(p_ble_evt);
    p_epd->conn_handle = BLE_CONN_HANDLE_INVALID;
    EPD_LED_SetEnabled(false);  // 断开后 LED 保持熄灭, 定时局刷不闪灯
    if (p_epd->epd) {
        p_epd->epd->drv->sleep(p_epd->epd);
        nrf_delay_ms(200);  // for sleep
    }
    EPD_GPIO_Uninit();
}

static void epd_prepare_non_clock(ble_epd_t* p_epd) {
    if (!epd_mode_is_clock(p_epd->config.display_mode)) return;
    epd_model_t* epd = p_epd->epd;
    EPD_GPIO_Init();
    if (!epd) epd = epd_init((epd_model_id_t)p_epd->config.model_id);
    EPD_ReleasePartial(epd);
    EPD_GPIO_Uninit();
}

static void epd_update_display_mode(ble_epd_t* p_epd, display_mode_t mode) {
    if (p_epd->config.display_mode != mode) {
        // 离开时钟类模式: 结束局刷会话并断电, 否则下一次 init 会误以为面板仍保持唤醒
        if (epd_mode_is_clock(p_epd->config.display_mode) && !epd_mode_is_clock(mode)) epd_prepare_non_clock(p_epd);
        p_epd->config.display_mode = mode;
        epd_config_write(&p_epd->config);
    }
}

// ---- 外置 Flash 槽位: 扫描/显示/轮播(都在主循环调度上下文执行) ----
typedef struct {
    ble_epd_t* p_epd;
    uint8_t slot;
} epd_slot_event_t;

static void epd_flash_scan_handler(void* p_event_data, uint16_t event_size) {
    epd_slot_event_t* event = (epd_slot_event_t*)p_event_data;
    char buf[48];

    bool ok = epd_flash_scan(&m_flash_cfg);
    if (ok) {
        m_flash_ready = true;
        epd_flash_begin(&m_flash_cfg);
        snprintf(buf, sizeof(buf), "fscan=1,%d,%d,%d,%d", m_flash_cfg.cs, m_flash_cfg.clk, m_flash_cfg.mosi,
                 m_flash_cfg.miso);
    } else {
        m_flash_ready = false;
        snprintf(buf, sizeof(buf), "fscan=0");
    }
    ble_epd_string_send(event->p_epd, (uint8_t*)buf, strlen(buf));
    NRF_LOG_INFO("%s\n", buf);
}

static void epd_slot_show_handler(void* p_event_data, uint16_t event_size) {
    epd_slot_event_t* event = (epd_slot_event_t*)p_event_data;
    ble_epd_t* p_epd = event->p_epd;

    if (!flash_ensure()) return;

    epd_update_display_mode(p_epd, MODE_PICTURE);
    EPD_GPIO_Init();
    epd_model_t* epd = epd_init((epd_model_id_t)p_epd->config.model_id);
    bool ok = epd_flash_show_slot(epd, event->slot);
    EPD_GPIO_Uninit();

    char buf[24];
    snprintf(buf, sizeof(buf), ok ? "slot=%d ok" : "slot=%d err", event->slot + 1);
    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
    app_feed_wdt();
}

static void epd_slot_schedule(ble_epd_t* p_epd, uint8_t slot, void (*handler)(void*, uint16_t)) {
    epd_slot_event_t event = {p_epd, slot};
    app_sched_event_put(&event, sizeof(event), handler);
}

static void epd_send_time(ble_epd_t* p_epd) {
    char buf[20] = {0};
    snprintf(buf, 20, "t=%" PRIu32, timestamp());
    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
}

static void epd_send_mtu(ble_epd_t* p_epd) {
    char buf[20] = {0};
    snprintf(buf, sizeof(buf), "mtu=%d rle=1", p_epd->max_data_len);
    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
}

// 上报电池电压(上位机显示电量), 仅字符串通知, 不参与显示流程
static void epd_send_battery(ble_epd_t* p_epd) {
    char buf[16] = {0};
    uint16_t mv = EPD_ReadVoltage();
    snprintf(buf, sizeof(buf), "v=%d.%d", mv / 1000, (mv % 1000) / 100);
    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
}

static void epd_service_on_write(ble_epd_t* p_epd, uint8_t* p_data, uint16_t length) {
    NRF_LOG_DEBUG("[EPD]: on_write LEN=%d\n", length);
    NRF_LOG_HEXDUMP_DEBUG(p_data, length);
    if (p_data == NULL || length <= 0) return;

    switch (p_data[0]) {
        case EPD_CMD_SET_PINS:
            if (length < 8) return;

            p_epd->config.mosi_pin = p_data[1];
            p_epd->config.sclk_pin = p_data[2];
            p_epd->config.cs_pin = p_data[3];
            p_epd->config.dc_pin = p_data[4];
            p_epd->config.rst_pin = p_data[5];
            p_epd->config.busy_pin = p_data[6];
            p_epd->config.bs_pin = p_data[7];
            if (length > 8) p_epd->config.en_pin = p_data[8];
            epd_config_write(&p_epd->config);

            EPD_GPIO_Uninit();
            EPD_GPIO_Load(&p_epd->config);
            EPD_GPIO_Init();
            break;

        case EPD_CMD_INIT:
            p_epd->epd = epd_init((epd_model_id_t)(length > 1 ? p_data[1] : p_epd->config.model_id));
            if (p_epd->epd->id != p_epd->config.model_id) {
                p_epd->config.model_id = p_epd->epd->id;
                epd_config_write(&p_epd->config);
            }
            epd_send_mtu(p_epd);
            epd_send_time(p_epd);
            epd_send_battery(p_epd);
            break;

        case EPD_CMD_CLEAR:
            epd_update_display_mode(p_epd, MODE_PICTURE);
            if (p_epd->epd) {
                p_epd->epd->drv->init(p_epd->epd);
                p_epd->epd->drv->clear(p_epd->epd, length > 1 ? p_data[1] : true);
            }
            break;

        case EPD_CMD_SEND_COMMAND:
            if (length < 2) return;
            EPD_WriteCmd(p_data[1]);
            break;

        case EPD_CMD_SEND_DATA:
            EPD_WriteData(&p_data[1], length - 1);
            break;

        case EPD_CMD_REFRESH:
            // 必须先刷新再切模式: epd_update_display_mode 离开时钟类模式时会调用
            // epd_prepare_non_clock -> EPD_ReleasePartial 让面板进入深睡, 若放在 refresh
            // 之前, 面板处于休眠状态收不到刷新波形, 表现为从时钟/日历时钟模式切回图片时
            // 首次发送"提示发送完成但屏幕不刷新"。
            if (p_epd->epd) p_epd->epd->drv->refresh(p_epd->epd);
            epd_update_display_mode(p_epd, MODE_PICTURE);
            break;

        case EPD_CMD_SLEEP:
            if (p_epd->epd) p_epd->epd->drv->sleep(p_epd->epd);
            break;

        case EPD_CMD_SET_TIME: {
            if (length < 5) return;

            NRF_LOG_DEBUG("time: %02x %02x %02x %02x\n", p_data[1], p_data[2], p_data[3], p_data[4]);
            if (length > 5) NRF_LOG_DEBUG("timezone: %d\n", (int8_t)p_data[5]);

            uint32_t timestamp = (p_data[1] << 24) | (p_data[2] << 16) | (p_data[3] << 8) | p_data[4];
            timestamp += (length > 5 ? (int8_t)p_data[5] : 8) * 60 * 60;  // timezone
            set_timestamp(timestamp);
            epd_update_display_mode(p_epd, length > 6 ? (display_mode_t)p_data[6] : MODE_CALENDAR);
            ble_epd_on_timer(p_epd, timestamp, true);
        } break;

        case EPD_CMD_SET_WEEK_START:
            if (length < 2) return;
            if (p_data[1] < 7 && p_data[1] != p_epd->config.week_start) {
                p_epd->config.week_start = p_data[1];
                epd_config_write(&p_epd->config);
            }
            break;

        case EPD_CMD_WRITE_IMAGE: {
            if (length < 3) return;

            // BIT 0: black/red, BIT 1: begin, BIT 2: rle
            bool black = (p_data[1] & 0x01) == 0;
            bool begin = (p_data[1] & 0x02) != 0;
            bool rle = (p_data[1] & 0x04) != 0;

            uint16_t data_len = length - 2;
            uint8_t rle_out[UINT8_MAX];
            uint32_t src_pos = 0;

            if (rle) {
                while (src_pos < data_len) {
                    app_feed_wdt();
                    uint32_t out_len = rle_decompress_from(&p_data[2], data_len, &src_pos, rle_out, sizeof(rle_out));
                    if (out_len == 0) break;
                    if (p_epd->epd) p_epd->epd->drv->write_ram(p_epd->epd, begin, black, rle_out, (uint16_t)out_len);
                    begin = false;
                }
            } else {
                if (p_epd->epd) p_epd->epd->drv->write_ram(p_epd->epd, begin, black, &p_data[2], data_len);
            }
        } break;

        case EPD_CMD_SET_LIST: {
            if (length < 3) return;
            if (p_data[1] == 0xFF && p_data[2] == 0xFF) {  // 提交: 存 Flash 并按需重绘
                epd_list_save();
                if (p_epd->config.display_mode == MODE_TODO || p_epd->config.display_mode == MODE_TIMETABLE)
                    ble_epd_on_timer(p_epd, timestamp(), true);
                break;
            }
            uint16_t off = ((uint16_t)p_data[1] << 8) | p_data[2];
            uint16_t n = length - 3;
            if (off >= EPD_LIST_TEXT_MAX) return;
            if (off + n > EPD_LIST_TEXT_MAX) n = EPD_LIST_TEXT_MAX - off;
            memcpy(epd_list_buf() + off, &p_data[3], n);
            if (off + n > epd_list_length()) epd_list_set_length(off + n);
        } break;

        case EPD_CMD_SLOT: {
            if (length < 2) return;
            uint8_t op = p_data[1];
            char buf[40];

            switch (op) {
                case 0:  // 扫描 Flash 引脚(耗时较长, 放到主循环)
                    epd_slot_schedule(p_epd, 0, epd_flash_scan_handler);
                    break;
                case 1:  // 查询
                    if (flash_ensure()) {
                        snprintf(buf, sizeof(buf), "fid=%06x used=%02x", (unsigned)epd_flash_id(),
                                 epd_flash_used_mask());
                    } else {
                        snprintf(buf, sizeof(buf), "fid=0 used=0");
                    }
                    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
                    break;
                case 2:  // 开始写槽位
                    if (length < 3 || !flash_ensure()) return;
                    epd_flash_slot_begin(p_data[2]);
                    break;
                case 3:  // 槽位数据: [slot, plane, data...]
                    if (length < 5 || !flash_ensure()) return;
                    epd_flash_slot_data(p_data[2], p_data[3], &p_data[4], length - 4);
                    break;
                case 4:  // 提交: [slot, crc_hi, crc_lo]
                    if (length < 5 || !flash_ensure()) return;
                    snprintf(buf, sizeof(buf), "slot=%d %s", p_data[2] + 1,
                             epd_flash_slot_commit(p_data[2], ((uint16_t)p_data[3] << 8) | p_data[4]) ? "ok" : "err");
                    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
                    break;
                case 5:  // 立即显示槽位
                    if (length < 3) return;
                    epd_slot_schedule(p_epd, p_data[2], epd_slot_show_handler);
                    break;
                case 6:  // 轮播配置: [enabled, interval_hi, interval_lo, mask]
                    if (length < 6 || !flash_ensure()) return;
                    m_car_enabled = p_data[2] ? 1 : 0;
                    m_car_interval = ((uint16_t)p_data[3] << 8) | p_data[4];
                    if (m_car_interval < 10) m_car_interval = 10;
                    m_car_mask = p_data[5];
                    epd_flash_carousel_set(m_car_enabled, m_car_interval, m_car_mask);
                    m_car_slot = 0;
                    m_car_last = timestamp() - m_car_interval;  // 立即显示第一张
                    if (m_car_enabled) epd_update_display_mode(p_epd, MODE_PICTURE);
                    snprintf(buf, sizeof(buf), "car=%d,%d,%02x", m_car_enabled, m_car_interval, m_car_mask);
                    ble_epd_string_send(p_epd, (uint8_t*)buf, strlen(buf));
                    break;
                default:
                    break;
            }
        } break;

        case EPD_CMD_SET_CONFIG:
            if (length < 2) return;
            memcpy(&p_epd->config, &p_data[1], (length - 1 > EPD_CONFIG_SIZE) ? EPD_CONFIG_SIZE : length - 1);
            epd_config_write(&p_epd->config);
            break;

        case EPD_CMD_SYS_SLEEP:
            sleep_mode_enter();
            break;

        case EPD_CMD_SYS_RESET:
#if defined(S112)
            nrf_pwr_mgmt_shutdown(NRF_PWR_MGMT_SHUTDOWN_RESET);
#else
            NVIC_SystemReset();
#endif
            break;

        case EPD_CMD_CFG_ERASE:
            epd_config_clear(&p_epd->config);
            nrf_delay_ms(100);  // required
            NVIC_SystemReset();
            break;

        default:
            break;
    }
}

/**@brief Function for handling the @ref BLE_GATTS_EVT_WRITE event from the S110 SoftDevice.
 *
 * @param[in] p_epd     EPD Service structure.
 * @param[in] p_ble_evt Pointer to the event received from BLE stack.
 */
static void on_write(ble_epd_t* p_epd, ble_evt_t* p_ble_evt) {
    ble_gatts_evt_write_t* p_evt_write = &p_ble_evt->evt.gatts_evt.params.write;

    if ((p_evt_write->handle == p_epd->char_handles.cccd_handle) && (p_evt_write->len == 2)) {
        if (ble_srv_is_notification_enabled(p_evt_write->data)) {
            NRF_LOG_DEBUG("notification enabled\n");
            p_epd->is_notification_enabled = true;
            static uint16_t length = sizeof(epd_config_t);
            NRF_LOG_DEBUG("send epd config\n");
            uint32_t err_code = ble_epd_string_send(p_epd, (uint8_t*)&p_epd->config, length);
            if (err_code != NRF_ERROR_INVALID_STATE) APP_ERROR_CHECK(err_code);
        } else {
            p_epd->is_notification_enabled = false;
        }
    } else if (p_evt_write->handle == p_epd->char_handles.value_handle) {
        epd_service_on_write(p_epd, p_evt_write->data, p_evt_write->len);
    } else {
        // Do Nothing. This event is not relevant for this service.
    }
}

#if defined(S112)
void ble_epd_evt_handler(ble_evt_t const* p_ble_evt, void* p_context) {
    if (p_context == NULL || p_ble_evt == NULL) return;

    ble_epd_t* p_epd = (ble_epd_t*)p_context;
    ble_epd_on_ble_evt(p_epd, (ble_evt_t*)p_ble_evt);
}
#endif

void ble_epd_on_ble_evt(ble_epd_t* p_epd, ble_evt_t* p_ble_evt) {
    if ((p_epd == NULL) || (p_ble_evt == NULL)) {
        return;
    }

    switch (p_ble_evt->header.evt_id) {
        case BLE_GAP_EVT_CONNECTED:
            on_connect(p_epd, p_ble_evt);
            break;

        case BLE_GAP_EVT_DISCONNECTED:
            on_disconnect(p_epd, p_ble_evt);
            break;

        case BLE_GATTS_EVT_WRITE:
            on_write(p_epd, p_ble_evt);
            break;

        default:
            // No implementation needed.
            break;
    }
}

static uint32_t epd_service_init(ble_epd_t* p_epd) {
    ble_uuid_t ble_uuid = {0};
    ble_uuid128_t base_uuid = BLE_UUID_EPD_SVC_BASE;
    ble_add_char_params_t add_char_params;
    uint8_t app_version = APP_VERSION;

    VERIFY_SUCCESS(sd_ble_uuid_vs_add(&base_uuid, &ble_uuid.type));

    ble_uuid.type = ble_uuid.type;
    ble_uuid.uuid = BLE_UUID_EPD_SVC;
    VERIFY_SUCCESS(sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY, &ble_uuid, &p_epd->service_handle));

    memset(&add_char_params, 0, sizeof(add_char_params));
    add_char_params.uuid = BLE_UUID_EPD_CHAR;
    add_char_params.uuid_type = ble_uuid.type;
    add_char_params.max_len = BLE_EPD_MAX_DATA_LEN;
    add_char_params.init_len = sizeof(uint8_t);
    add_char_params.is_var_len = true;
    add_char_params.char_props.notify = 1;
    add_char_params.char_props.write = 1;
    add_char_params.char_props.write_wo_resp = 1;
    add_char_params.read_access = SEC_OPEN;
    add_char_params.write_access = SEC_OPEN;
    add_char_params.cccd_write_access = SEC_OPEN;

    VERIFY_SUCCESS(characteristic_add(p_epd->service_handle, &add_char_params, &p_epd->char_handles));

    memset(&add_char_params, 0, sizeof(add_char_params));
    add_char_params.uuid = BLE_UUID_APP_VER;
    add_char_params.uuid_type = ble_uuid.type;
    add_char_params.max_len = sizeof(uint8_t);
    add_char_params.init_len = sizeof(uint8_t);
    add_char_params.p_init_value = &app_version;
    add_char_params.char_props.read = 1;
    add_char_params.read_access = SEC_OPEN;

    return characteristic_add(p_epd->service_handle, &add_char_params, &p_epd->app_ver_handles);
}

void ble_epd_sleep_prepare(ble_epd_t* p_epd) {
    // Turn off led
    EPD_LED_OFF();
    // Prepare wakeup pin
    if (p_epd->config.wakeup_pin != 0xFF) {
        nrf_gpio_cfg_sense_input(p_epd->config.wakeup_pin, NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_SENSE_HIGH);
    }
}

uint32_t ble_epd_init(ble_epd_t* p_epd) {
    if (p_epd == NULL) return NRF_ERROR_NULL;

    // Initialize the service structure.
    p_epd->max_data_len = BLE_EPD_MAX_DATA_LEN;
    p_epd->conn_handle = BLE_CONN_HANDLE_INVALID;
    p_epd->is_notification_enabled = false;

    epd_config_init(&p_epd->config);
    epd_config_read(&p_epd->config);
    epd_list_read();

    // write default config
    if (epd_config_empty(&p_epd->config)) {
#if defined(S112)
        if (NRF_FICR->INFO.PART == 0x52810) {
            uint8_t cfg[] = EPD_CFG_52810;
            memcpy(&p_epd->config, cfg, sizeof(cfg));
        } else {
            uint8_t cfg[] = EPD_CFG_52811;
            memcpy(&p_epd->config, cfg, sizeof(cfg));
        }
#else
        uint8_t cfg[] = EPD_CFG_DEFAULT;
        memcpy(&p_epd->config, cfg, sizeof(cfg));
#endif
        if (p_epd->config.display_mode == 0xFF) p_epd->config.display_mode = MODE_CALENDAR;
        if (p_epd->config.week_start == 0xFF) p_epd->config.week_start = 0;
        epd_config_write(&p_epd->config);
    }

    // load config
    EPD_GPIO_Load(&p_epd->config);

    // 读取外置 Flash 中的轮播配置(若已扫描过引脚)
    if (flash_ensure()) {
        uint8_t en, mask;
        uint16_t interval;
        if (epd_flash_carousel_get(&en, &interval, &mask)) {
            m_car_enabled = en;
            m_car_interval = interval;
            m_car_mask = mask;
        }
    }
    m_car_last = timestamp();
    m_car_slot = 0;

    // blink LED on start
    EPD_LED_BLINK();

    // Add the service.
    return epd_service_init(p_epd);
}

uint32_t ble_epd_string_send(ble_epd_t* p_epd, uint8_t* p_string, uint16_t length) {
    if ((p_epd->conn_handle == BLE_CONN_HANDLE_INVALID) || (!p_epd->is_notification_enabled))
        return NRF_ERROR_INVALID_STATE;
    if (length > p_epd->max_data_len) return NRF_ERROR_INVALID_PARAM;

    ble_gatts_hvx_params_t hvx_params;

    memset(&hvx_params, 0, sizeof(hvx_params));

    hvx_params.handle = p_epd->char_handles.value_handle;
    hvx_params.p_data = p_string;
    hvx_params.p_len = &length;
    hvx_params.type = BLE_GATT_HVX_NOTIFICATION;

    return sd_ble_gatts_hvx(p_epd->conn_handle, &hvx_params);
}

void ble_epd_on_timer(ble_epd_t* p_epd, uint32_t timestamp, bool force_update) {
    // 设备端槽位轮播: 仅在未连接时运行, 避免和上位机传图抢 Flash
    if (m_car_enabled && m_car_mask && p_epd->conn_handle == BLE_CONN_HANDLE_INVALID &&
        (timestamp - m_car_last) >= m_car_interval) {
        uint8_t slot = m_car_slot;
        for (uint8_t i = 0; i < EPD_SLOT_COUNT; i++) {
            uint8_t s = (uint8_t)((m_car_slot + i) % EPD_SLOT_COUNT);
            if (m_car_mask & (1u << s)) {
                slot = s;
                break;
            }
        }
        m_car_slot = (uint8_t)((slot + 1) % EPD_SLOT_COUNT);
        m_car_last = timestamp;
        epd_slot_schedule(p_epd, slot, epd_slot_show_handler);
        return;
    }

    // 槽位轮播开启时, 不再绘制日历/时钟
    if (m_car_enabled) return;

    // Update calendar on 00:00:00, clock / calendar-clock on every minute
    if (force_update || (p_epd->config.display_mode == MODE_CALENDAR && timestamp % 86400 == 0) ||
        (epd_mode_is_clock(p_epd->config.display_mode) && timestamp % 60 == 0)) {
        if (m_gui_pending) return;  // 上一次刷新还没执行完, 不再排队
        // force_update 可能来自对时/切模式/列表提交: 这些都需要全刷重建
        epd_gui_update_event_t event = {p_epd, timestamp, !force_update, force_update};
        if (app_sched_event_put(&event, sizeof(epd_gui_update_event_t), epd_gui_update) == NRF_SUCCESS)
            m_gui_pending = true;
    }
}
