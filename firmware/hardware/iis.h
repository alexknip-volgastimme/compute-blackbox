// SPDX-License-Identifier: GPL-3.0-only
int gpio_direction_output(uint32_t g, int v);
#include "iis_driver.h"

/* ===================== functions provided to the vendor I2S driver ===================== */
const uint8_t log_tag_const_d_AUDIO_IIS = 0, log_tag_const_e_AUDIO_IIS = 0, log_tag_const_i_AUDIO_IIS = 0;
const uint32_t config_asser = 0;
void log_print(int lvl, const char *tag, const char *fmt, ...) { (void)lvl; (void)tag; (void)fmt; }
int  printf(const char *fmt, ...) { (void)fmt; return 0; }
void *os_current_task_rom(void) { return 0; }
void cpu_assert_debug(void) { }
void P33_SYSTEM_RESET(void) { gpio_direction_output(9, 0); fm1_reboot(); }

void *malloc(unsigned n) { return dma_alloc(n); }
void free(void *p) { dma_free(p); }

static volatile uint32_t *jl_preg(uint32_t gpio, uint32_t off)
{
    uint32_t port = gpio >> 4;
    if (port == 3u || port > 7u) return 0;             /* no port D (flash) */
    if (port == 2u && (gpio & 15u) == 7u) return 0;    /* PC7 = display */
    return (volatile uint32_t *)(0x50000u + port * 0x40u + off);
}
static void jl_rmw(uint32_t g, uint32_t off, int on)
{
    volatile uint32_t *r = jl_preg(g, off);
    if (!r) return;
    if (on) *r |= 1u << (g & 15u); else *r &= ~(1u << (g & 15u));
}
int gpio_direction_input(uint32_t g)         { jl_rmw(g, 0x08, 1); return 0; }
int gpio_direction_output(uint32_t g, int v) { jl_rmw(g, 0x00, v); jl_rmw(g, 0x08, 0); return 0; }
int gpio_set_die(uint32_t g, int on)         { jl_rmw(g, 0x0C, on); return 0; }
int gpio_set_pull_up(uint32_t g, int on)     { jl_rmw(g, 0x10, on); return 0; }
int gpio_set_pull_down(uint32_t g, int on)   { jl_rmw(g, 0x14, on); return 0; }


static inline __attribute__((always_inline)) unsigned alnk_banks(void)
{
    unsigned con = *(volatile uint16_t *)0x12e00u;
    return ((con >> 13) & 1u) | (((con >> 12) & 1u) << 1);
}

#if COMPUTE_M7
static inline unsigned alnk_pair_pending(void)
{
    return *(volatile uint8_t *)0x12e08u & 0x30u;
}

static void alnk_clear_pending_pair(void)
{
    // ALNK0 CON2: the SDK acknowledges each pending channel with its low
    // write-one-to-clear bit. Discard both pre-recall events together.
    *(volatile uint8_t *)0x12e08u = 3;
    __asm__ volatile("csync" ::: "memory");
}
#endif

static void dma_sync(void) { __asm__ volatile("csync" ::: "memory"); }

#if COMPUTE_UNIFIED && COMPUTE_BLE
#define ALNK_PAIRED 1
// WL82 ALNK0. iis_open has set the format, addresses and length.
// dma_alloc has cleared both rings. For this SDK, a zero mask advances
// the driver's lifecycle to running without enabling any DMA channel.
static int alnk_start_pair(void)
{
    volatile uint16_t *channels=(volatile uint16_t *)0x12e04u;
    if (*channels & 0x1111u) return 0;
    iis_channel_on(0,0);
    alnk_clear_pending_pair();
    *channels |= 0x11u;
    dma_sync();
    return (*channels & 0x1111u)==0x11u;
}

#if COMPUTE_FAST_ALNK
static unsigned ac_stopped_at;
#endif
// ALNK IRQ masked, amplifier off or both TX banks verified silent.
// Cutting both channels between the RX and TX sample strobes can leave
// a one-frame offset on the NEXT open.
// Wait for a TX bank edge, then stop in the same frame. TIMER4 is 24 MHz.
// Leave all other IRQs live while polling. Discard a delayed observation.
// A missing clock must never prevent driver teardown.
#if COMPUTE_FAST_ALNK
static int alnk_stop_pair(unsigned period)
#else
static void alnk_stop_pair(unsigned period)
#endif
{
    volatile uint16_t *channels=(volatile uint16_t *)0x12e04u;
#if COMPUTE_FAST_ALNK
    if ((*channels&0x11u)!=0x11u) return 0;
#else
    if ((*channels&0x11u)!=0x11u) return;
#endif
    unsigned start=fm1_ticks(), prev=start, banks=alnk_banks();
    do {
        unsigned now=fm1_ticks(), next=alnk_banks();
        if ((next^banks)&2) {
            fm1_irq_off();
            if (fm1_ticks()-prev<100) {
                while (fm1_ticks()-now<100) {}
                *channels &= ~0x11u;
                dma_sync();
#if COMPUTE_FAST_ALNK
                ac_stopped_at=fm1_ticks();
                fm1_irq_on();
                return 1;
#else
                fm1_irq_on();
                break;
#endif
            }
            fm1_irq_on();
        }
        banks=next;
        prev=now;
    } while (prev-start<2*period);
#if COMPUTE_FAST_ALNK
    return 0;
#endif
}
#endif
