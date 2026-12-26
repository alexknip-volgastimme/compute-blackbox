// SPDX-License-Identifier: GPL-3.0-only
#include "lcd_font.h"

// Blend coverage in native RGB565 channels once per label.
static uint16_t lcd_blend(uint16_t a, uint16_t b)
{
    unsigned red = ((a >> 11) * 2 + (b >> 11) + 1) / 3;
    unsigned green = (((a >> 5) & 63) * 2 + ((b >> 5) & 63) + 1) / 3;
    unsigned blue = ((a & 31) * 2 + (b & 31) + 1) / 3;
    return (red << 11) | (green << 5) | blue;
}

static void lcd_text(uint32_t x, uint32_t y, const char *str, uint16_t fg, uint16_t bg, unsigned scale)
{
    if (!scale || scale > 2 || y + LCD_FONT_HEIGHT * scale > 240) return;
    const uint16_t palette[] = {bg, lcd_blend(bg, fg), lcd_blend(fg, bg), fg};
    while (*str) {
        unsigned code = (uint8_t)*str++;
        unsigned glyph = (code >= 32 && code <= 126 ? code : '?') - 32;
        unsigned descriptor = font_lookup[glyph];
        unsigned w = 1 + (descriptor >> 12);
        if (x + w * scale > 240) break;
        lcd_win(x, y, w * scale, LCD_FONT_HEIGHT * scale);
        const uint8_t *index = font_index + (descriptor & 4095);
        unsigned remaining = 0, row = 0;
        for (unsigned yy = 0; yy < LCD_FONT_HEIGHT; ++yy) {
            if (!remaining) {
                unsigned run = *index++;
                row = font_rows[run & 63];
                remaining = 1 + (run >> 6);
            }
            --remaining;
            for (unsigned repeat = 0; repeat < scale; ++repeat) {
                for (unsigned xx = 0; xx < w; ++xx) {
                    unsigned level = (row >> (2 * xx)) & 3;
                    lcd_px(palette[level]);
                    if (scale == 2) lcd_px(palette[level]);
                }
            }
        }
        lcd_end();
        x += w * scale;
    }
}
