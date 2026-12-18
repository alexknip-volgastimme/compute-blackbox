// SPDX-License-Identifier: GPL-3.0-only
#include "m6_store.h"

#if COMPUTE_M7
static void llp_removing(unsigned id);
static unsigned llp_module_update(uint8_t *file,unsigned size);
#endif
static int store_supported;
static int store_pause_audio(void);
static int store_resume_audio(int mode);

#if !COMPUTE_M7
// Pre-preset firmware starts with the first installed effect.
static unsigned store_boot_read(void)
{
    if (!store_supported || store_mount()) return 0;
    for (unsigned i = 0; i < STORE_SLOTS; ++i) {
        if (!library.entries[i].id || library.entries[i].kind) continue;
        unsigned rc = store_file(i, fx_transfer, NULL);
        if (!rc) return library.entries[i].size;
        if (rc == FX_IO) { store_ready = 0; return 0; }
        store_damaged[i] = rc==FX_ABI ? 2 : 1;
    }
    return 0;
}
static void store_boot_play(unsigned n)
{
    if (n && !fx_install(fx_transfer, n, 0, 0)) {
        panel_effect_open(0);
    }
}
#endif

static __attribute__((noinline,minsize)) void panel_select_remaining(void)
{
    if (fx_live.slot[fx_selected]) return;
    for (unsigned i = 0; i < FX_SLOTS; ++i) {
        if (fx_live.slot[i]) { panel_effect_open(i); return; }
    }
    service = GATE_SERVICE;
    panel_home();
}

#if COMPUTE_M7
// The wire slot is 0-based. The IR directory reserves ID zero for free entries.
static unsigned store_edit_ir(unsigned slot, const uint8_t *file, unsigned size, unsigned generation)
{
    if (slot >= 32 || (!file && !generation)) return FX_BOUNDS;
    if (!store_supported) return FX_IO;
    int mode = store_pause_audio();
    if (mode == -2) return FX_AUDIO_BUSY;
    unsigned rc = store_ready ? FX_OK : store_mount();
    if (!rc) rc = store_change_kind(slot+1,file,size,generation,STORE_IR);
    if (!rc && !file && spl.bound && spl.ir_slot==slot) {
        spl.bound=0;
        if (!spl.owner || !fx_exchange(spl.owner->image)) {
            split_epoch();
            spl.long_on=0;
        }
    }
    return store_resume_audio(mode) ? rc : FX_MODE;
}
#endif

static __attribute__((noinline,minsize)) unsigned store_edit(uint32_t id, uint8_t *file, unsigned size, uint32_t generation)
{
    if (!store_supported) return FX_IO;
#if COMPUTE_M7
    if (file) return llp_module_update(file,size);
#endif
    if (file) {
        unsigned rc = fx_validate(file, size);
        if (rc) return rc;
    }
#if COMPUTE_M7
    int mode = park_preset_audio();
#else
    int mode = store_pause_audio();
#endif
    if (mode == -2) return FX_AUDIO_BUSY;
    unsigned rc = store_ready ? FX_OK : store_mount();
    if (!rc) rc = store_change(id, file, size, generation);
    if (!store_resume_audio(mode)) return FX_MODE;
    if (rc) {
#if COMPUTE_M7
        fade_from_silence();
#endif
        return rc;
    }
    if (file) {
#if !COMPUTE_M7
        // M8 keeps library changes independent of the working chain.
        if (!fx_install(file, size, 0, 0)) panel_effect_open(0);
#endif
        return FX_OK;
    }

#if COMPUTE_M7
    llp_removing(id);
#endif
    FxSetup next = fx_live;
    for (unsigned i = 0; i < FX_SLOTS; ++i) {
        if (next.slot[i] && fx_u32(next.slot[i]->image+12) == id) {
            next.slot[i] = 0;
            next.enabled &= ~(1u << i);
        }
    }
    rc=fx_publish_edit(&next);
#if COMPUTE_M7
    fade_from_silence();
#endif
    if (!rc) panel_select_remaining();
    return rc;
}

static __attribute__((noinline,minsize)) unsigned store_read_module(unsigned entry)
{
#if COMPUTE_M7
    // A catalog read needs silent banks and an idle worker. Keep I2S
    // clocking so adding an effect does not reopen the live DMA driver.
    int mode = park_preset_audio();
#else
    int mode = store_pause_audio();
#endif
    if (mode == -2) return FX_AUDIO_BUSY;
    unsigned rc = store_file(entry, fx_transfer, NULL);
    if (rc == FX_DAMAGED) store_damaged[entry] = 1;
    if (!store_resume_audio(mode)) {
#if COMPUTE_ADAPTIVE
        adaptive_notice(audio_stop_reason ? audio_stop_reason : "Audio restart failed");
#endif
        return FX_MODE;
    }
    return rc;
}

static unsigned store_activate(uint32_t id, uint32_t generation, unsigned slot, unsigned parallel)
{
    if (!store_ready) return FX_IO;
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *e=&library.entries[i];
        if (e->kind || !id || e->id!=id || e->generation!=generation) continue;
        unsigned rc=store_read_module(i);
        if (!rc) rc=fx_install(fx_transfer,e->size,slot,parallel);
#if COMPUTE_M7
        if (rc) fade_from_silence();
#endif
        if (!rc) {
            panel_effect_open(slot);
        }
        return rc;
    }
    return FX_NOT_INSTALLED;
}
