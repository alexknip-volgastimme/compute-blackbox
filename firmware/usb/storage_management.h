// SPDX-License-Identifier: GPL-3.0-only
// Only logical library entries, saved LLPs and the public preferences word
// cross this interface. The host cannot supply physical Flash addresses.
#include "../core/version.h"
static unsigned storage_exchange(const uint8_t *p,unsigned n,uint8_t *out,unsigned *size)
{
    if (n<7 || !fx_u32(p+1)) return FX_FORMAT;
    if (!store_supported) return FX_IO;
    unsigned offset=fx_u16(p+5);
    if (p[0]==STORAGE_INFO && n==7 && !offset) {
        static const char build[]=COMPUTE_VERSION " " BUILD_ID;
        uint32_t prefs;
        int mode=llp_pause();
        if (mode==-2) return FX_AUDIO_BUSY;
        int failed=(!store_ready && store_mount()) || (!llp_ready && llp_mount()) || prefs_read(&prefs);
        if (!store_resume_audio(mode)) return FX_MODE;
        if (failed) return FX_IO;
        memcpy(out,&prefs,4);
        memcpy(out+4,&library.revision,4);
        out[8]=STORE_SLOTS;
        memcpy(out+9,build,sizeof build);
        *size=9+sizeof build;
        for (unsigned i=0;i<STORE_SLOTS;++i) if (library.entries[i].kind==STORE_MICRO) {
            ota_wr32(out+*size,library.entries[i].generation);
            *size+=4;
            break;
        }
        return FX_OK;
    }
    if (!store_ready || !llp_ready) return FX_IO;
    if (p[0]==STORAGE_WORK_INFO || p[0]==STORAGE_WORK_READ) return llp_work_export(p,n,out,size);
    if (p[0]==STORAGE_WORK_LOAD && n==7 && !offset) return llp_recover_work();
    if (p[0]==STORAGE_READ && n==16) {
        for (unsigned i=0;i<STORE_SLOTS;++i) {
            const StoreEntry *e=&library.entries[i];
            if (!e->id || e->kind!=p[7] || e->id!=fx_u32(p+8) || e->generation!=fx_u32(p+12)) continue;
            if (offset>=e->size || offset%128 || store_damaged[i]) return FX_DAMAGED;
            uint32_t token=fx_u32(p+1);
            if (!offset) {
                int mode=llp_pause();
                if (mode==-2) return FX_AUDIO_BUSY;
                fx_upload.id=0;
                unsigned rc=store_file(i,fx_transfer,NULL);
                if (!store_resume_audio(mode)) return FX_MODE;
                if (rc) return rc;
                fx_upload.id=token;
                fx_upload.slot=i;
                fx_upload.size=e->size;
                fx_upload.received=e->generation;
                fx_upload.committed=STORAGE_READ;
            }
            if (fx_upload.id!=token || fx_upload.slot!=i || fx_upload.committed!=STORAGE_READ ||
                fx_upload.size!=e->size || fx_upload.received!=e->generation) return FX_ORDER;
            unsigned count=e->size-offset;
            if (count>128) count=128;
            memcpy(out,&e->size,2);
            memcpy(out+2,fx_transfer+offset,count);
            *size=count+2;
            return FX_OK;
        }
        return FX_ORDER;
    }
    if (p[0]==STORAGE_CHECK_PRESET && n>=7 && n<=7+LLP3_FILE_BYTES) {
        LlpPreset preset;
        return llp_decode(p+7,n-7,&preset);
    }
    if (p[0]==STORAGE_CLEAR && n==7 && !offset) {
#if COMPUTE_LIB6
        // LIB5's bulk clear erases sectors that now hold live objects.
        return FX_ORDER;
#else
        FxSetup empty={.enabled=0};
        unsigned rc=fx_publish(&empty);
        if (rc) return rc;
        int mode=llp_pause();
        if (mode==-2) return FX_AUDIO_BUSY;
        for (unsigned addr=LLP_LO;addr<LLP_HI && !rc;addr+=M6_SECTOR)
            if (llp_erase(addr)) rc=FX_IO;
        for (unsigned addr=LLP_EXT_LO;addr<LLP_EXT_HI && !rc;addr+=M6_SECTOR)
            if (llp_erase(addr)) rc=FX_IO;
        for (unsigned addr=LLP_WORK_LO;addr<LLP_WORK_HI && !rc;addr+=M6_SECTOR)
            if (llp_erase(addr)) rc=FX_IO;
        llp_work_reset();
        for (unsigned i=0;i<STORE_SLOTS && !rc;++i)
            if (library.entries[i].kind==STORE_MICRO)
                rc=store_change_kind(1,NULL,0,library.entries[i].generation,STORE_MICRO);
        micro_cached=0;
#if COMPUTE_BLE
        if (!rc && bt_factory_reset()) rc=FX_IO;
#else
        if (!rc && prefs_write_eq(UINT32_MAX,0)) rc=FX_IO;
#endif
        if (rc) {
            llp_mount();
            return store_resume_audio(mode) ? rc : FX_MODE;
        }
        unsigned reset_override=latency_override!=LATENCY_PRESET;
        prefs_load();
        llp_boot();
        if (!llp_ready) rc=FX_IO;
        if (!rc) {
            llp_settings(&llp_edit);
            panel_home();
            ++preset_epoch;
            if (reset_override) {
                rc=commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_EDIT);
                if (!rc) return FX_OK;
            }
        }
        return store_resume_audio(mode) ? rc : FX_MODE;
#endif
    }
    if (p[0]==STORAGE_PREFS && n==11 && !offset) {
        uint32_t word=fx_u32(p+7);
        if (!prefs_valid(word)) return FX_FORMAT;
        unsigned rc=prefs_apply_latency(prefs_tagged(word) ? prefs_latency(word) : LATENCY_PRESET,word);
        if (!rc) prefs_decode(word);
        return rc;
    }
    return FX_FORMAT;
}
