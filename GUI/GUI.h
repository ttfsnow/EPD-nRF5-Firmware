#ifndef __GUI_H
#define __GUI_H

#include "Adafruit_GFX.h"

typedef enum {
    MODE_PICTURE = 0,
    MODE_CALENDAR = 1,
    MODE_CLOCK = 2,
    MODE_TODO = 3,       // 待办事项(文本列表)
    MODE_TIMETABLE = 4,  // 课程表(文本列表)
    MODE_CALENDAR_CLOCK = 5,  // 4.2 寸: 日历 + 时钟合并模式(分钟级局刷)
} display_mode_t;

typedef struct {
    display_mode_t mode;
    uint16_t color;
    uint16_t width;
    uint16_t height;
    uint32_t timestamp;
    uint8_t week_start;  // 0: Sunday, 1: Monday
    int8_t temperature;
    uint16_t voltage;
    char ssid[20];
    // 逻辑尺寸(width/height)与物理面板尺寸不同时使用: 面板按 panel_* 初始化,
    // 排版按 width/height, rotation 为 GFX_Rotate (0/1/2/3 = 0/90/180/270)
    uint16_t panel_width;   // 0: 与 width 相同
    uint16_t panel_height;  // 0: 与 height 相同
    uint8_t rotation;
    uint8_t margin_x;       // 排版在旋转坐标里的左边距(避开面板边缘)
    uint8_t margin_y;       // 排版在旋转坐标里的上边距(避开 128-122 的不可见列)
    // 待办 / 课程表内容: UTF-8 文本, '\n' 分条
    const uint8_t* list;
    uint16_t list_len;
} gui_data_t;

void DrawGUI(gui_data_t* data, buffer_callback callback, void* callback_data);

#endif
