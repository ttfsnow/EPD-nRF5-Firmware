#include "strfmt.h"

typedef struct {
    char* buf;
    size_t size;
    size_t pos;
} strfmt_out_t;

static void out_ch(strfmt_out_t* o, char c) {
    if (o->size && o->pos + 1 < o->size) o->buf[o->pos] = c;
    o->pos++;
}

int epd_vsnprintf(char* buf, size_t size, const char* fmt, va_list ap) {
    strfmt_out_t o;
    o.buf = buf;
    o.size = (buf == NULL) ? 0 : size;
    o.pos = 0;

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            out_ch(&o, *fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l' || *fmt == 'h') fmt++;
        char c = *fmt;
        if (c == 0) {
            out_ch(&o, '%');
            break;
        }
        if (c == '%') {
            out_ch(&o, '%');
        } else if (c == 's') {
            const char* s = va_arg(ap, const char*);
            if (s == NULL) s = "(null)";
            while (*s) out_ch(&o, *s++);
        } else if (c == 'c') {
            out_ch(&o, (char)va_arg(ap, int));
        } else if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X') {
            char tmp[12];
            int n = 0;
            int neg = 0;
            unsigned int v;
            if (c == 'd' || c == 'i') {
                int iv = va_arg(ap, int);
                if (iv < 0) {
                    neg = 1;
                    v = (unsigned int)(-(iv + 1)) + 1u;
                } else {
                    v = (unsigned int)iv;
                }
            } else {
                v = va_arg(ap, unsigned int);
            }
            unsigned int base = (c == 'x' || c == 'X') ? 16u : 10u;
            if (v == 0) tmp[n++] = '0';
            while (v) {
                unsigned int d = v % base;
                v /= base;
                tmp[n++] = (char)(d < 10 ? ('0' + d) : ((c == 'X' ? 'A' : 'a') + d - 10));
            }
            int len = n + neg;
            if (pad == '0') {
                if (neg) out_ch(&o, '-');
                for (int i = len; i < width; i++) out_ch(&o, '0');
            } else {
                for (int i = len; i < width; i++) out_ch(&o, ' ');
                if (neg) out_ch(&o, '-');
            }
            while (n) out_ch(&o, tmp[--n]);
        } else {
            out_ch(&o, '%');
            out_ch(&o, c);
        }
    }

    if (o.size) o.buf[o.pos < o.size ? o.pos : o.size - 1] = '\0';
    return (int)o.pos;
}

int epd_snprintf(char* buf, size_t size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = epd_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
