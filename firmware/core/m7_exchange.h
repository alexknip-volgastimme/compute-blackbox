// SPDX-License-Identifier: GPL-3.0-only
// Wire opcodes use the LLFX transaction envelope. A file is independent of
// its library slot. Import updates the stored copy; Load publishes it on stage.
enum { LLP_INFO=32, LLP_READ, LLP_PUT, LLP_CHUNK=128 };
enum { LLP1_FILE_BYTES=448, LLP2_FILE_BYTES=456, LLP3_FILE_BYTES=584, LLP4_FILE_BYTES=712, LLP5_FILE_BYTES=748 };

#if COMPUTE_LIB6
enum { LLP_FILE_MAX=LLP6_PRESET_BYTES+12 };
static unsigned llp_decode(const uint8_t *bytes,unsigned n,LlpPreset *preset)
{
    if (n!=LLP_FILE_MAX || fx_u32(bytes)!=LLP6_MAGIC || fx_u32(bytes+4)!=n ||
        fx_u32(bytes+n-4)!=llp_crc(bytes,n)) return FX_FORMAT;
    memcpy(preset,bytes+8,sizeof *preset);
    return llp_valid(preset) ? FX_OK : FX_FORMAT;
}

static void llp_encode(uint8_t *bytes,unsigned size,const LlpPreset *preset)
{
    uint32_t magic=LLP6_MAGIC;
    memcpy(bytes,&magic,4);
    memcpy(bytes+4,&size,4);
    memcpy(bytes+8,preset,sizeof *preset);
    uint32_t crc=llp_crc(bytes,size);
    memcpy(bytes+size-4,&crc,4);
}
static unsigned llp_file_bytes(const LlpPreset *p,int storage) { (void)p; (void)storage; return LLP_FILE_MAX; }
#define LLP_UPLOAD_SIZE(n) ((n)==LLP_FILE_MAX)
#else
enum { LLP_FILE_MAX=LLP5_FILE_BYTES };
#define LLP_UPLOAD_SIZE(n) ((n)==LLP4_FILE_BYTES || (n)==LLP5_FILE_BYTES)
static unsigned llp_file_bytes(const LlpPreset *p,int storage)
{
    unsigned format=llp_extended(p);
    return format==3 ? LLP5_FILE_BYTES : format==2 ? LLP4_FILE_BYTES : format || storage ?
           LLP3_FILE_BYTES : LLP2_FILE_BYTES;
}
static unsigned llp_decode(const uint8_t *bytes,unsigned n,LlpPreset *preset)
{
    if (n!=LLP1_FILE_BYTES && n!=LLP2_FILE_BYTES && n!=LLP3_FILE_BYTES && n!=LLP4_FILE_BYTES && n!=LLP5_FILE_BYTES) return FX_FORMAT;
    unsigned magic=n==LLP5_FILE_BYTES ? LLP5_MAGIC : n==LLP4_FILE_BYTES ? LLP4_MAGIC : n==LLP3_FILE_BYTES ? LLP3_MAGIC :
                   n==LLP2_FILE_BYTES ? LLP_MAGIC : LLP1_MAGIC;
    if (fx_u32(bytes)!=magic || fx_u32(bytes+4)!=n || fx_u32(bytes+n-4)!=llp_crc(bytes,n)) return FX_FORMAT;
    llp_unpack(preset,bytes+8,n-12);
    unsigned format=n==LLP5_FILE_BYTES ? 3 : n==LLP4_FILE_BYTES ? 2 : n==LLP3_FILE_BYTES ? 1 : 0;
    return !preset->usb_extra && llp_extended(preset)<=format && llp_valid(preset) ? FX_OK : FX_FORMAT;
}

static void llp_encode(uint8_t *bytes,unsigned size,const LlpPreset *preset)
{
    uint32_t magic=size==LLP5_FILE_BYTES ? LLP5_MAGIC : size==LLP4_FILE_BYTES ? LLP4_MAGIC : size==LLP3_FILE_BYTES ? LLP3_MAGIC : LLP_MAGIC;
    uint32_t length=size;
    memcpy(bytes,&magic,4);
    memcpy(bytes+4,&length,4);
    llp_pack(bytes+8,preset,size-12);
    bytes[8+432]&=~0x30u; // portable channel byte keeps reserved bits clear
    uint32_t crc=llp_crc(bytes,size);
    memcpy(bytes+size-4,&crc,4);
}

#endif
static unsigned llp_work_upload(const uint8_t *p,unsigned n)
{
    if (n!=9 || fx_u16(p+5)!=fx_upload.size || !LLP_UPLOAD_SIZE(fx_upload.size) ||
        fx_upload.received!=fx_upload.size || fx_upload.slot || fx_upload.parallel ||
        p[7]>LLP_SLOTS || p[8]>1 || (p[7]<LLP_SLOTS && !llp_exists(p[7]))) return FX_FORMAT;
    LlpWorking work={.origin=p[7],.dirty=p[8],.bank=llp_sound_epoch()};
    unsigned rc=llp_decode(fx_transfer,fx_upload.size,&work.preset);
    if (rc) return rc;
    int mode=llp_pause();
    if (mode==-2) return FX_IO;
    rc=llp_work_write(&work);
    if (!rc) fx_upload.committed=STORAGE_WORK_PUT;
    return store_resume_audio(mode) ? rc : FX_MODE;
}

static __attribute__((noinline)) unsigned llp_work_export(const uint8_t *p,unsigned n,uint8_t *out,unsigned *size)
{
    unsigned offset=fx_u16(p+5);
    int meta=p[0]==STORAGE_WORK_INFO;
    int extended=n==12 && p[11]==1;
    if (meta ? n!=7 || offset : (n!=11 && !extended) || offset>=LLP_FILE_MAX) return FX_FORMAT;
    if (!keep_last_state && llp_active!=LLP_TEMP) return meta ? FX_OK : FX_ORDER;
    LlpWorking work;
    llp_capture_work(&work);
    if (!llp_has_working() && !work.dirty) return meta ? FX_OK : FX_ORDER;
    uint32_t hash=llp_work_hash(&work);
    if (meta) {
        out[0]=work.origin;
        out[1]=work.dirty;
        memcpy(out+2,&hash,4);
        *size=6;
    } else {
        if (fx_u32(p+7)!=hash) return FX_ORDER;
        uint8_t file[LLP_FILE_MAX];
        unsigned length=llp_file_bytes(&work.preset,1);
        if (length<LLP4_FILE_BYTES) length=LLP4_FILE_BYTES;
        if (offset>=length) return FX_FORMAT;
        if (!extended) work.preset.color_hi=0;
        llp_encode(file,length,&work.preset);
        *size=length-offset<LLP_CHUNK ? length-offset : LLP_CHUNK;
        memcpy(out,file+offset,*size);
    }
    return FX_OK;
}

static __attribute__((noinline,minsize)) unsigned llp_import(unsigned slot, unsigned base, const LlpPreset *preset)
{
    if (slot>=LLP_SLOTS) return FX_FORMAT;
    if (!store_supported) return FX_IO;
    // Retry after a lost ACK without another erase or an audio interruption.
    if (llp_ready && llp_cached == LLP_CACHE_KEY(slot) && llp_exists(slot) &&
        !memcmp(&LLP_VALUE(slot),preset,sizeof *preset)) return FX_OK;
    int mode=llp_pause();
    if (mode==-2) return FX_IO;
    unsigned rc = llp_cache(slot);
    if (!rc && llp_exists(slot) && !memcmp(&LLP_VALUE(slot), preset, sizeof *preset)) {
        return store_resume_audio(mode) ? FX_OK : FX_MODE;
    }
    if (!rc && llp_generation!=base) rc=FX_ORDER;
    if (!rc) {
#if COMPUTE_LIB6
        rc=bank_replace(slot,preset,llp_selected==LLP_SLOTS ? slot : llp_selected);
#else
        LlpBank b=llp_bank;
        b.selected = llp_selected==LLP_SLOTS ? slot : llp_selected;
        b.used |= 1u<<(slot%LLP_PER_GROUP);
        b.preset[slot%LLP_PER_GROUP]=*preset;
        rc=llp_checkpoint(&b);
#endif
        if (!rc) preset_changed();
        if (!rc && (int)slot==llp_active) {
            saved_sound=*preset;
            llp_scene_pending=0;
            if (!keep_last_state) llp_quiet_frames=-1;
            panel_dirty=1;
        }
    }
    return store_resume_audio(mode) ? rc : FX_MODE;
}

static __attribute__((noinline,minsize)) unsigned llp_large_request(const uint8_t *p,unsigned n)
{
    int put=p[0]==STORAGE_LLP_PUT;
    if (n!=(put ? 12 : 7) || fx_u16(p+5)!=fx_upload.size ||
        !LLP_UPLOAD_SIZE(fx_upload.size) || fx_upload.received!=fx_upload.size ||
        fx_upload.slot || fx_upload.parallel) return FX_ORDER;
    LlpPreset preset;
    unsigned rc=llp_decode(fx_transfer,fx_upload.size,&preset);
    return rc || !put ? rc : llp_import(p[7],fx_u32(p+8),&preset);
}

// Reply payload always fits the existing 144-byte MIDI reply buffer.
static __attribute__((noinline,minsize)) unsigned llp_exchange(const uint8_t *p, unsigned n, uint8_t *out, unsigned *size)
{
    if (n<7 || !fx_u32(p+1)) return FX_FORMAT;
    unsigned slot=fx_u16(p+5);
    if (p[0]==LLP_PUT) {
        LlpPreset preset;
        if (n<11 || n>11+LLP3_FILE_BYTES) return FX_FORMAT;
        unsigned rc=llp_decode(p+11,n-11,&preset);
        return rc ? rc : llp_import(slot,fx_u32(p+7),&preset);
    }
    if (!llp_ready) return FX_IO;
    if (p[0]==LLP_INFO && n==7) {
        memcpy(out,&llp_generation,4);
        out[4]=LLP_SLOTS;
        for (unsigned g=0;g<LLP_GROUPS;++g) out[5+g]=llp_groups[g].used;
        out[5+LLP_GROUPS]=llp_active<0 ? 255 : (unsigned)llp_active;
        out[6+LLP_GROUPS]=llp_edit.scene;
        *size=7+LLP_GROUPS;
        return FX_OK;
    }
    int extended=n==14 && p[13]==1;
    if ((p[0]!=LLP_READ && p[0]!=STORAGE_PRESET) || (n!=13 && !extended) || slot>=LLP_SLOTS || !llp_exists(slot) ||
        fx_u32(p+7)!=llp_generation) return FX_ORDER;
    unsigned offset=fx_u16(p+11);
    if (offset>=LLP_FILE_MAX) return FX_BOUNDS;
    if (llp_cached != LLP_CACHE_KEY(slot)) {
        // A cache miss is a read, like bank_read_record. Leave the two
        // silent banks running and revalidate them before restoring gain.
        if (!store_supported) return FX_IO;
        if (resume_mode>=0) return FX_RESUME_FAILED;
        int mode=library_park();
        if (mode==-2) return FX_AUDIO_BUSY;
        unsigned rc=library_resume(mode,llp_cache(slot));
        if (rc) return rc;
    }
    LlpPreset preset=LLP_VALUE(slot);
    if (!extended) preset.color_hi=0;
    if (p[0]==STORAGE_PRESET) preset.scene=llp_scene_pending && (int)slot==llp_active ? llp_edit.scene : llp_last_scene(slot);
    unsigned file_size=llp_file_bytes(&preset,p[0]==STORAGE_PRESET);
    if (offset>=file_size) return FX_BOUNDS;
    uint8_t file[LLP_FILE_MAX];
    llp_encode(file,file_size,&preset);
    *size=file_size-offset < LLP_CHUNK ? file_size-offset : LLP_CHUNK;
    memcpy(out,file+offset,*size);
    return FX_OK;
}
