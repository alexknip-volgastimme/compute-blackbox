// SPDX-License-Identifier: GPL-3.0-only
// Record the same RGB565 windows and pixels the foreground sends to SPI.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned windows, written, expected, right, ink, shades;
static uint16_t screen[240][240], reference[240][240];
static unsigned left, top, width, pixels;
static void lcd_win(unsigned x, unsigned y, unsigned w, unsigned h)
{
    assert(x + w <= 240 && y + h <= 240 && w && h);
    left=x; top=y; width=w;
    ++windows;
    expected = w * h;
    written = 0;
    right = x + w;
}
static void lcd_px(uint16_t color)
{
    screen[top+written/width][left+written%width]=color;
    ++pixels;
    ++written;
    if (color) ++ink;
    if (color && color != 0xffff) ++shades;
}
static void lcd_end(void) { assert(written == expected); }
#include "../firmware/hardware/lcd_text.h"

static void lcd_rect(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t bg)
{
    lcd_win(x,y,w,h);
    for (unsigned i=0; i<w*h; ++i) lcd_px(bg);
    lcd_end();
}
#include "../firmware/hardware/lcd_value.h"

static void sweep(void)
{
    char cache[8]="", label[8];
    unsigned incremental=0, full=0;
    memset(screen,0,sizeof screen);
    for (int i=0; i<=200; ++i) {
        unsigned position=i<=100 ? i : 200-i;
        snprintf(label,sizeof label,"%u%%",position);
        pixels=0;
        lcd_update_text(8,67,label,cache,0xffff,0,2);
        incremental+=pixels;
        memcpy(reference,screen,sizeof screen);
        pixels=windows=0;
        lcd_update_text(8,67,label,cache,0xffff,0,2);
        assert(!windows);
        lcd_rect(8,67,148,62,0);
        lcd_text(8,67,label,0xffff,0,2);
        full+=pixels;
        assert(!memcmp(screen,reference,sizeof screen));
    }
    printf("Master 0..100..0, percent field only: %u vs %u pixels including old clear\n",
           incremental,full);
    assert(incremental < full/4);
}
static void fits(const char *label, unsigned x, unsigned y, unsigned scale, unsigned limit)
{
    windows = ink = shades = 0;
    lcd_text(x, y, label, 0xffff, 0, scale);
    assert(windows == strlen(label) && right <= limit && ink && shades);
}

// RGB565 checksum from the uncompressed 0.8.4-dma renderer. Include
// widths, every printable glyph and both scales (including blank margins).
static uint32_t glyph_pixels(void)
{
    uint32_t hash=2166136261u;
    for (unsigned scale=1;scale<=2;scale++)
        for (char c=32;c<127;c++) {
            lcd_text(0,0,(char[]){c,0},0xf800,0x001f,scale);
            hash=(hash^right)*16777619u;
            for (unsigned y=0;y<LCD_FONT_HEIGHT*scale;y++)
                for (unsigned x=0;x<right;x++)
                    hash=(hash^screen[y][x])*16777619u;
        }
    return hash;
}

int main(void)
{
    assert(glyph_pixels()==0xaef69f8cu);
    sweep();
    fits("0.8.5-lib6-proxy",8,193,1,240);
    fits("BUILD 000000000000",8,215,1,240);
    fits("COMPUTE 0.2.2", 8, 3, 1, 240);
    fits("bench-trace-48000-64", 8, 25, 1, 240);
    fits("100%", 8, 67, 2, 156);
    fits("CLIP", 171, 69, 1, 226);
    fits("-68.0 dB", 8, 109, 1, 156);
    fits("DMA pointer or length", 8, 154, 1, 240);
    fits("DMA stream stalled", 8, 154, 1, 232);
    fits("Faults 4294967295", 8, 175, 1, 232);
    fits("DDDDDDDD/DDDDDDDD", 8, 196, 1, 240);
    fits("HOME 2s: recovery", 8, 218, 1, 240);
    fits("Keep power connected", 8, 80, 1, 240);
    fits("PARA open  Feet tuner", 8, 218, 1, 240);
    fits("Push: edit  HOME: back", 8, 218, 1, 240);
    fits("Push: set  HOME: back", 8, 218, 1, 240);
    fits("CPU0 100%  CPU1 0%", 8, 218, 1, 240);
    fits("Peak >9999 us", 8, 69, 1, 160);
    fits("Gap est >9999 us", 8, 196, 1, 240);
    fits("Run err 4294967295", 8, 175, 1, 240);
    fits("Push: reset peaks", 8, 218, 1, 240);
    fits("CPU0 100%  CPU1 0%", 8, 96, 1, 240);
    fits("Down BYP  Up slot", 8, 196, 1, 240);
    fits("2  Bypassed", 8, 69, 1, 160);
    fits("Output 100", 8, 96, 1, 240);
    fits("A4 = 440", 143, 46, 1, 232);
    fits("A#2", 8, 69, 2, 91);
    fits("Mode limit", 58, 81, 1, 160);
    fits("-50 c", 91, 81, 1, 160);
    fits("-84 dBFS", 8, 96, 1, 160);
    windows = 0;
    lcd_text(238, 0, "A", 0xffff, 0, 1);
    lcd_text(0, 221, "A", 0xffff, 0, 1);
    assert(!windows);
    puts("PASS: LCD label fit, scaled glyphs, antialiasing and window bounds");
}
