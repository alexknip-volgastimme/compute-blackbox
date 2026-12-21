// SPDX-License-Identifier: MPL-2.0
// EP4 handling adapted from felucca-bsp usb.c, copyright (C) 2026
// Leo Kuroshita (@kurogedelic), Hügelton Instruments, and Kerem Kilic.
// EP4 DMA buffers and CSR handshakes follow the pinned Black Box BSP.
#if COMPUTE_WET
// TIMER5 owns ASRC input and publishes results. CPU1 never touches a stream, an
// endpoint register, or ALNK memory. Each bank carries its own stream epoch.
static struct {
    UsbAsrcBlock capture, playback;
    volatile unsigned done;
    unsigned inflight;
} usb_batch __attribute__((aligned(32)));

static void usb_render_batch(uint32_t unused)
{
    (void)unused;
    usb_filter_block(&usb_batch.capture);
    usb_filter_block(&usb_batch.playback);
    worker_sync();
    usb_batch.done = 1;
    worker_sync();
}

static void usb_finish_batch(void)
{
    usb_publish_block(&usb_audio.capture, &usb_batch.capture);
    usb_publish_block(&usb_audio.playback, &usb_batch.playback);
}

static int usb_worker_available(void)
{
#if COMPUTE_M7
    // A long IR has a deadline on the next phase even between mailbox jobs.
    if (nam_lane.owner || spl.long_on || spl.pending) return 0;
#endif
    return !wet.owner && !wet.inflight && worker_online() && !worker_busy();
}

static void usb_pump_asrc(void)
{
    // Discard queued samples and any old worker result after a real XRUN.
    if (usb_audio.capture.recover)
        usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, usb_audio.capture.enabled);
    if (usb_audio.playback.recover)
        usb_stream_set(&usb_audio.playback, usb_audio.playback.rate, usb_audio.playback.enabled);
    if (usb_batch.inflight) {
        worker_sync();
        if (!usb_batch.done && worker_busy()) return;
        worker_sync();
        // If the worker was retired mid-job, its immutable window can be retried.
        if (!usb_batch.done) usb_render_batch(0);
        usb_finish_batch();
        usb_batch.inflight = 0;
    }

    if (adaptive_busy || !m3_available()) return;
    if (!usb_audio.capture.enabled && !usb_audio.playback.enabled) return;
    int offload = usb_worker_available();
    usb_batch.capture.count = usb_batch.playback.count = 0;
    if (usb_audio.capture.enabled)
        usb_prepare(&usb_audio.capture, &usb_batch.capture, usb_audio.clock.core_hz / usb_audio.capture.rate,
                    offload, 48);
    if (usb_audio.playback.enabled)
        usb_prepare(&usb_audio.playback, &usb_batch.playback, usb_audio.playback.rate / usb_audio.clock.core_hz,
                    offload, dma.mode->frames);
    if (!(usb_batch.capture.count || usb_batch.playback.count)) return;
    if (!offload) {
        usb_finish_batch();
        return;
    }
    usb_batch.done = 0;
    // Serialize mailbox submission with the higher-priority ALNK dispatcher.
    // ALNK may have reserved the worker while TIMER5 prepared the batch.
    fm1_irq_off();
    if (usb_worker_available())
        usb_batch.inflight = worker_submit(usb_render_batch, 0);
    fm1_irq_on();
    if (!usb_batch.inflight) {
        usb_render_batch(0);
        usb_finish_batch();
    }
}
#endif

static void uac_service(void)
{
    static unsigned online, waiting;
    unsigned audio_online = m3_available();
#if COMPUTE_ADAPTIVE
    // Keep servicing the endpoint FIFOs while the core drains/restarts.
    audio_online |= adaptive_busy;
#endif
    unsigned live = usb.up && usb.config && !usb.suspended && audio_online;
#if COMPUTE_ADAPTIVE
    // ALNK may already be parked when the host suspends or resumes.
    // Alternate settings survive the park, but only a live bus pins DMA.
    if (!live)
        adaptive_usb_request = usb.up && usb.config && !usb.suspended ?
            (uac.alt ? LOAD_IN : 0) | (uo.alt ? LOAD_OUT : 0) : 0;
#endif
    if (live != online) {
        if (!live && usb.up && (uac.alt || uo.alt)) {
            uac_ep4_reset();
            uo_ep4_reset();
        }
        online = live;
        uac_stream(uac.alt, live && uac.alt && m3_admit(m3_load() | LOAD_IN));
        uo_stream(uo.alt, live && uo.alt && m3_admit(m3_load() | LOAD_OUT));
        usb_audio.clock.anchored = 0;
        waiting = 0;
    }
    if (!live || !(uac.alt || uo.alt)) return;
    sie_wr(S_INDEX, 4);
    if (uo.alt) {
        unsigned csr = sie_rd(S_RXCSR1);
        if (csr & 1u) {
            csr |= sie_rd(S_RXCSR2) << 8;
            unsigned bytes = sie_rd(S_RXCOUNT1) | sie_rd(S_RXCOUNT2) << 8;
            fm1_usb_rx_sync();
            if (!(bytes % 4) && bytes <= sizeof(ep4rx)-4) {
                usb_push(&usb_audio.playback, ep4rx, bytes / 4);
                ++usb_audio.playback.packets;
            } else ++usb_bad_packets;
            csr = (csr & ~0x164u) | 0x10u;
            sie_wr(S_RXCSR1, csr & 255);
            sie_wr(S_RXCSR2, csr >> 8);
        }
    }
#if COMPUTE_WET
    usb_pump_asrc();
#endif
    if (!uac.alt) return;
    unsigned csr = sie_rd(S_TXCSR1);
    if (csr & 1) {
        if (waiting < 40 && ++waiting == 40) {
            usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, 0);
            ++usb_capture_stalls;
        }
        return;
    }
    if (!usb_audio.capture.enabled && !m3_admit(m3_load() | LOAD_IN)) return;
    if (!usb_audio.capture.enabled)
        usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, 1);
    waiting = 0;
    if (csr & 4) ++usb_missed_in;
    unsigned n = usb_capture_packet(&usb_audio, ep4tx);
    fm1_usb_ep4_send(ep4tx, n * 4);
    sie_wr(S_TXCSR1, 1);
    ++usb_audio.capture.packets;
}
