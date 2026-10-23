#include "EPD_flash.h"

#include <string.h>

#include "app_error.h"
#include "fds.h"
#include "nrf_gpio.h"
#include "nrf_log.h"

#define FLASH_CFG_FILE_ID 0x0002
#define FLASH_CFG_REC_KEY 0x0001
#define SLOT_MAGIC 0x314C5345  // "ESL1"
#define SLOT_META_ADDR 0x000000
#define SLOT_BASE_ADDR 0x001000  // 第 0 扇区存元数据, 槽位从 4KB 开始

// 元数据(只占第 0 扇区第一页, 其余保留)
typedef struct {
    uint32_t magic;
    uint8_t enabled;
    uint8_t used_mask;    // 已写入数据的槽位
    uint16_t interval_s;
    uint8_t car_mask;     // 参与轮播的槽位
    uint8_t reserved[3];
    uint16_t crc[EPD_SLOT_COUNT];
} slot_meta_t;

// ------------------------- 位 bang SPI -------------------------
static uint8_t m_cs, m_clk, m_mosi, m_miso;
static bool m_pins_ok;
static bool m_shared;  // 与屏幕 SPI 共用引脚时需要 suspend/resume
static slot_meta_t m_meta;

static void bb_delay(void) {
    for (volatile uint8_t i = 0; i < 8; i++) __NOP();
}

static void bb_begin(void) {
    nrf_gpio_pin_write(m_cs, 1);
    nrf_gpio_pin_write(m_clk, 0);
    nrf_gpio_pin_write(m_mosi, 0);
}
static inline void bb_cs(uint8_t v) { nrf_gpio_pin_write(m_cs, v); }

static uint8_t bb_xfer(uint8_t v) {
    uint8_t r = 0;
    for (uint8_t i = 0; i < 8; i++) {
        nrf_gpio_pin_write(m_clk, 0);
        nrf_gpio_pin_write(m_mosi, (v & 0x80) ? 1 : 0);
        bb_delay();
        nrf_gpio_pin_write(m_clk, 1);
        r = (uint8_t)((r << 1) | (nrf_gpio_pin_read(m_miso) ? 1 : 0));
        v <<= 1;
        bb_delay();
    }
    nrf_gpio_pin_write(m_clk, 0);
    return r;
}

static void fl_read(uint32_t addr, uint8_t* buf, uint16_t len) {
    if (!m_pins_ok) return;
    bb_cs(0);
    bb_xfer(0x03);
    bb_xfer((uint8_t)(addr >> 16));
    bb_xfer((uint8_t)(addr >> 8));
    bb_xfer((uint8_t)addr);
    for (uint16_t i = 0; i < len; i++) buf[i] = bb_xfer(0xFF);
    bb_cs(1);
}

static uint8_t fl_status(void) {
    bb_cs(0);
    bb_xfer(0x05);
    uint8_t s = bb_xfer(0xFF);
    bb_cs(1);
    return s;
}

static void fl_wait(void) {
    while (fl_status() & 0x01) {
    }
    bb_delay();
}

static void fl_wren(void) {
    bb_cs(0);
    bb_xfer(0x06);
    bb_cs(1);
}

static void fl_erase4k(uint32_t addr) {
    fl_wren();
    bb_cs(0);
    bb_xfer(0x20);
    bb_xfer((uint8_t)(addr >> 16));
    bb_xfer((uint8_t)(addr >> 8));
    bb_xfer((uint8_t)addr);
    bb_cs(1);
    fl_wait();
}

static void fl_prog(uint32_t addr, const uint8_t* buf, uint16_t len) {
    fl_wren();
    bb_cs(0);
    bb_xfer(0x02);
    bb_xfer((uint8_t)(addr >> 16));
    bb_xfer((uint8_t)(addr >> 8));
    bb_xfer((uint8_t)addr);
    for (uint16_t i = 0; i < len; i++) bb_xfer(buf[i]);
    bb_cs(1);
    fl_wait();
}

// 与屏幕 SPI 共用 CLK/MOSI 时, 访问 Flash 前要释放硬件 SPI
static void fl_lock(void) {
    if (m_shared) EPD_SPI_Suspend();
}
static void fl_unlock(void) {
    if (m_shared) EPD_SPI_Resume();
}

static void fl_cfg_pins(uint8_t cs, uint8_t clk, uint8_t mosi, uint8_t miso) {
    m_cs = cs;
    m_clk = clk;
    m_mosi = mosi;
    m_miso = miso;
    nrf_gpio_cfg_output(cs);
    nrf_gpio_cfg_output(clk);
    nrf_gpio_cfg_output(mosi);
    nrf_gpio_cfg_input(miso, NRF_GPIO_PIN_NOPULL);
    bb_begin();
}

// 候选引脚: 排除屏幕引脚(0.02~0.07/0.18~0.20 单独处理)、LED、RESET、NFC
static const uint8_t m_cand[] = {8, 11, 12, 13, 14, 15, 16, 17, 19, 20, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};

static bool fl_try(uint8_t cs, uint8_t clk, uint8_t mosi, uint8_t miso, uint8_t* id) {
    // 每次尝试前把所有候选脚复位为输入, 避免上一次尝试遗留的输出电平干扰 Flash
    for (uint8_t i = 0; i < sizeof(m_cand); i++) nrf_gpio_cfg_default(m_cand[i]);
    fl_cfg_pins(cs, clk, mosi, miso);
    m_pins_ok = true;
    bb_cs(0);
    bb_xfer(0x9F);
    id[0] = bb_xfer(0xFF);
    id[1] = bb_xfer(0xFF);
    id[2] = bb_xfer(0xFF);
    bb_cs(1);
    m_pins_ok = false;
    return (id[0] == 0x85 && id[1] != 0x00 && id[1] != 0xFF && id[2] != 0x00 && id[2] != 0xFF);
}

bool epd_flash_scan(epd_flash_cfg_t* cfg) {
    uint8_t id[3];
    bool found = false;
    uint8_t cs = 0, clk = 0, mosi = 0, miso = 0;

    EPD_SPI_Suspend();  // 若 Flash 与屏幕共用 SCK/MOSI, 必须先释放

    // 先试最常见的共用屏幕 SPI (CLK=0.19, MOSI=0.20)
    for (uint8_t a = 0; a < sizeof(m_cand) && !found; a++) {
        for (uint8_t b = 0; b < sizeof(m_cand) && !found; b++) {
            if (a == b) continue;
            if (fl_try(m_cand[b], 19, 20, m_cand[a], id)) {
                cs = m_cand[b];
                clk = 19;
                mosi = 20;
                miso = m_cand[a];
                found = true;
            }
        }
    }

    // 再全组合扫描(4 根独立线)
    for (uint8_t i = 0; i < sizeof(m_cand) && !found; i++) {
        for (uint8_t j = 0; j < sizeof(m_cand) && !found; j++) {
            if (j == i) continue;
            for (uint8_t k = 0; k < sizeof(m_cand) && !found; k++) {
                if (k == i || k == j) continue;
                for (uint8_t l = 0; l < sizeof(m_cand); l++) {
                    if (l == i || l == j || l == k) continue;
                    if (fl_try(m_cand[i], m_cand[j], m_cand[k], m_cand[l], id)) {
                        cs = m_cand[i];
                        clk = m_cand[j];
                        mosi = m_cand[k];
                        miso = m_cand[l];
                        found = true;
                        break;
                    }
                }
            }
        }
    }

    if (found) {
        cfg->magic = EPD_FLASH_CFG_MAGIC;
        cfg->cs = cs;
        cfg->clk = clk;
        cfg->mosi = mosi;
        cfg->miso = miso;
        epd_flash_cfg_write(cfg);
        fl_cfg_pins(cs, clk, mosi, miso);
        m_pins_ok = true;
        m_shared = (clk == 19 || clk == 20 || mosi == 19 || mosi == 20);
    } else {
        // 扫描失败后恢复输入, 避免影响其它引脚
        for (uint8_t i = 0; i < sizeof(m_cand); i++) nrf_gpio_cfg_default(m_cand[i]);
    }

    EPD_SPI_Resume();
    return found;
}

bool epd_flash_begin(const epd_flash_cfg_t* cfg) {
    if (cfg->magic != EPD_FLASH_CFG_MAGIC) return false;
    m_shared = (cfg->clk == 19 || cfg->clk == 20 || cfg->mosi == 19 || cfg->mosi == 20);
    fl_lock();
    fl_cfg_pins(cfg->cs, cfg->clk, cfg->mosi, cfg->miso);
    m_pins_ok = true;
    uint8_t id[3];
    bb_cs(0);
    bb_xfer(0x9F);
    id[0] = bb_xfer(0xFF);
    id[1] = bb_xfer(0xFF);
    id[2] = bb_xfer(0xFF);
    bb_cs(1);
    if (!(id[0] == 0x85 && id[1] != 0x00 && id[1] != 0xFF)) {
        m_pins_ok = false;
        fl_unlock();
        return false;
    }
    fl_read(SLOT_META_ADDR, (uint8_t*)&m_meta, sizeof(m_meta));
    if (m_meta.magic != SLOT_MAGIC) {
        memset(&m_meta, 0xFF, sizeof(m_meta));
        m_meta.magic = SLOT_MAGIC;
        m_meta.enabled = 0;
        m_meta.used_mask = 0;
        m_meta.interval_s = 600;
        m_meta.car_mask = 0;
        memset(m_meta.reserved, 0, sizeof(m_meta.reserved));
        memset(m_meta.crc, 0xFF, sizeof(m_meta.crc));
    }
    fl_unlock();
    return true;
}

uint32_t epd_flash_id(void) {
    if (!m_pins_ok) return 0;
    bb_cs(0);
    bb_xfer(0x9F);
    uint32_t id = ((uint32_t)bb_xfer(0xFF) << 16) | ((uint32_t)bb_xfer(0xFF) << 8) | bb_xfer(0xFF);
    bb_cs(1);
    return id;
}

// ------------------------- 元数据 -------------------------
static bool meta_write(void) {
    if (!m_pins_ok) return false;
    fl_erase4k(SLOT_META_ADDR);
    fl_prog(SLOT_META_ADDR, (const uint8_t*)&m_meta, sizeof(m_meta));
    return true;
}

uint8_t epd_flash_used_mask(void) { return m_meta.used_mask; }

bool epd_flash_carousel_get(uint8_t* enabled, uint16_t* interval, uint8_t* mask) {
    if (!m_pins_ok) return false;
    *enabled = m_meta.enabled;
    *interval = m_meta.interval_s;
    *mask = m_meta.car_mask;
    return true;
}

bool epd_flash_carousel_set(uint8_t enabled, uint16_t interval, uint8_t mask) {
    if (!m_pins_ok) return false;
    m_meta.enabled = enabled;
    m_meta.interval_s = interval ? interval : 600;
    m_meta.car_mask = mask;
    return meta_write();
}

// ------------------------- 槽位写入 -------------------------
static uint8_t m_wslot, m_wplane;
static uint16_t m_woff, m_wlen, m_crc;
static uint8_t m_wbuf[256];
static bool m_wactive;

uint32_t slot_addr(uint8_t slot) { return SLOT_BASE_ADDR + (uint32_t)slot * EPD_SLOT_SIZE; }

bool epd_flash_slot_begin(uint8_t slot) {
    if (!m_pins_ok || slot >= EPD_SLOT_COUNT) return false;
    uint32_t base = slot_addr(slot);
    fl_lock();
    fl_erase4k(base);
    fl_erase4k(base + EPD_PLANE_SIZE);
    m_wslot = slot;
    m_wplane = 0;
    m_woff = 0;
    m_wlen = 0;
    m_crc = 0xFFFF;
    m_wactive = true;
    fl_unlock();
    return true;
}

static uint16_t crc16_step(uint16_t crc, uint8_t b) {
    crc ^= (uint16_t)b << 8;
    for (uint8_t i = 0; i < 8; i++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    return crc;
}

static void slot_flush(void) {
    if (!m_wlen) return;
    uint32_t addr = slot_addr(m_wslot) + (uint32_t)m_wplane * EPD_PLANE_SIZE + m_woff;
    fl_prog(addr, m_wbuf, m_wlen);
    m_woff += m_wlen;
    m_wlen = 0;
}

bool epd_flash_slot_data(uint8_t slot, uint8_t plane, const uint8_t* data, uint16_t len) {
    if (!m_pins_ok || !m_wactive || slot != m_wslot || plane > 1) return false;
    fl_lock();
    if (plane != m_wplane) {
        slot_flush();
        m_wplane = plane;
        m_woff = 0;
    }
    for (uint16_t i = 0; i < len; i++) {
        m_crc = crc16_step(m_crc, data[i]);
        m_wbuf[m_wlen++] = data[i];
        if (m_wlen == sizeof(m_wbuf)) slot_flush();
    }
    fl_unlock();
    return true;
}

bool epd_flash_slot_commit(uint8_t slot, uint16_t crc) {
    if (!m_pins_ok || !m_wactive || slot != m_wslot) return false;
    fl_lock();
    slot_flush();
    m_wactive = false;
    if (crc != m_crc) {
        fl_unlock();
        return false;
    }
    m_meta.crc[slot] = crc;
    m_meta.used_mask |= (uint8_t)(1u << slot);
    bool ok = meta_write();
    fl_unlock();
    return ok;
}

bool epd_flash_slot_valid(uint8_t slot) {
    return m_pins_ok && slot < EPD_SLOT_COUNT && (m_meta.used_mask & (1u << slot));
}

// ------------------------- 显示槽位 -------------------------
bool epd_flash_show_slot(epd_model_t* epd, uint8_t slot) {
    if (!epd || !m_pins_ok || !epd_flash_slot_valid(slot)) return false;
    if (epd->color != COLOR_BWR) return false;  // 只支持 1bpp 双 RAM 三色屏

    uint8_t buf[255];  // write_ram 的 len 是 uint8_t, 不能超过 255
    uint32_t base = slot_addr(slot);
    for (uint8_t plane = 0; plane < 2; plane++) {
        bool first = true;
        for (uint16_t off = 0; off < 4000; off += sizeof(buf)) {
            uint16_t n = (uint16_t)((4000 - off) < sizeof(buf) ? (4000 - off) : sizeof(buf));
            if (m_shared) EPD_SPI_Suspend();
            fl_read(base + (uint32_t)plane * EPD_PLANE_SIZE + off, buf, n);
            if (m_shared) EPD_SPI_Resume();
            epd->drv->write_ram(epd, first, plane == 0, buf, n);
            first = false;
        }
    }
    epd->drv->refresh(epd);
    epd->drv->sleep(epd);
    return true;
}

// ------------------------- FDS 引脚配置 -------------------------
void epd_flash_cfg_read(epd_flash_cfg_t* cfg) {
    fds_flash_record_t rec;
    fds_record_desc_t desc;
    fds_find_token_t tok;

    memset(cfg, 0, sizeof(*cfg));
    cfg->magic = 0;
    memset(&tok, 0, sizeof(tok));
    if (fds_record_find(FLASH_CFG_FILE_ID, FLASH_CFG_REC_KEY, &desc, &tok) != NRF_SUCCESS) return;
    if (fds_record_open(&desc, &rec) != NRF_SUCCESS) return;
#ifdef S112
    uint32_t len = rec.p_header->length_words * sizeof(uint32_t);
#else
    uint32_t len = rec.p_header->tl.length_words * sizeof(uint32_t);
#endif
    memcpy(cfg, rec.p_data, MIN(sizeof(*cfg), len));
    fds_record_close(&desc);
}

void epd_flash_cfg_write(const epd_flash_cfg_t* cfg) {
    fds_record_t record;
    fds_record_desc_t desc;
    fds_find_token_t tok;

    record.file_id = FLASH_CFG_FILE_ID;
    record.key = FLASH_CFG_REC_KEY;
#ifdef S112
    record.data.p_data = (void*)cfg;
    record.data.length_words = BYTES_TO_WORDS(sizeof(*cfg));
#else
    fds_record_chunk_t chunk;
    chunk.p_data = (void*)cfg;
    chunk.length_words = BYTES_TO_WORDS(sizeof(*cfg));
    record.data.p_chunks = &chunk;
    record.data.num_chunks = 1;
#endif
    memset(&tok, 0, sizeof(tok));
    if (fds_record_find(FLASH_CFG_FILE_ID, FLASH_CFG_REC_KEY, &desc, &tok) == NRF_SUCCESS)
        fds_record_update(&desc, &record);
    else
        fds_record_write(&desc, &record);
}
