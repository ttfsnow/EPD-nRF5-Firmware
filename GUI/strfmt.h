#ifndef __STRFMT_H__
#define __STRFMT_H__

#include <stdarg.h>
#include <stddef.h>

// 精简版 snprintf/vsnprintf: 仅支持 %d %i %u %x %X %s %c %% 及 0 填充宽度,
// 替代 microlib printf 以节省数 KB Flash(本固件不使用浮点格式).
int epd_vsnprintf(char* buf, size_t size, const char* fmt, va_list ap);
int epd_snprintf(char* buf, size_t size, const char* fmt, ...);

#ifndef STRFMT_NO_REDIRECT
#define snprintf epd_snprintf
#define vsnprintf epd_vsnprintf
#endif

#endif
