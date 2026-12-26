// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. UI enters this path once on confirmation, never on scroll.
static __attribute__((noinline,minsize)) unsigned bank_switch(unsigned b)
{
    if (!llp_ready || !store_ready || b>=BANK_COUNT || !library.bank[b].uid) return FX_ORDER;
    if (b==bank_active) return FX_OK;
    unsigned old=bank_active;
    int mode=park_preset_audio();
    if (mode==-2) return FX_AUDIO_BUSY;
    unsigned rc=llp_flush_scene();
    if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
    unsigned previous=llp_selected;
    unsigned scene=llp_exists(previous) ? llp_last_scene(previous) : 0;
    rc=bank_focus(b);
    unsigned target=llp_selected;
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

enum { ED_BANK=67, ED_BANK_IMPORT=68, BANK_LIST=0, BANK_CREATE, BANK_RENAME,
       BANK_DELETE, BANK_SWITCH, BANK_REMOVE, BANK_READ, BANK_IMPORT };
static unsigned bank_page_count(unsigned mask)
{
    unsigned count=0;
    while (mask) { count+=mask&1; mask>>=1; }
    return count;
}

// Import rows are a logical position followed by the normalized 736-byte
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
        *info=(BankInfo){.uid=next.next_uid++,.version=1};
    } else if (!info->uid) return FX_ORDER;
    if (action==BANK_DELETE) {
        if (b==bank_active || len) return FX_ORDER;
        for (unsigned g=0;g<8;++g) if (bank_pages[b][g]) next.owner[bank_pages[b][g]]=0;
        *info=(BankInfo){0};
    } else {
        if (!len || len>=sizeof info->name) return FX_FORMAT;
        memset(info->name,0,sizeof info->name);
        memcpy(info->name,name,len);
        info->length=len;
    }
    if (!store_valid(&next)) return FX_FORMAT;
    if (rows>40 || (rows+4)/5>store_free_sectors(&next)) return FX_FULL;
    uint8_t seen[40]={0};
    for (unsigned i=0;i<rows;++i) {
        const uint8_t *row=fx_transfer+737*i;
        LlpPreset p;
        memcpy(&p,row+1,sizeof p);
        if (*row>=40 || seen[*row]++ || !llp_valid(&p)) return FX_FORMAT;
    }
    unsigned s=2;
    for (unsigned i=0;i<rows;i+=5) {
        while (s<STORE_SECTORS && next.owner[s]) ++s;
        if (s==STORE_SECTORS) return FX_FULL;
        BankHeader h={.magic=BANK_MAGIC,.version=1,.uid=info->uid,.group=i/5,
            .count=rows-i>5 ? 5 : rows-i,.changed=40,.selected=40};
        bank_set_tick(&h,llp_generation+1);
        for (unsigned j=0;j<h.count;++j) h.item[j].slot=fx_transfer[737*(i+j)];
        unsigned rc=bank_program(s,0,&h,5,NULL,5);
        if (rc) return rc;
        info->mask|=1u<<h.group;
        next.owner[s]=STORE_PRESET_BANK;
    }
    next.watermark=llp_generation+1;
    ++next.revision;
    unsigned rc=store_commit(&next);
    if (!rc) rc=llp_mount();
    if (!rc) { ++preset_epoch; panel_dirty=1; }
    return rc;
}

// Explicit reset. Unpublish all owned preset pages in one transaction.
// Keep the shared spare, UID high-water mark and every object owner.
static __attribute__((noinline)) unsigned bank_reset(void)
{
    if (!llp_ready || !store_ready || !bank_spare ||
        library.revision>=STORE_REV_MAX || llp_generation>=UINT32_MAX-1) return FX_ORDER;
    StoreDirectory next=library;
    memset(next.bank+1,0,sizeof next.bank-sizeof *next.bank);
    next.bank[0].mask=0;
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

static unsigned bank_read(unsigned b,unsigned index,unsigned off,uint8_t *out,unsigned *size)
{
    if (off>=737 || index>=bank_counts[b]) return FX_BOUNDS;
    for (unsigned g=0;g<8;++g) {
        unsigned page=bank_pages[b][g];
        if (!page) continue;
        BankHeader h;
        if (bank_header(page,&h) || h.uid!=library.bank[b].uid || h.group!=g) return FX_DAMAGED;
        if (index>=h.count) { index-=h.count; continue; }
        LlpPreset p;
        unsigned rc=bank_record(page,&h,index,&p);
        if (rc) return rc;
        unsigned slot=h.item[index].slot;
        const BankCursor *c=journal.cursor+b;
        if (c->uid==h.uid && (c->valid[slot/8]&(1u<<(slot%8))))
            p.scene=(c->scenes[slot/4]>>(2*(slot%4)))&3;
        *size=737-off>128 ? 128 : 737-off;
        if (!off) { out[0]=slot; memcpy(out+1,&p,*size-1); }
        else memcpy(out,(const uint8_t *)&p+off-1,*size);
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
        out[10]=bank_page_count(info->mask);
        out[11]=store_free_sectors(&library);
        out[12]=sound_changed();
        out[13]=preset_change;
        memcpy(out+14,info->name,info->length);
        *size=14+info->length;
        return FX_OK;
    }
    if (n<17 || rev!=fx_u32(p+9) || info->uid!=fx_u32(p+13)) return FX_ORDER;
    if (action==BANK_SWITCH && n==18) {
        if (sound_changed() && preset_change!=PRESET_AUTO_DISCARD && p[17]!=1) return FX_ORDER;
        return bank_switch(b);
    }
    unsigned rows=0;
    if (action==BANK_IMPORT) {
        if (n<=21 || fx_upload.id!=fx_u32(p+1) || fx_upload.size!=fx_u16(p+5) ||
            fx_upload.received!=fx_upload.size || fx_upload.committed || fx_upload.slot || fx_upload.parallel ||
            fx_upload.size%737 || fx_crc32(fx_transfer,fx_upload.size)!=fx_u32(p+17)) return FX_ORDER;
        rows=fx_upload.size/737;
        p+=4; n-=4;
    }
    int mode=llp_pause();
    if (mode==-2) return FX_AUDIO_BUSY;
    unsigned rc=FX_FORMAT;
    if (action==BANK_READ && n==20) rc=bank_read(b,p[17],fx_u16(p+18),out,size);
    else if (action==BANK_REMOVE && n==18 && b==bank_active && (int)p[17]!=llp_active)
        rc=bank_replace(p[17],NULL,llp_selected);
    else if (action==BANK_CREATE || action==BANK_RENAME || action==BANK_DELETE || action==BANK_IMPORT)
        rc=bank_edit(action,b,p+17,n-17,rows);
    if (!rc && action==BANK_IMPORT) fx_upload.committed=ED_BANK_IMPORT;
    return store_resume_audio(mode) ? rc : FX_MODE;
}
