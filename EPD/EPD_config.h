#ifndef __EPD_CONFIG_H__
#define __EPD_CONFIG_H__
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t mosi_pin;
    uint8_t sclk_pin;
    uint8_t cs_pin;
    uint8_t dc_pin;
    uint8_t rst_pin;
    uint8_t busy_pin;
    uint8_t bs_pin;
    uint8_t model_id;
    uint8_t wakeup_pin;
    uint8_t led_pin;
    uint8_t en_pin;
    uint8_t display_mode;
    uint8_t week_start;
} epd_config_t;

#define EPD_CONFIG_SIZE (sizeof(epd_config_t) / sizeof(uint8_t))

void epd_config_init(epd_config_t* cfg);
void epd_config_read(epd_config_t* cfg);
void epd_config_write(epd_config_t* cfg);
void epd_config_clear(epd_config_t* cfg);
bool epd_config_empty(epd_config_t* cfg);

// 待办 / 课程表: 以 UTF-8 文本存一条 FDS 记录(换行分条), 末 2 字节存长度
#define EPD_LIST_MAX 512
#define EPD_LIST_TEXT_MAX (EPD_LIST_MAX - 2)

void epd_list_read(void);
uint8_t* epd_list_buf(void);
uint16_t epd_list_length(void);
void epd_list_set_length(uint16_t len);
void epd_list_save(void);
void epd_list_clear(void);

#endif
