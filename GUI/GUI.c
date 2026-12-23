#include "GUI.h"

#include <stdio.h>
#include <time.h>

#include "Lunar.h"
#include "fonts.h"
#include "strfmt.h"

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define GFX_printf_styled(gfx, fg, bg, font, ...) \
    GFX_setTextColor(gfx, fg, bg);                \
    GFX_setFont(gfx, font);                       \
    GFX_printf(gfx, __VA_ARGS__);

// height to use larger layout (小屏固件不含大屏布局)
#if defined(EPD_FW_SMALL)
#define large_layout(data) 0
#else
#define large_layout(data) ((data)->height >= 400)
#endif
// 横置小屏(如 2.13寸 250x122): 用紧凑排版
#define compact_layout(data) ((data)->width >= 200 && (data)->height < 160)

typedef struct {
    uint8_t month;
    uint8_t day;
    char name[10];  // 3x3+1
} Festival;

static const Festival festivals[] = {
    {1, 1, "元旦节"},  {2, 14, "情人节"}, {3, 8, "妇女节"},  {3, 12, "植树节"},  {4, 1, "愚人节"},
    {5, 1, "劳动节"},  {5, 4, "青年节"},  {6, 1, "儿童节"},  {7, 1, "建党节"},   {8, 1, "建军节"},
    {9, 10, "教师节"}, {10, 1, "国庆节"}, {11, 1, "万圣节"}, {12, 24, "平安夜"}, {12, 25, "圣诞节"},
};

static const Festival festivals_lunar[] = {
    {1, 1, "春节"},    {1, 15, "元宵节"}, {2, 2, "龙抬头"},  {5, 5, "端午节"},  {7, 7, "七夕节"}, {7, 15, "中元节"},
    {8, 15, "中秋节"}, {9, 9, "重阳节"},  {10, 1, "寒衣节"}, {12, 8, "腊八节"}, {12, 30, "除夕"},
};

// 放假和调休数据，每年更新
#define HOLIDAY_YEAR 2026
static const uint16_t holidays[] = {
    0x0101, 0x0102, 0x0103, 0x1104, 0x120E, 0x020F, 0x0210, 0x0211, 0x0212, 0x0213, 0x0214, 0x0215, 0x0216,
    0x0217, 0x121C, 0x0404, 0x0405, 0x0406, 0x0501, 0x0502, 0x0503, 0x0504, 0x0505, 0x1509, 0x0613, 0x0614,
    0x0615, 0x0919, 0x091A, 0x091B, 0x1914, 0x0A01, 0x0A02, 0x0A03, 0x0A04, 0x0A05, 0x0A06, 0x0A07, 0x1A0A,
};

static bool GetHoliday(uint8_t mon, uint8_t day, bool* work) {
    for (uint8_t i = 0; i < ARRAY_SIZE(holidays); i++) {
        if (((holidays[i] >> 8) & 0xF) == mon && (holidays[i] & 0xFF) == day) {
            *work = ((holidays[i] >> 12) & 0xF) > 0;
            return true;
        }
    }
    return false;
}

static bool GetFestival(uint16_t year, uint8_t mon, uint8_t day, uint8_t week, struct Lunar_Date* Lunar,
                        char* festival) {
    // 农历节日
    for (uint8_t i = 0; i < ARRAY_SIZE(festivals_lunar); i++) {
        if (Lunar->Month == festivals_lunar[i].month && Lunar->Date == festivals_lunar[i].day) {
            strcpy(festival, festivals_lunar[i].name);
            return true;
        }
    }

    // 除夕：春节前一天（12/29 或 12/30），12/30 已在上面判断
    if (Lunar->Month == 12 && Lunar->Date == 29) {
        struct Lunar_Date nextLunar;
        struct devtm tm = {year, mon, day, 0, 0, 0, week};
        transformTime(transformTimeStruct(&tm) + 86400, &tm);
        LUNAR_SolarToLunar(&nextLunar, tm.tm_year + YEAR0, tm.tm_mon + 1, tm.tm_mday);
        if (nextLunar.Month == 1 && nextLunar.Date == 1) {
            strcpy(festival, "除夕");
            return true;
        }
    }
    // 母亲节: 五月第二个星期日
    if (mon == 5 && week == 0 && day >= 8 && day <= 14) {
        strcpy(festival, "母亲节");
        return true;
    }
    // 父亲节: 六月第三个星期日
    if (mon == 6 && week == 0 && day >= 15 && day <= 21) {
        strcpy(festival, "父亲节");
        return true;
    }
    // 感恩节：十一月第四个星期四
    if (mon == 11 && week == 4 && day >= 22 && day <= 28) {
        strcpy(festival, "感恩节");
        return true;
    }

    // 公历节日
    for (uint8_t i = 0; i < ARRAY_SIZE(festivals); i++) {
        if (mon == festivals[i].month && day == festivals[i].day) {
            strcpy(festival, festivals[i].name);
            return true;
        }
    }

    // 二十四节气
    uint8_t JQdate;
    if (GetJieQi(year, mon, day, &JQdate) && JQdate == day) {
        uint8_t JQ = (mon - 1) * 2;
        if (day >= 15) JQ++;
        strcpy(festival, JieQiStr[JQ]);
        if (JQ == 6)  // 清明
            strcat(festival, "节");

        return true;
    }

    return false;
}

static void DrawTimeSyncTip(Adafruit_GFX* gfx, gui_data_t* data) {
    const char* title = "SYNC TIME!";
    const char* hint = "请用上位机同步时间";

    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);

    int16_t fh = GFX_getFontHeight(gfx);
    int16_t ascent = GFX_getFontAscent(gfx);
    int16_t title_w = GFX_getUTF8Width(gfx, title);
    int16_t hint_w = GFX_getUTF8Width(gfx, hint);
    int16_t text_w = title_w > hint_w ? title_w : hint_w;
    int16_t pad_x = 6;
    int16_t pad_y = 5;
    int16_t gap = 4;
    int16_t box_w = text_w + pad_x * 2;
    int16_t box_h = fh * 2 + gap + pad_y * 2;
    if (box_w > data->width) box_w = data->width;
    if (box_h > data->height) box_h = data->height;
    int16_t box_x = (data->width - box_w) / 2;
    int16_t box_y = (data->height - box_h) / 2;

    GFX_fillRect(gfx, box_x, box_y, box_w, box_h, GFX_WHITE);
    GFX_drawRoundRect(gfx, box_x, box_y, box_w, box_h, 5, GFX_BLACK);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    GFX_setCursor(gfx, box_x + (box_w - title_w) / 2, box_y + pad_y + ascent);
    GFX_printf(gfx, title);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    GFX_setCursor(gfx, box_x + (box_w - hint_w) / 2, box_y + pad_y + fh + gap + ascent);
    GFX_printf(gfx, hint);
}

static uint8_t batt_cal(uint16_t voltage) {
    uint16_t adc_sample = (voltage * 2047) / 3600;
    if (adc_sample > 1705)
        return 100;
    else if (adc_sample <= 1705 && adc_sample > 1584)
        return 28 + (uint8_t)(((((adc_sample - 1584) << 16) / (1705 - 1584)) * 72) >> 16);
    else if (adc_sample <= 1584 && adc_sample > 1360)
        return 4 + (uint8_t)(((((adc_sample - 1360) << 16) / (1584 - 1360)) * 24) >> 16);
    else if (adc_sample <= 1360 && adc_sample > 1136)
        return (uint8_t)(((((adc_sample - 1136) << 16) / (1360 - 1136)) * 4) >> 16);
    else
        return 0;
}

static void DrawBattery(Adafruit_GFX* gfx, int16_t x, int16_t y, uint8_t iw, uint16_t voltage) {
    x -= iw;
    uint8_t level = batt_cal(voltage);
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setCursor(gfx, x - GFX_getUTF8Width(gfx, "3.2V") - 2, y + 9);
    GFX_printf(gfx, "%d.%dV", voltage / 1000, (voltage % 1000) / 100);
    GFX_fillRect(gfx, x, y, iw, 10, GFX_WHITE);
    GFX_drawRect(gfx, x, y, iw, 10, GFX_BLACK);
    GFX_fillRect(gfx, x + iw, y + 4, 2, 2, GFX_BLACK);
    GFX_fillRect(gfx, x + 2, y + 2, 16 * level / 100, 6, GFX_BLACK);
}

static uint8_t GetWeekOfYear(uint8_t year, uint8_t mon, uint8_t mday, uint8_t wday) {
    static const uint8_t mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    uint16_t y = year + YEAR0;
    uint16_t doy = mday;
    for (uint8_t i = 0; i < mon; i++) doy += mdays[i];
    bool leap = (y % 4 == 0) && (y % 100 != 0 || y % 400 == 0);
    if (leap && mon > 1) doy++;
    int8_t wd = (wday == 0) ? 7 : (int8_t)wday;
    int8_t week = (int8_t)((doy - wd + 10) / 7);
    int8_t jan1 = (int8_t)((wday - (doy - 1)) % 7);
    if (jan1 < 0) jan1 += 7;
    if (week < 1) {
        uint16_t py = y - 1;
        bool pleap = (py % 4 == 0) && (py % 100 != 0 || py % 400 == 0);
        int8_t pjan1 = (int8_t)((jan1 - ((pleap ? 366 : 365) % 7) + 7) % 7);
        week = (pjan1 == 4 || (pjan1 == 3 && pleap)) ? 53 : 52;
    } else if (week == 53 && !(jan1 == 4 || (jan1 == 3 && leap))) {
        week = 1;
    }
    return (uint8_t)week;
}

static void DrawDateHeader(Adafruit_GFX* gfx, int16_t x, int16_t y, tm_t* tm, struct Lunar_Date* Lunar,
                           gui_data_t* data) {
    GFX_setCursor(gfx, x, y - 2);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%d", tm->tm_year + YEAR0);
    GFX_printf_styled(gfx, GFX_BLACK, GFX_WHITE, u8g2_font_wqy12_t_lunar, "年");
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%d", tm->tm_mon + 1);
    GFX_printf_styled(gfx, GFX_BLACK, GFX_WHITE, u8g2_font_wqy12_t_lunar, "月");

    int16_t tx = gfx->tx;
    int16_t ty = y;

    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setCursor(gfx, tx, ty);
    if (Lunar->IsLeap) GFX_printf(gfx, " ");
    GFX_printf(gfx, "%s%s%s", Lunar_MonthLeapString[Lunar->IsLeap], Lunar_MonthString[Lunar->Month],
               Lunar_DateString[Lunar->Date]);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    GFX_printf(gfx, " [%d周]", GetWeekOfYear(tm->tm_year, tm->tm_mon, tm->tm_mday, tm->tm_wday));

    GFX_setCursor(gfx, tx, ty - 14);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    GFX_printf(gfx, " %s%s年", Lunar_StemStrig[LUNAR_GetStem(Lunar)], Lunar_BranchStrig[LUNAR_GetBranch(Lunar)]);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    GFX_printf(gfx, " [%s]", Lunar_ZodiacString[LUNAR_GetZodiac(Lunar)]);

    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    DrawBattery(gfx, data->width - 10 - 2, large_layout(data) ? 16 : 6, 20, data->voltage);
    GFX_setCursor(gfx, data->width - GFX_getUTF8Width(gfx, data->ssid) - 10, y);
    GFX_printf(gfx, "%s", data->ssid);
}

static void DrawWeekHeader(Adafruit_GFX* gfx, int16_t x, int16_t y, gui_data_t* data) {
    GFX_setFont(gfx, large_layout(data) ? u8g2_font_wqy12_t_lunar : u8g2_font_wqy9_t_lunar);
    uint8_t w = (data->width - 2 * x) / 7;
    uint8_t h = large_layout(data) ? 32 : 24;
    uint8_t r = (data->width - 2 * x) % 7;
    uint8_t fh = (h - GFX_getFontHeight(gfx)) / 2 + GFX_getFontAscent(gfx) + 1;
    int16_t cw = GFX_getUTF8Width(gfx, Lunar_DayString[0]);
    for (int i = 0; i < 7; i++) {
        uint8_t day = (data->week_start + i) % 7;
        uint16_t bg = (day == 0 || day == 6) ? GFX_RED : GFX_BLACK;
        GFX_fillRect(gfx, x + i * w, y, i == 6 ? (w + r) : w, h, bg);
        GFX_setTextColor(gfx, GFX_WHITE, bg);
        GFX_setCursor(gfx, x + (w - cw) / 2 + i * w, y + fh);
        GFX_printf(gfx, "%s", Lunar_DayString[day]);
    }
}

static void DrawMonthDays(Adafruit_GFX* gfx, int16_t x, int16_t y, tm_t* tm, struct Lunar_Date* Lunar,
                          gui_data_t* data, bool legacy_style) {
#if defined(EPD_FW_SMALL)
    legacy_style = false;  // 旧版样式仅用于大屏固件的 4.2 寸日历模式
#endif
    uint8_t firstDayWeek = get_first_day_week(tm->tm_year + YEAR0, tm->tm_mon + 1);
    int8_t adjustedFirstDay = (firstDayWeek - data->week_start + 7) % 7;
    uint8_t monthMaxDays = thisMonthMaxDays(tm->tm_year + YEAR0, tm->tm_mon + 1);
    uint8_t monthDayRows = 1 + (monthMaxDays - (7 - adjustedFirstDay) + 6) / 7;

    int16_t bw = (data->width - x - 10) / 7;
    int16_t bh = (data->height - y - 10) / monthDayRows;
    bool large = large_layout(data);

    if (large) {
        for (uint8_t i = 1; i < monthDayRows; i++)
            GFX_drawDottedLine(gfx, x, y + i * bh, x + 7 * bw - 1, y + i * bh, GFX_BLACK, 1, 5);
        for (uint8_t i = 1; i < 7; i++)
            GFX_drawDottedLine(gfx, x + i * bw, y, x + i * bw, y + monthDayRows * bh - 1, GFX_BLACK, 1, 5);
    }

    int16_t lunar_h = large ? 17 : 13;
    int16_t day_h = bh - lunar_h;

    for (uint8_t i = 0; i < monthMaxDays; i++) {
        uint16_t year = tm->tm_year + YEAR0;
        uint8_t month = tm->tm_mon + 1;
        uint8_t day = i + 1;

        int16_t actualWeek = (firstDayWeek + i) % 7;
        int16_t displayWeek = (adjustedFirstDay + i) % 7;
        bool weekend = (actualWeek == 0) || (actualWeek == 6);

        LUNAR_SolarToLunar(Lunar, year, month, day);

        int16_t cell_x = x + displayWeek * bw;
        int16_t cell_y = y + (i + adjustedFirstDay) / 7 * bh;
        bool work = false;
        bool holiday = (year == HOLIDAY_YEAR) && GetHoliday(month, day, &work);

        if (legacy_style) {
            // 最早版本(6ddf851)的 4.2 寸日历排版: 圆形选中、元素围绕圆心、休/班标记在日期右侧
            int16_t cr = 11;
            if (monthDayRows > 5) cr -= 1;  // reduce circle height for 6 week rows
            int16_t bx = x + (bw - 2 * cr) / 2 + displayWeek * bw;
            int16_t by = y + (bh - 2 * cr) / 2 + (i + adjustedFirstDay) / 7 * bh + 3;

            if (day == tm->tm_mday) {
                GFX_fillCircle(gfx, bx + cr, by + cr - 3, 2 * cr, GFX_RED);
                GFX_setTextColor(gfx, GFX_WHITE, GFX_RED);
            } else {
                GFX_setTextColor(gfx, weekend ? GFX_RED : GFX_BLACK, GFX_WHITE);
            }

            char buf[10] = {0};
            snprintf(buf, sizeof(buf), "%d", day);
            GFX_setFont(gfx, u8g2_font_helvB14_tn);
            GFX_setCursor(gfx, bx + (2 * cr - GFX_getUTF8Width(gfx, buf)) / 2,
                          by - (cr - GFX_getFontHeight(gfx)) - 1);
            GFX_printf(gfx, "%s", buf);

            GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
            GFX_setFontMode(gfx, 1);  // transparent
            if (GetFestival(year, month, day, actualWeek, Lunar, buf)) {
                if (day != tm->tm_mday) GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
            } else {
                if (Lunar->Date == 1)
                    snprintf(buf, sizeof(buf), "%s%s", Lunar_MonthLeapString[Lunar->IsLeap],
                             Lunar_MonthString[Lunar->Month]);
                else
                    snprintf(buf, sizeof(buf), "%s", Lunar_DateString[Lunar->Date]);
            }
            GFX_setCursor(gfx, bx + (2 * cr - GFX_getUTF8Width(gfx, buf)) / 2 + 1,
                          gfx->ty + GFX_getFontHeight(gfx) + 3);
            GFX_printf(gfx, "%s", buf);

            if (holiday) {
                if (day == tm->tm_mday) {
                    uint16_t rx = bx + 27;
                    uint16_t ry = by - 2;
                    GFX_fillCircle(gfx, rx, ry, 8, GFX_WHITE);
                    GFX_drawCircle(gfx, rx, ry, 8, GFX_RED);
                }
                GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
                GFX_setTextColor(gfx, work ? GFX_BLACK : GFX_RED, GFX_WHITE);
                GFX_setCursor(gfx, bx + 22, by + 3);
                GFX_printf(gfx, "%s", work ? "班" : "休");
            }
            continue;
        }

        bool big_day = (large || data->width < 300) && !(holiday && !large);
        int16_t shift = holiday ? (bw < 34 ? 5 : 3) : 0;
        int16_t cx = cell_x + bw / 2 - shift;
        int16_t cy = cell_y + day_h / 2;

        char nbuf[4], lbuf[16] = {0};
        snprintf(nbuf, sizeof(nbuf), "%d", day);
        GFX_setFont(gfx, large ? u8g2_font_wqy12_t_lunar : u8g2_font_wqy9_t_lunar);
        bool fest = GetFestival(year, month, day, actualWeek, Lunar, lbuf);
        if (!fest) {
            if (Lunar->Date == 1)
                snprintf(lbuf, sizeof(lbuf), "%s%s", Lunar_MonthLeapString[Lunar->IsLeap],
                         Lunar_MonthString[Lunar->Month]);
            else
                snprintf(lbuf, sizeof(lbuf), "%s", Lunar_DateString[Lunar->Date]);
        }
        int16_t lw = GFX_getUTF8Width(gfx, lbuf);
        bool today = day == tm->tm_mday;
        bool full_rect = today && lw <= bw - 2;

        if (today) {
            if (full_rect)
                GFX_fillRoundRect(gfx, cell_x + 1, cell_y + 1, bw - 2, bh - 2, 3, GFX_RED);
            else
                GFX_fillRoundRect(gfx, cell_x + 1, cell_y + 1, bw - 2, day_h - 2, 3, GFX_RED);
            GFX_setTextColor(gfx, GFX_WHITE, GFX_RED);
        } else {
            GFX_setTextColor(gfx, weekend ? GFX_RED : GFX_BLACK, GFX_WHITE);
        }

        GFX_setFont(gfx, big_day ? u8g2_font_helvB18_tn : u8g2_font_helvB14_tn);
        GFX_setFontMode(gfx, 0);
        GFX_setCursor(gfx, cx - GFX_getUTF8Width(gfx, nbuf) / 2,
                      cy + (GFX_getFontAscent(gfx) + GFX_getFontDescent(gfx)) / 2);
        GFX_printf(gfx, "%s", nbuf);

        GFX_setFont(gfx, large ? u8g2_font_wqy12_t_lunar : u8g2_font_wqy9_t_lunar);
        if (today) {
            if (full_rect)
                GFX_setTextColor(gfx, GFX_WHITE, GFX_RED);
            else
                GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
        } else if (fest || weekend) {
            GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
        } else {
            GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
        }
        GFX_setCursor(gfx, cell_x + (bw - lw) / 2, cell_y + bh - 5);
        GFX_printf(gfx, "%s", lbuf);

        if (holiday) {
            GFX_setFont(gfx, large ? u8g2_font_wqy12_t_lunar : u8g2_font_wqy9_t_lunar);
            GFX_setFontMode(gfx, 0);
            GFX_setTextColor(gfx, work ? GFX_BLACK : GFX_RED, GFX_WHITE);
            GFX_setCursor(gfx, cell_x + bw - (large ? 16 : 12), cell_y + (large ? 15 : 11));
            GFX_printf(gfx, "%s", work ? "班" : "休");
        }
    }
}

static void DrawTextCenter(Adafruit_GFX* gfx, int16_t x, int16_t w, int16_t y, const char* s) {
    GFX_setCursor(gfx, x + (w - GFX_getUTF8Width(gfx, s)) / 2, y);
    GFX_printf(gfx, "%s", s);
}

// 横置小屏日历(仿价签版式): 左侧 7 列日历, 右侧信息栏(电压/年/干支/月/农历/周/设备名)
static void DrawCalendarCompact(Adafruit_GFX* gfx, tm_t* tm, struct Lunar_Date* Lunar, gui_data_t* data) {
    uint8_t firstDayWeek = get_first_day_week(tm->tm_year + YEAR0, tm->tm_mon + 1);
    int8_t adjustedFirstDay = (firstDayWeek - data->week_start + 7) % 7;
    uint8_t monthMaxDays = thisMonthMaxDays(tm->tm_year + YEAR0, tm->tm_mon + 1);
    uint8_t monthDayRows = 1 + (monthMaxDays - (7 - adjustedFirstDay) + 6) / 7;

    // 2.9 寸(296 宽)右侧信息栏加宽到 68, 可完整容纳 5 字农历(如 闰六月十五, 64px); 2.13 保持 58
    int16_t side_w = (data->width >= 290) ? 68 : 58;
    int16_t grid_w = data->width - side_w - 1; // 左侧日历区宽度
    int16_t bw = grid_w / 7;
    int16_t week_h = 14;
    int16_t bh = (data->height - week_h) / monthDayRows;
    int16_t sx = data->width - side_w;
    char buf[32];

    // ---- 右侧信息栏 ----
    GFX_drawFastVLine(gfx, sx - 1, 0, data->height, GFX_BLACK);

    // 电压 + 电池图标
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    DrawBattery(gfx, data->width - 3, 2, 18, data->voltage);

    // 年份
    GFX_setFont(gfx, u8g2_font_helvB18_tn);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    snprintf(buf, sizeof(buf), "%d", tm->tm_year + YEAR0);
    DrawTextCenter(gfx, sx, side_w, 36, buf);

    // 干支 + 生肖
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    snprintf(buf, sizeof(buf), "%s%s%s年", Lunar_StemStrig[LUNAR_GetStem(Lunar)],
             Lunar_BranchStrig[LUNAR_GetBranch(Lunar)], Lunar_ZodiacString[LUNAR_GetZodiac(Lunar)]);
    DrawTextCenter(gfx, sx, side_w, 50, buf);

    GFX_drawFastHLine(gfx, sx + 2, 55, side_w - 4, GFX_BLACK);

    // 月份
    GFX_setFont(gfx, u8g2_font_wqy12_t_lunar);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    snprintf(buf, sizeof(buf), "%d月", tm->tm_mon + 1);
    DrawTextCenter(gfx, sx, side_w, 73, buf);

    // 农历日期(如 六月初六)
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    snprintf(buf, sizeof(buf), "%s%s%s", Lunar_MonthLeapString[Lunar->IsLeap], Lunar_MonthString[Lunar->Month],
             Lunar_DateString[Lunar->Date]);
    DrawTextCenter(gfx, sx, side_w, 87, buf);

    GFX_drawFastHLine(gfx, sx + 2, 92, side_w - 4, GFX_BLACK);

    // 周数
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    snprintf(buf, sizeof(buf), "[%d周]", GetWeekOfYear(tm->tm_year, tm->tm_mon, tm->tm_mday, tm->tm_wday));
    DrawTextCenter(gfx, sx, side_w, 105, buf);

    // 设备名后 4 位
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    const char* dev_id = data->ssid;
    int16_t id_len = strlen(dev_id);
    if (id_len > 4) dev_id += id_len - 4;
    DrawTextCenter(gfx, sx, side_w, data->height - 3, dev_id);

    // ---- 左侧星期条 ----
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    uint8_t fh = (week_h - GFX_getFontHeight(gfx)) / 2 + GFX_getFontAscent(gfx);
    int16_t cw = GFX_getUTF8Width(gfx, Lunar_DayString[0]);
    for (int i = 0; i < 7; i++) {
        uint8_t day = (data->week_start + i) % 7;
        uint16_t bg = (day == 0 || day == 6) ? GFX_RED : GFX_BLACK;
        int16_t cw_i = (i == 6) ? (bw + grid_w % 7) : bw;
        GFX_fillRect(gfx, i * bw, 0, cw_i, week_h, bg);
        GFX_setTextColor(gfx, GFX_WHITE, bg);
        GFX_setCursor(gfx, i * bw + (cw_i - cw) / 2, fh);
        GFX_printf(gfx, "%s", Lunar_DayString[day]);
    }

    // ---- 左侧日期网格 ----
    GFX_setFont(gfx, u8g2_font_helvB14_tn);
    int16_t ascent = GFX_getFontAscent(gfx);
    int16_t fheight = GFX_getFontHeight(gfx);
    for (uint8_t i = 0; i < monthMaxDays; i++) {
        int16_t actualWeek = (firstDayWeek + i) % 7;
        int16_t displayWeek = (adjustedFirstDay + i) % 7;
        int16_t row = (i + adjustedFirstDay) / 7;
        int16_t cell_x = displayWeek * bw;
        int16_t cell_y = week_h + row * bh;
        bool weekend = (actualWeek == 0) || (actualWeek == 6);
        char num[4];
        snprintf(num, sizeof(num), "%d", i + 1);
        int16_t tw = GFX_getUTF8Width(gfx, num);

        if (i + 1 == tm->tm_mday) {
            GFX_fillRect(gfx, cell_x + 1, cell_y + 1, bw - 2, bh - 2, GFX_RED);
            GFX_setTextColor(gfx, GFX_WHITE, GFX_RED);
        } else {
            GFX_setTextColor(gfx, weekend ? GFX_RED : GFX_BLACK, GFX_WHITE);
        }
        GFX_setCursor(gfx, cell_x + (bw - tw) / 2, cell_y + (bh - fheight) / 2 + ascent);
        GFX_printf(gfx, "%s", num);
    }
}

static void DrawCalendar(Adafruit_GFX* gfx, tm_t* tm, struct Lunar_Date* Lunar, gui_data_t* data) {
    if (compact_layout(data)) {
        DrawCalendarCompact(gfx, tm, Lunar, data);
        return;
    }
    bool large = large_layout(data);
    DrawDateHeader(gfx, 10, large ? 38 : 28, tm, Lunar, data);
    DrawWeekHeader(gfx, 10, large ? 44 : 32, data);
    // 4.2 寸(400x300)普通日历模式沿用最早版本的圆形选中排版; 其他尺寸保持现行样式
    bool legacy_style = !large && data->width == 400 && data->height == 300;
    DrawMonthDays(gfx, 10, large ? 84 : 64, tm, Lunar, data, legacy_style);
}

// clang-format off
/* Routine to Draw Large 7-Segment formated number
   Contributed by William Zaggle.

   int n - The number to be displayed
   int xLoc = The x location of the upper left corner of the number
   int yLoc = The y location of the upper left corner of the number
   int cS = The size of the number. 
   fC is the foreground color of the number
   bC is the background color of the number (prevents having to clear previous space)
   nD is the number of digit spaces to occupy (must include space for minus sign for numbers < 0).

   width: nD*(11*cS+2)-2*cS
   height: 20*cS+4

   https://forum.arduino.cc/t/fast-7-segment-number-display-for-tft/296619/4
*/
static void Draw7Number(Adafruit_GFX *gfx, int16_t n, uint16_t xLoc, uint16_t yLoc, int16_t cS, uint16_t fC, uint16_t bC, int16_t nD) {
    uint16_t num=abs(n),i,t,w,col,h,a,b,j=1,d=0,S2=5*cS,S3=2*cS,S4=7*cS,x1=cS+1,x2=S3+S2+1,y1=yLoc+x1,y3=yLoc+S3+S4+1;
    uint16_t seg[7][3]={{x1,yLoc,1},{x2,y1,0},{x2,y3+x1,0},{x1,(2*y3)-yLoc,1},{0,y3+x1,0},{0,y1,0},{x1,y3,1}};
    uint8_t nums[12]={0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F,0x00,0x40},c=(c=abs(cS))>10?10:(c<1)?1:c,cnt=(cnt=abs(nD))>10?10:(cnt<1)?1:cnt;
    for (xLoc+=cnt*(d=S2+(3*S3)+2);cnt>0;cnt--){
      for (i=(num>9)?num%10:((!cnt)&&(n<0))?11:((nD<0)&&(!num))?10:num,xLoc-=d,num/=10,j=0;j<7;++j){
        col=(nums[i]&(1<<j))?fC:bC;
        if (seg[j][2])for(w=S2,t=seg[j][1]+S3,h=seg[j][1]+cS,a=xLoc+seg[j][0]+cS,b=seg[j][1];b<h;b++,a--,w+=2)GFX_drawFastHLine(gfx,a,b,w,col);
        else for(w=S4,t=xLoc+seg[j][0]+S3,h=xLoc+seg[j][0]+cS,b=xLoc+seg[j][0],a=seg[j][1]+cS;b<h;b++,a--,w+=2)GFX_drawFastVLine(gfx,b,a,w,col);
        for (;b<t;b++,a++,w-=2)seg[j][2]?GFX_drawFastHLine(gfx,a,b,w,col):GFX_drawFastVLine(gfx,b,a,w,col);
        }
    }
}
// clang-format on

static void DrawTime(Adafruit_GFX* gfx, tm_t* tm, int16_t x, int16_t y, uint16_t cS, uint16_t nD) {
    Draw7Number(gfx, tm->tm_hour, x, y, cS, GFX_BLACK, GFX_WHITE, nD);
    x += (nD * (11 * cS + 2) - 2 * cS) + 2 * cS;
    GFX_fillRect(gfx, x, y + (9 * cS) / 2 + 1, 2 * cS, 2 * cS, GFX_BLACK);
    GFX_fillRect(gfx, x, y + (27 * cS) / 2 + 3, 2 * cS, 2 * cS, GFX_BLACK);
    x += 4 * cS;
    Draw7Number(gfx, tm->tm_min, x, y, cS, GFX_BLACK, GFX_WHITE, nD);
}

// 横置小屏时钟(仿价签版式):
//   顶部: 日期+星期 / 农历(居中) / 电压+电池(右)
//   中部: 超大 7 段数码 HH:MM
//   底部: 干支生肖 + 周数 + 节气倒计时 / 温度 + 设备名后 4 位(右)
static void DrawClockCompact(Adafruit_GFX* gfx, tm_t* tm, struct Lunar_Date* Lunar, gui_data_t* data) {
    char buf[40];

    // ---- 顶部 ----
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);

    snprintf(buf, sizeof(buf), "%d-%02d-%02d 星期%s", tm->tm_year + YEAR0, tm->tm_mon + 1, tm->tm_mday,
             Lunar_DayString[tm->tm_wday]);
    GFX_setCursor(gfx, 3, 13);
    GFX_printf(gfx, "%s", buf);
    int16_t left_end = 3 + GFX_getUTF8Width(gfx, buf);

    // 右侧电压+电池块的起始列(与 DrawBattery 布局一致), 农历在左右文字之间的空白内居中
    char vbuf[8];
    snprintf(vbuf, sizeof(vbuf), "%d.%dV", data->voltage / 1000, (data->voltage % 1000) / 100);
    int16_t right_start = data->width - 3 - 18 - 2 - GFX_getUTF8Width(gfx, vbuf);

    snprintf(buf, sizeof(buf), "%s%s%s", Lunar_MonthLeapString[Lunar->IsLeap], Lunar_MonthString[Lunar->Month],
             Lunar_DateString[Lunar->Date]);
    int16_t lunar_w = GFX_getUTF8Width(gfx, buf);
    int16_t lunar_x = left_end + (right_start - left_end - lunar_w) / 2;
    GFX_setCursor(gfx, lunar_x, 13);
    GFX_printf(gfx, "%s", buf);

    DrawBattery(gfx, data->width - 3, 3, 18, data->voltage);

    // ---- 中部: 大号时间 ----
    uint16_t cS = 4, nD = 2;
    // Draw7Number 单个数字实际占宽 9*cS+1(竖笔带斜角延伸到 xLoc+9cS),
    // HH:MM 实际总宽 = 2*nD*(11*cS+2) + 2*cS - 1, 用它居中才不会偏右
    uint16_t time_width = 2 * nD * (11 * cS + 2) + 2 * cS - 1;
    uint16_t time_height = 20 * cS + 4;
    int16_t tx = (data->width - time_width) / 2;
    // 上下文字各占约 12~14px, 中间数字在剩余空间里垂直居中
    int16_t ty = 14 + (data->height - 14 - 12 - time_height) / 2;
    DrawTime(gfx, tm, tx, ty, cS, nD);

    // ---- 底部左侧: 干支生肖 + 周数 + 节气 ----
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    int16_t y = data->height - 3;
    int16_t bx = 3;

    snprintf(buf, sizeof(buf), "%s%s%s年", Lunar_StemStrig[LUNAR_GetStem(Lunar)],
             Lunar_BranchStrig[LUNAR_GetBranch(Lunar)], Lunar_ZodiacString[LUNAR_GetZodiac(Lunar)]);
    GFX_setCursor(gfx, bx, y);
    GFX_printf(gfx, "%s", buf);
    bx += GFX_getUTF8Width(gfx, buf) + 8;

    snprintf(buf, sizeof(buf), "%d周", GetWeekOfYear(tm->tm_year, tm->tm_mon, tm->tm_mday, tm->tm_wday));
    GFX_setCursor(gfx, bx, y);
    GFX_printf(gfx, "%s", buf);
    bx += GFX_getUTF8Width(gfx, buf) + 8;

    uint8_t days = 0;
    uint8_t jq = GetJieQiStr(tm->tm_year + YEAR0, tm->tm_mon + 1, tm->tm_mday, &days);
    if (days == 0)
        snprintf(buf, sizeof(buf), "%s", JieQiStr[jq % 24]);
    else
        snprintf(buf, sizeof(buf), "离%s%d天", JieQiStr[jq % 24], days);
    GFX_setCursor(gfx, bx, y);
    GFX_printf(gfx, "%s", buf);

    // ---- 底部右侧: 温度 + 设备名后 4 位 ----
    const char* dev = data->ssid;
    int16_t len = strlen(dev);
    if (len > 4) dev += len - 4;
    snprintf(buf, sizeof(buf), "%d℃", data->temperature);
    int16_t dw = GFX_getUTF8Width(gfx, dev);
    int16_t tw = GFX_getUTF8Width(gfx, buf);
    GFX_setCursor(gfx, data->width - 3 - dw, y);
    GFX_printf(gfx, "%s", dev);
    GFX_setCursor(gfx, data->width - 3 - dw - 8 - tw, y);
    GFX_printf(gfx, "%s", buf);
}

static void DrawClock(Adafruit_GFX* gfx, tm_t* tm, struct Lunar_Date* Lunar, gui_data_t* data) {
    if (compact_layout(data)) {
        DrawClockCompact(gfx, tm, Lunar, data);
        return;
    }
    uint8_t padding = large_layout(data) ? 100 : 40;
    GFX_setCursor(gfx, padding, 36);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%d", tm->tm_year + YEAR0);
    GFX_printf_styled(gfx, GFX_BLACK, GFX_WHITE, u8g2_font_wqy12_t_lunar, "年");
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%02d", tm->tm_mon + 1);
    GFX_printf_styled(gfx, GFX_BLACK, GFX_WHITE, u8g2_font_wqy12_t_lunar, "月");
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%02d", tm->tm_mday);
    GFX_printf_styled(gfx, GFX_BLACK, GFX_WHITE, u8g2_font_wqy12_t_lunar, "日 ");

    GFX_setCursor(gfx, padding, 58);
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_printf(gfx, "星期%s", Lunar_DayString[tm->tm_wday]);
    GFX_setCursor(gfx, 138, 58);
    GFX_printf(gfx, "%s%s%s", Lunar_MonthLeapString[Lunar->IsLeap], Lunar_MonthString[Lunar->Month],
               Lunar_DateString[Lunar->Date]);

    DrawBattery(gfx, data->width - padding, 25, 20, data->voltage);

    char ssid[5] = {0};
    int16_t ssid_len = strlen(data->ssid);
    int16_t sw = GFX_getUTF8Width(gfx, "25℃[1234]");
    memcpy(ssid, &data->ssid[ssid_len - 4], 4);
    GFX_setCursor(gfx, data->width - padding - sw - 2, 58);
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_printf(gfx, "%d℃[%s]", data->temperature, ssid);

    GFX_drawFastHLine(gfx, padding - 10, 68, data->width - 2 * (padding - 10), GFX_BLACK);

    uint16_t cS = data->height / 45;
    uint16_t nD = 2;
    uint16_t time_width = 2 * nD * (11 * cS + 2) + 2 * cS - 1;
    uint16_t time_height = 20 * cS + 4;
    int16_t time_x = (data->width - time_width) / 2;
    int16_t time_y = (68 + (data->height - 68)) / 2 - time_height / 2;
    DrawTime(gfx, tm, time_x, time_y, cS, nD);

    GFX_drawFastHLine(gfx, padding - 10, data->height - 68, data->width - 2 * (padding - 10), GFX_BLACK);

    GFX_setCursor(gfx, padding, data->height - 68 + 30);
    GFX_setFont(gfx, u8g2_font_wqy12_t_lunar);
    GFX_printf(gfx, "%s%s", Lunar_StemStrig[LUNAR_GetStem(Lunar)], Lunar_BranchStrig[LUNAR_GetBranch(Lunar)]);
    GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
    GFX_printf(gfx, "%s", Lunar_ZodiacString[LUNAR_GetZodiac(Lunar)]);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    GFX_printf(gfx, "年");

    GFX_setCursor(gfx, padding, data->height - 68 + 30 + 20);
    GFX_printf(gfx, "%d周", GetWeekOfYear(tm->tm_year, tm->tm_mon, tm->tm_mday, tm->tm_wday));

    uint8_t day = 0;
    uint8_t JQday = GetJieQiStr(tm->tm_year + YEAR0, tm->tm_mon + 1, tm->tm_mday, &day);
    if (day == 0) {
        GFX_setCursor(gfx, data->width - GFX_getUTF8Width(gfx, "小暑") - padding, data->height - 68 + 30);
        GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
        GFX_printf(gfx, "%s", JieQiStr[JQday % 24]);
    } else {
        GFX_setCursor(gfx, data->width - GFX_getUTF8Width(gfx, "离小暑") - padding, data->height - 68 + 30);
        GFX_printf(gfx, "离%");
        GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
        GFX_printf(gfx, "%s", JieQiStr[JQday % 24]);
        GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
        char buf[15] = {0};
        snprintf(buf, sizeof(buf), "还有%d天", day);
        GFX_setCursor(gfx, data->width - GFX_getUTF8Width(gfx, buf) - padding, data->height - 68 + 30 + 20);
        GFX_printf(gfx, buf);
    }
}

#if !defined(EPD_FW_SMALL)
// 4.2 寸 (400x300) 日历 + 时钟合并模式:
//   左侧加宽: 星期条 + 大号日期月历(农历/节日/调休/今日圆角高亮)
//   右侧: 顶部硬件标识+电量(与星期条对齐) -> 日期 -> 星期+温度 -> 大号时间 -> 底部三行信息
static void DrawCalendarClock(Adafruit_GFX* gfx, tm_t* tm, struct Lunar_Date* Lunar, gui_data_t* data) {
    char buf[40];
    uint16_t year = tm->tm_year + YEAR0;
    uint8_t month = tm->tm_mon + 1;
    uint8_t mday = tm->tm_mday;
    int16_t panel_x = 238;
    int16_t panel_w = data->width - panel_x - 3;

    // 顶部: 硬件标识 + 电量(与左侧星期条同一高度)
    GFX_setFontMode(gfx, 0);
    GFX_setFont(gfx, u8g2_font_wqy9_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    GFX_setCursor(gfx, panel_x + 4, 20);
    GFX_printf(gfx, "%s", data->ssid);
    DrawBattery(gfx, data->width - 4, 11, 20, data->voltage);

    // 第二行: 年月日(红色大号数字)
    char ybuf[8], mbuf[4], dbuf[4];
    snprintf(ybuf, sizeof(ybuf), "%d", year);
    snprintf(mbuf, sizeof(mbuf), "%d", month);
    snprintf(dbuf, sizeof(dbuf), "%02d", mday);
    GFX_setFont(gfx, u8g2_font_helvB18_tn);
    int16_t row_w = GFX_getUTF8Width(gfx, ybuf) + GFX_getUTF8Width(gfx, mbuf) + GFX_getUTF8Width(gfx, dbuf);
    GFX_setFont(gfx, u8g2_font_wqy12_t_lunar);
    row_w += GFX_getUTF8Width(gfx, "年月日");
    GFX_setCursor(gfx, panel_x + (panel_w - row_w) / 2, 52);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%s", ybuf);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_wqy12_t_lunar, "年");
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%s", mbuf);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_wqy12_t_lunar, "月");
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_helvB18_tn, "%s", dbuf);
    GFX_printf_styled(gfx, GFX_RED, GFX_WHITE, u8g2_font_wqy12_t_lunar, "日");

    // 第三行: 星期 + 温度
    snprintf(buf, sizeof(buf), "星期%s  %d℃", Lunar_DayString[tm->tm_wday], data->temperature);
    GFX_setFont(gfx, u8g2_font_wqy12_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    DrawTextCenter(gfx, panel_x, panel_w, 74, buf);

    GFX_drawFastHLine(gfx, panel_x + 4, 86, panel_w - 8, GFX_BLACK);

    // 大号时间
    DrawTime(gfx, tm, panel_x + (panel_w - 145) / 2, 104, 3, 2);
    GFX_drawFastHLine(gfx, panel_x + 4, 184, panel_w - 8, GFX_BLACK);

    // 底部三行信息: 两列对齐
    int16_t c1 = panel_x + 40, c2 = panel_x + 120;
    GFX_setFont(gfx, u8g2_font_wqy12_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    snprintf(buf, sizeof(buf), "%s%s%s年", Lunar_StemStrig[LUNAR_GetStem(Lunar)],
             Lunar_BranchStrig[LUNAR_GetBranch(Lunar)], Lunar_ZodiacString[LUNAR_GetZodiac(Lunar)]);
    DrawTextCenter(gfx, c1 - 40, 80, 218, buf);
    snprintf(buf, sizeof(buf), "%d周", GetWeekOfYear(tm->tm_year, tm->tm_mon, tm->tm_mday, tm->tm_wday));
    DrawTextCenter(gfx, c2 - 40, 80, 218, buf);

    snprintf(buf, sizeof(buf), "%s%s", Lunar_MonthLeapString[Lunar->IsLeap], Lunar_MonthString[Lunar->Month]);
    DrawTextCenter(gfx, c1 - 40, 80, 248, buf);
    DrawTextCenter(gfx, c2 - 40, 80, 248, Lunar_DateString[Lunar->Date]);

    uint8_t jq_days = 0;
    uint8_t jq = GetJieQiStr(year, month, mday, &jq_days);
    const char* term = JieQiStr[jq % 24];
    if (jq_days == 0) {
        DrawTextCenter(gfx, c1 - 40, 80, 278, term);
    } else {
        snprintf(buf, sizeof(buf), "离%s", term);
        DrawTextCenter(gfx, c1 - 40, 80, 278, buf);
        snprintf(buf, sizeof(buf), "还有%d天", jq_days);
        DrawTextCenter(gfx, c2 - 40, 80, 278, buf);
    }

    GFX_drawFastVLine(gfx, panel_x - 2, 4, data->height - 8, GFX_BLACK);

    // 左侧只画星期条 + 月历: 借助偏移把原日历排版顶部裁掉并铺满整屏高度
    int16_t old_w = data->width, old_h = data->height;
    data->width = 251;
    data->height = 321;
    GFX_setOffset(gfx, -7, -28);
    DrawWeekHeader(gfx, 10, 32, data);
    DrawMonthDays(gfx, 10, 58, tm, Lunar, data, false);
    GFX_setOffset(gfx, data->margin_x, data->margin_y);
    data->width = old_w;
    data->height = old_h;
}

#endif

// 按像素宽度裁剪输出(UTF-8 安全)
static void DrawClippedText(Adafruit_GFX* gfx, int16_t x, int16_t y, int16_t maxw, const char* s) {
    char buf[96];
    int16_t n = 0;
    int16_t i = 0;
    while (s[i] && n < (int16_t)sizeof(buf) - 5) {
        unsigned char c = (unsigned char)s[i];
        int16_t len = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
        memcpy(buf + n, s + i, len);
        n += len;
        buf[n] = 0;
        if (GFX_getUTF8Width(gfx, buf) > maxw) {
            n -= len;
            buf[n] = 0;
            break;
        }
        i += len;
    }
    GFX_setCursor(gfx, x, y);
    GFX_printf(gfx, "%s", buf);
}

// 待办 / 课程表: 文本列表(每行一条)
static void DrawList(Adafruit_GFX* gfx, tm_t* tm, gui_data_t* data, const char* title) {
    bool compact = compact_layout(data);
    bool large = large_layout(data);
    int16_t x = compact ? 4 : 12;
    int16_t w = data->width - 2 * x;
    int16_t hy = compact ? 12 : (large ? 40 : 26);
    int16_t lh = compact ? 17 : (large ? 44 : 33);

    GFX_setFont(gfx, compact ? u8g2_font_wqy9_t_lunar : u8g2_font_wqy12_t_lunar);
    GFX_setTextColor(gfx, GFX_BLACK, GFX_WHITE);
    GFX_setCursor(gfx, x, hy);
    GFX_printf(gfx, "%s", title);

    char dbuf[24];
    snprintf(dbuf, sizeof(dbuf), "%d-%02d-%02d", tm->tm_year + YEAR0, tm->tm_mon + 1, tm->tm_mday);
    GFX_setCursor(gfx, data->width - x - GFX_getUTF8Width(gfx, dbuf), hy);
    GFX_printf(gfx, "%s", dbuf);

    GFX_drawFastHLine(gfx, x, hy + 4, w, GFX_BLACK);

    int16_t y = hy + 4 + lh - 5;
    int16_t maxrows = (data->height - (hy + 4)) / lh;

    if (data->list == NULL || data->list_len == 0) {
        GFX_setTextColor(gfx, GFX_RED, GFX_WHITE);
        GFX_setCursor(gfx, x, y);
        GFX_printf(gfx, "暂无内容，请用上位机发送");
        return;
    }

    GFX_setFont(gfx, compact ? u8g2_font_wqy9_t_lunar : u8g2_font_wqy12_t_lunar);
    uint16_t i = 0, len = data->list_len;
    int16_t rows = 0;
    while (i < len && rows < maxrows) {
        uint16_t j = i;
        while (j < len && data->list[j] != '\n' && data->list[j] != '\r') j++;
        char line[96];
        int16_t n = 0;
        for (uint16_t k = i; k < j && n < (int16_t)sizeof(line) - 2; k++) line[n++] = (char)data->list[k];
        line[n] = 0;
        if (n > 0) {
            bool done = (line[0] == 'x' || line[0] == 'X' || line[0] == 0xA1);  // 已完成的条目用浅色/红色
            GFX_setTextColor(gfx, done ? GFX_RED : GFX_BLACK, GFX_WHITE);
            DrawClippedText(gfx, x, y, w, line);
            y += lh;
            rows++;
        }
        i = j + 1;
        while (i < len && (data->list[i] == '\n' || data->list[i] == '\r')) i++;
    }
}

void DrawGUI(gui_data_t* data, buffer_callback callback, void* callback_data) {
    if (data->week_start > 6) data->week_start = 0;

    tm_t tm = {0};
    struct Lunar_Date Lunar;

    transformTime(data->timestamp, &tm);

    Adafruit_GFX gfx;
    int16_t panel_w = data->panel_width ? data->panel_width : data->width;
    int16_t panel_h = data->panel_height ? data->panel_height : data->height;
    int16_t ph = (__HEAP_SIZE - 512) / (panel_w / 8);
    if (ph > panel_h) ph = panel_h;  // 小屏一次放得下, 不必分页
    if (ph & 1) ph--;                // 3c/4c 页缓冲区高需为偶数
    if (ph < 2) ph = 2;

    if (data->color == 2)
        GFX_begin_3c(&gfx, panel_w, panel_h, ph);
    else if (data->color == 3)
        GFX_begin_4c(&gfx, panel_w, panel_h, ph);
    else
        GFX_begin(&gfx, panel_w, panel_h, ph);

    if (gfx.buffer == NULL) return;  // 堆不足时直接放弃本次绘制, 避免空指针导致死机

    // 面板横装(物理竖屏、显示横屏)时, 排版坐标是旋转后的 width x height
    if (data->rotation) GFX_setRotation(&gfx, (GFX_Rotate)data->rotation);
    // 128 RAM 列只有 122 列可见, 横屏后不可见列位于画面顶部, 整体下移避开
    if (data->margin_x || data->margin_y) GFX_setOffset(&gfx, data->margin_x, data->margin_y);

    GFX_firstPage(&gfx);
    do {
        GFX_fillScreen(&gfx, GFX_WHITE);

        LUNAR_SolarToLunar(&Lunar, tm.tm_year + YEAR0, tm.tm_mon + 1, tm.tm_mday);

        switch (data->mode) {
            case MODE_CALENDAR:
                DrawCalendar(&gfx, &tm, &Lunar, data);
                break;
            case MODE_CLOCK:
                DrawClock(&gfx, &tm, &Lunar, data);
                break;
            case MODE_CALENDAR_CLOCK:
#if !defined(EPD_FW_SMALL)
                // 合并模式专为 4.2 寸 400x300 设计; 其他尺寸退回时钟界面兜底
                if (data->width == 400 && data->height == 300)
                    DrawCalendarClock(&gfx, &tm, &Lunar, data);
                else
#endif
                    DrawClock(&gfx, &tm, &Lunar, data);
                break;
            case MODE_TODO:
                DrawList(&gfx, &tm, data, "待办事项");
                break;
            case MODE_TIMETABLE:
                DrawList(&gfx, &tm, data, "课程表");
                break;
            default:
                break;
        }
        if ((data->mode == MODE_CALENDAR || data->mode == MODE_CLOCK || data->mode == MODE_CALENDAR_CLOCK) &&
            (tm.tm_year + YEAR0 == 2025 && tm.tm_mon + 1 == 1)) {
            DrawTimeSyncTip(&gfx, data);
        }
    } while (GFX_nextPage(&gfx, callback, callback_data));

    GFX_end(&gfx);
}
