// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. UI enters this path once on confirmation, never on scroll.
static __attribute__((noinline,minsize)) unsigned bank_recall(unsigned b,unsigned requested)
{
    if (!llp_ready || !store_ready || b>=BANK_COUNT || !library.bank[b].uid) return FX_ORDER;
    live_target=0;
    if (b==bank_active) return FX_OK;
    unsigned old=bank_active;
    int mode=park_preset_audio();
    if (mode==-2) return FX_AUDIO_BUSY;
    unsigned rc=llp_flush_scene();
    if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
    unsigned previous=llp_selected;
    unsigned scene=llp_exists(previous) ? llp_last_scene(previous) : 0;
    rc=bank_focus(b);
    unsigned target=requested<LLP_SLOTS ? requested : llp_selected;
    if (!rc && target<LLP_SLOTS && !llp_exists(target)) rc=FX_ORDER;
    if (!rc && target<40) rc=llp_cache(target);
    if (!rc && target==40) rc=bank_select(40,0);
    if (!rc) {
        LlpPreset p;
        if (target<40) p=llp_bank;
        else llp_empty_defaults(&p);
        rc=llp_recall(target<40 ? (int)target : LLP_TEMP,&p,mode,target<40,0);
        if (!rc) {
            work_known=0;
            panel_dirty=1;
            return FX_OK;
        }
        mode=park_preset_audio();
        if (mode==-2) return FX_AUDIO_BUSY;
    }
    if (bank_focus(old) || (journal.active!=library.bank[old].uid && bank_select(previous,scene))) rc=FX_IO;
    return store_resume_audio(mode) ? rc : FX_MODE;
}

static unsigned bank_switch(unsigned b) { return bank_recall(b,LLP_SLOTS); }

enum { ED_BANK=67, ED_BANK_IMPORT=68, BANK_LIST=0, BANK_CREATE, BANK_RENAME,
       BANK_DELETE, BANK_SWITCH, BANK_REMOVE, BANK_READ, BANK_IMPORT, BANK_CURSOR };
static unsigned bank_page_count(unsigned mask)
{
    unsigned count=0;
    while (mask) { count+=mask&1; mask>>=1; }
    return count;
}

// Import rows are a logical position followed by the normalized 1248-byte
// preset. Complete validation before any erase. Free pages remain invisible
// until a single new directory seals the whole UID.
static __attribute__((noinline,minsize)) unsigned bank_edit(unsigned action,unsigned b,
    const uint8_t *name,unsigned len,unsigned rows)
{
    StoreDirectory next=library;
    BankInfo *info=next.bank+b;
    if (library.revision>=STORE_REV_MAX || llp_generation>=UINT32_MAX-1 || !b) return FX_ORDER;
    if (action==BANK_CREATE || action==BANK_IMPORT) {
        if (info->uid || next.next_uid==UINT32_MAX) return FX_ORDER;
        *info=(BankInfo){.uid=next.next_uid++,.version=BANK_FORMAT};
    } else if (!info->uid) return FX_ORDER;
    if (action==BANK_DELETE) {
        if (b==bank_active || len) return FX_ORDER;
        for (unsigned g=0;g<BANK_PAGES;++g) if (bank_pages[b][g]) next.owner[bank_pages[b][g]]=0;
        *info=(BankInfo){0};
    } else {
        if (!len || len>=sizeof info->name) return FX_FORMAT;
        memset(info->name,0,sizeof info->name);
        memcpy(info->name,name,len);
        info->length=len;
    }
    if (!store_valid(&next)) return FX_FORMAT;
    if (rows>40 || (rows+BANK_ROWS-1)/BANK_ROWS>store_free_sectors(&next)) return FX_FULL;
    uint8_t seen[40]={0};
    for (unsigned i=0;i<rows;++i) {
        const uint8_t *row=fx_transfer+BANK_RECORD*i;
        LlpPreset p;
        memcpy(&p,row+1,sizeof p);
        if (*row>=40 || seen[*row]++ || !llp_valid(&p)) return FX_FORMAT;
    }
    unsigned s=2;
    for (unsigned i=0;i<rows;i+=BANK_ROWS) {
        while (s<STORE_SECTORS && next.owner[s]) ++s;
        if (s==STORE_SECTORS) return FX_FULL;
        BankHeader h={.magic=BANK_MAGIC,.uid=info->uid,.group=i/BANK_ROWS,
            .count=rows-i>BANK_ROWS ? BANK_ROWS : rows-i,.changed=40,.selected=40};
        bank_set_tick(&h,llp_generation+1);
        for (unsigned j=0;j<h.count;++j) h.item[j].slot=fx_transfer[BANK_RECORD*(i+j)];
        unsigned rc=bank_program(s,0,&h,BANK_ROWS,NULL,BANK_ROWS);
        if (rc) return rc;
        bank_set_mask(info,bank_mask(info)|(1u<<h.group));
        next.owner[s]=STORE_PRESET_BANK;
    }
    next.watermark=llp_generation+1;
    ++next.revision;
    unsigned rc=store_commit(&next);
    if (!rc) rc=llp_mount();
    if (!rc) { preset_changed(); panel_dirty=1; }
    return rc;
}

// Only the explicit USB restore/clean command can replace an incompatible
// directory. Never format on a failed boot or as a side effect of a read.
static __attribute__((noinline)) unsigned bank_initialize(void)
{
    if (store_ready && llp_ready) return FX_ORDER;
    StoreDirectory fresh;
    // Keep an intact copy even if the previous update lost USB mid-seal.
    int valid=-1;
    for (unsigned i=0;i<2;++i) {
        if (store_read(store_addr(i),&fresh,sizeof fresh)) return FX_IO;
        if (fresh.magic==STORE_MAGIC && fresh.inverse==~fresh.revision &&
            fresh.schema==LIB6_SCHEMA && fresh.checksum==store_checksum(&fresh)) valid=i;
    }
    if (valid<0) return FX_DAMAGED;
    // Reuse the scan buffer. Avoid a directory-sized constant in XIP.
    memset(&fresh,0,sizeof fresh);
    fresh.schema=LIB6_SCHEMA;
    fresh.revision=1;
    fresh.next_uid=2;
    fresh.bank[0]=(BankInfo){.uid=1,.length=7,.version=BANK_FORMAT,.name="DEFAULT"};
    fresh.owner[STORE_SECTORS-1]=STORE_PRESET_BANK;
    bank_invalidate();
    if (store_recycle(store_addr(STORE_SECTORS-1)) || llp_erase(LLP_WORK_LO) || llp_erase(LLP_WORK_LO+M6_SECTOR)) return FX_IO;
    // Keep at least one CRC-valid directory for UFS7/8 throughout a retry.
    directory_bank=valid;
    library.revision=0;
    store_ready=1;
    unsigned rc=store_commit(&fresh);
    if (rc) return rc;
    ++fresh.revision;
    if ((rc=store_commit(&fresh)) || (rc=store_mount())) return rc;
    return llp_mount();
}

// Explicit reset. Unpublish all owned preset pages in one transaction.
// Keep the shared spare, UID high-water mark and every object owner.
static __attribute__((noinline)) unsigned bank_reset(void)
{
    if (!llp_ready || !store_ready || !bank_spare ||
        library.revision>=STORE_REV_MAX || llp_generation>=UINT32_MAX-1) return FX_ORDER;
    StoreDirectory next=library;
    memset(next.bank+1,0,sizeof next.bank-sizeof *next.bank);
    bank_set_mask(&next.bank[0],0);
    for (unsigned s=2;s<STORE_SECTORS;++s)
        if (next.owner[s]==STORE_PRESET_BANK && s!=bank_spare) next.owner[s]=0;
    next.reset_tick=next.watermark=llp_generation+1;
    ++next.revision;
    unsigned rc=store_commit(&next);
    if (rc) return rc;
    bank_active=0;
    memset(journal.cursor,0,sizeof journal.cursor);
    journal.tick=next.watermark;
    journal.active=1;
    if (journal_rotate(NULL)) return FX_IO;
    return llp_mount();
}

static unsigned bank_read_record(unsigned b,unsigned index,unsigned *slot)
{
    for (unsigned g=0;g<BANK_PAGES;++g) {
        unsigned page=bank_pages[b][g];
        if (!page) continue;
        BankHeader h;
        if (bank_header(page,&h) || h.uid!=library.bank[b].uid || h.group!=g) return FX_DAMAGED;
        if (index>=h.count) { index-=h.count; continue; }
        unsigned rc=bank_record(page,&h,index,&llp_bank);
        if (rc) return rc;
        *slot=h.item[index].slot;
        const BankCursor *c=journal.cursor+b;
        if (c->uid==h.uid && (c->valid[*slot/8]&(1u<<(*slot%8))))
            llp_bank.scene=(c->scenes[*slot/4]>>(2*(*slot%4)))&3;
        return FX_OK;
    }
    return FX_DAMAGED;
}

static __attribute__((noinline,minsize)) unsigned bank_exchange(const uint8_t *p,unsigned n,uint8_t *out,unsigned *size)
{
    if (n<9 || !fx_u32(p+1) || !llp_ready || !store_ready) return FX_ORDER;
    unsigned action=p[7],b=p[8],rev=editor_revision();
    if (b>=BANK_COUNT || (p[0]==ED_BANK_IMPORT)!=(action==BANK_IMPORT)) return FX_FORMAT;
    const BankInfo *info=library.bank+b;
    if (action==BANK_LIST && n==9) {
        memcpy(out,&rev,4);
        memcpy(out+4,&info->uid,4);
        out[8]=bank_active;
        out[9]=bank_counts[b];
        out[10]=bank_page_count(bank_mask(info));
        out[11]=store_free_sectors(&library);
        out[12]=sound_changed();
        out[13]=preset_change|128;
        out[14]=journal.cursor[b].uid==info->uid ? journal.cursor[b].selected : LLP_SLOTS;
        memcpy(out+15,info->name,info->length);
        *size=15+info->length;
        return FX_OK;
    }
    if (n<17 || rev!=fx_u32(p+9) || info->uid!=fx_u32(p+13)) return FX_ORDER;
    if (action==BANK_SWITCH && n==18) {
        if (sound_changed() && preset_change!=PRESET_AUTO_DISCARD && p[17]!=1) return FX_ORDER;
        return bank_switch(b);
    }
    if (action==BANK_READ && n==20) {
        // Reuse the one-record recall cache for the ten USB fragments.
        // Negative keys cannot alias a live slot. Recheck revision and UID
        // above on every fragment, including after a pedal-side recall.
        static uint32_t cached_rev;
        unsigned index=p[17],offset=fx_u16(p+18),off=offset&0x7fff,slot=0;
        // The high offset bit requests the full color in the record body.
        if (off>=BANK_RECORD || index>=bank_counts[b]) return FX_BOUNDS;
        int key=-2-(int)(b*LLP_SLOTS+index);
        if (!off || llp_cached!=key || cached_rev!=rev) {
            if (resume_mode>=0) return FX_RESUME_FAILED;
            int mode=library_park();
            if (mode==-2) return FX_AUDIO_BUSY;
            llp_cached=-1;
            unsigned rc=library_resume(mode,bank_read_record(b,index,&slot));
            if (rc) return rc;
            llp_cached=key;
            cached_rev=rev;
        }
        *size=BANK_RECORD-off>128 ? 128 : BANK_RECORD-off;
        unsigned color_hi=llp_bank.color_hi;
        if (!(offset&0x8000)) llp_bank.color_hi=0;
        if (!off) {out[0]=slot; memcpy(out+1,&llp_bank,*size-1);}
        else memcpy(out,(const uint8_t *)&llp_bank+off-1,*size);
        llp_bank.color_hi=color_hi;
        return FX_OK;
    }
    unsigned rows=0;
    if (action==BANK_IMPORT) {
        if (n<=21 || fx_upload.id!=fx_u32(p+1) || fx_upload.size!=fx_u16(p+5) ||
            fx_upload.received!=fx_upload.size || fx_upload.committed || fx_upload.slot || fx_upload.parallel ||
            fx_upload.size%BANK_RECORD || fx_crc32(fx_transfer,fx_upload.size)!=fx_u32(p+17)) return FX_ORDER;
        rows=fx_upload.size/BANK_RECORD;
        p+=4; n-=4;
    }
    int mode=llp_pause();
    if (mode==-2) return FX_AUDIO_BUSY;
    unsigned rc=FX_FORMAT;
    // Restore only. Set the journal and focus without staging any DSP.
    if (action==BANK_CURSOR && n==18 && info->uid && p[17]<=40 && llp_active<0 && !fx_live.enabled) {
        unsigned old=bank_active,slot=p[17];
        rc=bank_focus(b);
        if (!rc && slot<40 && !llp_exists(slot)) rc=FX_ORDER;
        if (!rc) rc=bank_select(slot,slot<40 ? llp_last_scene(slot) : 0);
        if (rc && journal_good) bank_focus(old);
        if (!rc) preset_changed();
    }
    else if (action==BANK_REMOVE && n==18 && b==bank_active && (int)p[17]!=llp_active) {
        rc=bank_replace(p[17],NULL,llp_selected);
        if (!rc) live_target=0;
    }
    else if (action==BANK_CREATE || action==BANK_RENAME || action==BANK_DELETE || action==BANK_IMPORT)
        rc=bank_edit(action,b,p+17,n-17,rows);
    if (!rc && action==BANK_IMPORT) fx_upload.committed=ED_BANK_IMPORT;
    return store_resume_audio(mode) ? rc : FX_MODE;
}
