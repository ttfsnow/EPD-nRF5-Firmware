#ifndef __EPD_FLASH_H__
#define __EPD_FLASH_H__

#include <stdbool.h>
#include <stdint.h>

#include "EPD_driver.h"

// 板上外置 SPI Flash: PUYA P25Q40H (4Mbit / 512KB)
#define EPD_SLOT_COUNT 8
#define EPD_PLANE_SIZE 4096  // 每个颜色平面在 Flash 中占 4KB(实际用 4000B)
#define EPD_SLOT_SIZE (EPD_PLANE_SIZE * 2)

typedef struct {
    uint8_t magic;
    uint8_t cs;
    uint8_t clk;
    uint8_t mosi;
    uint8_t miso;
} epd_flash_cfg_t;

#define EPD_FLASH_CFG_MAGIC 0x5A

// 读取/保存 Flash 引脚配置(存内部 FDS)
void epd_flash_cfg_read(epd_flash_cfg_t* cfg);
void epd_flash_cfg_write(const epd_flash_cfg_t* cfg);

// 扫描 Flash 引脚; 成功返回 true 并填充 cfg
bool epd_flash_scan(epd_flash_cfg_t* cfg);
// 用已保存的引脚初始化并校验 ID
bool epd_flash_begin(const epd_flash_cfg_t* cfg);
uint32_t epd_flash_id(void);

// 槽位写入: begin 擦除 -> data 流式写入(每平面 4096B) -> commit 校验并标记
bool epd_flash_slot_begin(uint8_t slot);
bool epd_flash_slot_data(uint8_t slot, uint8_t plane, const uint8_t* data, uint16_t len);
bool epd_flash_slot_commit(uint8_t slot, uint16_t crc);
bool epd_flash_slot_valid(uint8_t slot);
uint8_t epd_flash_used_mask(void);

// 轮播配置(存 Flash 第 0 扇区)
bool epd_flash_carousel_get(uint8_t* enabled, uint16_t* interval, uint8_t* mask);
bool epd_flash_carousel_set(uint8_t enabled, uint16_t interval, uint8_t mask);

// 从 Flash 读取一帧并刷到屏幕
bool epd_flash_show_slot(epd_model_t* epd, uint8_t slot);

#endif
