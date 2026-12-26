// SPDX-License-Identifier: GPL-3.0-only
// Delay each DMA read to the last possible moment, immediately before
// the next transfer. Catch writes to a half still owned by the controller.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { CS=2, DC=16, PX_ROW_OFFSET=0 };
static uint32_t PB_OUT;
static const uint8_t *pending;
static uint8_t frozen[2048];
static unsigned bytes, count, packets, solid;
static void lspi_wait(void)
{
    if (!pending) return;
    assert(!memcmp(frozen,pending,bytes));
    for (unsigned i=0;i<bytes;i+=2) {
        uint16_t color=solid ? 0x7de2 : (uint16_t)(count*71u);
        assert((pending[i]<<8|pending[i+1])==color);
        ++count;
    }
    pending=NULL;
}
static void lspi_dma(const void *p,uint32_t n)
{
    lspi_wait();
    assert(n && !(n&1) && n<=sizeof frozen && !((uintptr_t)p&3));
    memcpy(frozen,p,n);
    pending=p;
    bytes=n;
    ++packets;
}
static void lcd_cmd(uint8_t c,const uint8_t *p,uint32_t n)
{
    lspi_wait();
    assert((c==0x2a || c==0x2b) && n==4 && !p[0] && !p[2] && p[1]<=p[3] && p[3]<240);
}
static void spi_byte(uint8_t b) { assert(b==0x2c); lspi_wait(); }
static void fm1_wdt_feed(void) {}
#include "../firmware/hardware/lcd_stream.h"
int main(void)
{
    _Static_assert(sizeof lbuf==2048,"LCD SRAM budget");
    for (unsigned w=1;w<=240;w++) for (unsigned h=1;h<=240;h+=11) {
        count=packets=solid=0;
        lcd_win(240-w,240-h,w,h);
        for (unsigned i=0;i<w*h;++i) lcd_px(i*71u);
        lcd_end();
        assert(!pending && count==w*h && packets==(w*h+511)/512);
        count=packets=0;
        solid=1;
        lcd_rect(240-w,240-h,240,240,0x7de2);
        assert(!pending && count==w*h && packets==(w*h+1023)/1024);
    }
    puts("PASS deferred SPI reads, double buffering, clipped solid fills and stream tails");
}
