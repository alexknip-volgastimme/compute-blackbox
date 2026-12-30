/* SPDX-License-Identifier: MPL-2.0
 * Derived from felucca-bsp / OpenPocket app.ld.
 * Copyright (C) 2026 Leo Kuroshita, Hügelton Instruments */
MEMORY {
    XIP (rx) : ORIGIN = 0x02000120, LENGTH = DEFINED(APP_SIZE) ? APP_SIZE : 0x9D740
    /* Leave the ROM/SPL staging area below 0x01C04000 and crt0's
       diagnostic scratch at 0x01C07F00 outside the BLE allocation. */
    BLERAM (rw) : ORIGIN = 0x01C04000, LENGTH = 0x3F00
    RAM (rw) : ORIGIN = 0x01C08000, LENGTH = 96K
    DSPPOOL (rw) : ORIGIN = 0x01C20000, LENGTH = 0x3E000
    RAMTEXT (rx) : ORIGIN = 0x01C5E000, LENGTH = 0x16000
    NOINIT (rw) : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS {
    /* Keep infrequently used protocol code after the existing XIP code and constants. */
    .text : {
        KEEP(*(.text.crt0))
        /* Group the LIB5 paint, ALNK, USB and effect paths separately.
           Keep the timer and foreground from evicting ALNK cache lines
           during repaint. Leave vector contents and constant order intact. */
        *m12-unified/*.o(.text.lcd_* .text.lspi_* .text.ft_*)
        *m12-modern/*.o(.text.lcd_* .text.lspi_* .text.ft_*)
        /* The shared LIB6 image uses 64-byte XIP lines. Keep the
           first ALNK vector out of the last display cache line. */
        . = ALIGN(DEFINED(LIB6_IMAGE) ? 64 : 1);
        _audio_xip_begin = .;
        *m12-unified/*.o(.text.isr_alnk0 .text.fm1_alnk0_irq .text.iis_irq_handler
            .text.receive .text.transmit .text.callback .text.dma_callback .text.adaptive_observe
            .text.dma_slice .text.dma_diag_active .text.m3_dma_transfer
            .text.m3_slice .text.raw_transfer .text.graph_transfer .text.scale)
        *m12-modern/*.o(.text.isr_alnk0 .text.fm1_alnk0_irq .text.iis_irq_handler
            .text.receive .text.transmit .text.callback .text.dma_callback .text.adaptive_observe
            .text.dma_slice .text.dma_diag_active .text.m3_dma_transfer
            .text.m3_slice .text.raw_transfer .text.graph_transfer .text.scale)
        _audio_xip_end = .;
        /* Keep panel indicators with the shift register, away from ALNK cache lines. */
        *m12-unified/*.o(.text.fm1_timer5_irq .text.usb_poll .text.sie_rd .text.sie_wr
            .text.panel_shift .text.panel_lights .text.panel_display_state .text.foreground_due)
        *m12-modern/*.o(.text.fm1_timer5_irq .text.usb_poll .text.sie_rd .text.sie_wr
            .text.panel_shift .text.panel_lights .text.panel_display_state .text.foreground_due)
        *m12-unified/*.o(.text.fx_process .text.effect_chain_process
            .text.worker_busy .text.worker_online .text.worker_submit
            .text.fx_u16 .text.fx_get .text.fx_budget_key .text.llfx_bus_sample)
        *m12-modern/*.o(.text.fx_process .text.effect_chain_process
            .text.worker_busy .text.worker_online .text.worker_submit
            .text.fx_u16 .text.fx_get .text.fx_budget_key .text.llfx_bus_sample)
        /* Unified only. Avoid conflicts between the UI, USB poll and audio
           IRQ in the 64-byte XIP cache lines. Keep .rodata (notably modes)
           in object order. See docs/UNIFIED-INTEGRATION-STATUS.md. */
        *m12-unified-*/core.o(.text.usb_poll)
        *m12-unified-*/core.o(.text.adaptive_observe)
        *m12-unified-*/fm1_vec.o(.text*)
        *m12-unified-*/fm1_isr.o(.text*)
        *m12-unified-*/core.o(.text*)
        *m12-unified-*/mode.o(.text*)
        *m12-unified-*/scale_probe.o(.text*)
        *m12-unified-*/asrc.o(.text*)
        /* Keep snapshot and timing helpers outside the XIP sets shared
           by panel sampling, the ALNK handler and the start of m3_slice. */
        *m12-unified/*.o(.text.llp_capture .text.worst_pair .text.fm1_ticks .text.cpu_stamp)
        *m12-modern/*.o(.text.llp_capture .text.worst_pair .text.fm1_ticks .text.cpu_stamp)
        /* Group panel polling and foreground service outside the ALNK and USB cache lines. */
        *m12-unified/*.o(.text.panel_buttons .text.panel_sample .text.adaptive_service .rodata.panel_buttons.key_bits)
        *m12-modern/*.o(.text.panel_buttons .text.panel_sample .text.adaptive_service .rodata.panel_buttons.key_bits)
        /* Keep the UI helpers and foreground run loop together to reduce ALNK conflicts. */
        *m12-unified/*.o(.text.sequence_draw .text.ui_*)
        *m12-modern/*.o(.text.sequence_draw .text.ui_*)
        *m12-unified/*.o(.text.run)
        *m12-modern/*.o(.text.run)
        /* Keep RAW and attack dispatch out of the hot USB and panel polling sets. */
        *m12-unified/*.o(.text.fx_input_attack .text.fx_process_raw .text.fx_raw_input_port)
        *m12-modern/*.o(.text.fx_input_attack .text.fx_process_raw .text.fx_raw_input_port)
        *(.text*) *(.rodata*) *(.xip_cold)
        _probe_start = ALIGN(., 32);
        *(.probe.kernel)
        _probe_end = .;
        . = ALIGN(4);
        _etext = .;
    } > XIP
    .ram_text : { _rt_start = .; *(.ram_text*) *(.c1_text) . = ALIGN(4); _rt_end = .; } > RAMTEXT AT > XIP
    /* LLFX banks use the contiguous executable SRAM above resident RAM code. */
    .fx_pool (NOLOAD) : { *(.fx_pool) } > DSPPOOL
    /* LLFX descriptors are independent of the variable-sized DSP histories. */
    .fx_states (NOLOAD) : {
        _fx_states_start = .;
        *(.fx_states)
        . = ALIGN(4);
        _fx_states_end = .;
    } > RAMTEXT
    _llfx_banks = ALIGN(., 16);
    _llfx_end = LIBRARY_POOL ? ORIGIN(RAMTEXT) + LENGTH(RAMTEXT) : _llfx_banks + 3 * 4096;
    ASSERT(_llfx_end <= ORIGIN(RAMTEXT) + LENGTH(RAMTEXT), "LLFX banks exceed RAMTEXT")
    _rt_load = LOADADDR(.ram_text);
    .ble (NOLOAD) : {
        _ble_start = .;
        . = ALIGN(4); _ble_radio_start = .;
        /* Leave a sentinel at each end of the engine-visible objects. */
        *ble-radio.o(.ble.dma.head)
        *ble-radio.o(.bss.bb)
        *ble-radio.o(.ble.dma.middle)
        *ble-radio.o(.bss.fm1_ble_pll_tbl)
        *ble-radio.o(.ble.dma.tail)
        *ble-radio.o(.bss* .sbss* COMMON)
        . = ALIGN(4); _ble_radio_end = .;
        *(.ble.report) *(.panel.scratch)
        _ble_end = .;
    } > BLERAM
    .data : { _data_start = .; *(.data* .sdata*) . = ALIGN(4); _data_end = .; } > RAM AT > XIP
    _data_load = LOADADDR(.data);
    .bss (NOLOAD) : { _bss_start = .; *(.bss* .sbss* COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    /* M4 prepares its route in unused main SRAM after the static DMA arena
       and all other data/BSS. Both stacks live in separate address ranges. */
    _effect_storage = ALIGN(_bss_end, 8);
    _effect_storage_end = ORIGIN(RAM) + LENGTH(RAM);
    .noinit (NOLOAD) : {
        *(.noinit*) *(.ble.core) . = ALIGN(4);
        _cpu1_diag_start = .; *(.cpu1_diag) . = ALIGN(4); _cpu1_diag_end = .;
        *(.crash.history) *(.scale.history) KEEP(*(.scale.reserved)) *(.dma.history)
        /* CPU0 reconstructs this expendable cache on every boot. */
        *(.lib6.directory)
    } > NOINIT
    _guard0 = 0x01C74000; _ustack_lo = 0x01C74100; _ustack_top = 0x01C7A000;
    _guard1 = 0x01C7A000; _sstack_lo = 0x01C7A100; _sstack_top = 0x01C7C000;
    ASSERT(_etext - ORIGIN(RAMTEXT) < 0x400000, "XIP outside pi32v2 RAM call range")
    /DISCARD/ : { *(.comment) *(.note*) }
}
