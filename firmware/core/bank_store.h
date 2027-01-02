// SPDX-License-Identifier: GPL-3.0-only
// One shared spare. The directory declares membership, the highest sealed
// generation for each (UID, group) declares its physical location.
#include "bank_journal.h"
enum { BANK_MAGIC=0x374b4e42, BANK_PAGES=14, BANK_ROWS=3, BANK_RECORD=1+sizeof(LlpPreset), BANK_ROTATION=64 };
typedef struct {
    uint32_t magic, uid, generation;
    uint8_t group, count, selected, changed;
    struct { uint8_t slot, length[2], crc[4], appearance; } item[BANK_ROWS];
    char names[BANK_ROWS][16];
    uint32_t prefix_crc;
    uint32_t crc;
} BankHeader;
_Static_assert(sizeof(BankHeader)==96 && sizeof(BankHeader)+BANK_ROWS*sizeof(LlpPreset)==STORE_PAYLOAD,"BNK7");
static uint8_t bank_pages[BANK_COUNT][BANK_PAGES], bank_counts[BANK_COUNT], bank_pos[40], bank_spare;
// Mount already checks these bits for duplicates. Keep them to reject a
// cross-bank PC before asking to discard edits or parking the audio engine.
static uint8_t bank_present[BANK_COUNT][5];
static unsigned bank_tick(const BankHeader *h) { return h->generation; }
static void bank_set_tick(BankHeader *h,unsigned n) { h->generation=n; }
static unsigned bank_header(unsigned s,BankHeader *h)
{
    uint8_t first[256];
    if (store_read(store_addr(s),first,sizeof first)) return FX_IO;
    memcpy(h,first,sizeof *h);
    if (h->magic!=BANK_MAGIC || h->prefix_crc!=fx_crc32(first+sizeof *h,sizeof first-sizeof *h) || h->crc!=bank_crc(h,sizeof *h) || !h->uid || h->group>=BANK_PAGES ||
        !bank_tick(h) || h->changed>40 || h->selected>40 ||
        !h->count || h->count>BANK_ROWS) return FX_DAMAGED;
    for (unsigned i=0;i<h->count;++i)
        if (h->item[i].slot>=40 || fx_u16(h->item[i].length)!=sizeof(LlpPreset)) return FX_DAMAGED;
    return FX_OK;
}

static unsigned bank_record(unsigned page,const BankHeader *h,unsigned i,LlpPreset *p)
{
    if (i>=h->count) return FX_DAMAGED;
    if (store_read(store_addr(page)+sizeof *h+i*sizeof *p,p,sizeof *p)) return FX_IO;
    if (fx_crc32((const uint8_t *)p,sizeof *p)!=fx_u32(h->item[i].crc) || p->color_hi || !llp_valid(p))
        return FX_DAMAGED;
    p->color_hi=(h->item[i].appearance>>5)&1;
    return FX_OK;
}

static void bank_describe(BankHeader *h,unsigned i,unsigned slot,const LlpPreset *p,unsigned color)
{
    uint16_t len=sizeof *p;
    uint32_t crc=fx_crc32((const uint8_t *)p,len);
    h->item[i].slot=slot;
    memcpy(h->item[i].length,&len,2);
    memcpy(h->item[i].crc,&crc,4);
    h->item[i].appearance=p->scene|(color<<2);
    for (unsigned j=0;j<FX_SLOTS;++j) h->names[i][j]=p->slot[j].name_char;
}

static void bank_show(const BankHeader *h,unsigned i)
{
    unsigned slot=h->item[i].slot,j=slot%8;
    LlpGroup *g=llp_groups+slot/8;
    g->used|=1u<<j;
    g->color[j]=(h->item[i].appearance>>2)&15;
    BankCursor *c=journal.cursor+bank_active;
    g->scene[j]=c->uid==h->uid && (c->valid[slot/8]&(1u<<j)) ?
        (c->scenes[slot/4]>>(2*(slot%4)))&3 : h->item[i].appearance&3;
    memcpy(g->name[j],h->names[i],16);
    bank_pos[slot]=h->group*BANK_ROWS+i;
}

static unsigned bank_focus(unsigned b)
{
    llp_ready=0;
    llp_cached=-1;
    bank_active=b;
    memset(llp_groups,0,sizeof llp_groups);
    const BankCursor *c=journal.cursor+b;
    llp_selected=c->uid==library.bank[b].uid ? c->selected : LLP_SLOTS;
    for (unsigned g=0;g<BANK_PAGES;++g) {
        unsigned s=bank_pages[b][g];
        if (!s) continue;
        BankHeader h;
        unsigned rc=bank_header(s,&h);
        if (rc || h.uid!=library.bank[b].uid || h.group!=g) return FX_DAMAGED;
        for (unsigned i=0;i<h.count;++i) {
            if (llp_exists(h.item[i].slot)) return FX_DAMAGED;
            bank_show(&h,i);
        }
    }
    if (!llp_exists(llp_selected)) {
        for (llp_selected=0;llp_selected<40 && !llp_exists(llp_selected);++llp_selected) {}
    }
    llp_ready=1;
    return FX_OK;
}

static unsigned llp_mount(void)
{
    bank_invalidate();
    unsigned ticks[BANK_COUNT][LLP_SLOTS+1];
    if ((!store_ready && store_mount()) || journal_mount(ticks)) return FX_IO;
    memset(bank_pages,0,sizeof bank_pages);
    memset(bank_counts,0,sizeof bank_counts);
    bank_spare=0;
    llp_generation=journal.tick>library.watermark ? journal.tick : library.watermark;
    for (unsigned s=2;s<STORE_SECTORS;++s) {
        if (library.owner[s]!=STORE_PRESET_BANK) continue;
        BankHeader h;
        unsigned rc=bank_header(s,&h);
        if (rc==FX_IO) return rc;
        int b=rc ? -1 : bank_index(h.uid);
        unsigned spare=s;
        if (b>=0 && (bank_mask(&library.bank[b])&(1u<<h.group))) {
            uint8_t *page=bank_pages[b]+h.group;
            if (!*page) { *page=s; continue; }
            BankHeader prev;
            if (bank_header(*page,&prev) || bank_tick(&h)==bank_tick(&prev)) return FX_DAMAGED;
            if (bank_tick(&h)>bank_tick(&prev)) { spare=*page; *page=s; }
        }
        if (bank_spare) return FX_DAMAGED;
        bank_spare=spare;
    }
    if (!bank_spare) return FX_DAMAGED;

    for (unsigned b=0;b<BANK_COUNT;++b) {
        uint8_t *seen=bank_present[b];
        memset(seen,0,5);
        for (unsigned g=0;g<BANK_PAGES;++g) {
            if (!(bank_mask(&library.bank[b])&(1u<<g))) continue;
            unsigned s=bank_pages[b][g];
            BankHeader h;
            if (!s || bank_header(s,&h)) return FX_DAMAGED;
            bank_counts[b]+=h.count;
            unsigned t=bank_tick(&h);
            if (t>llp_generation) llp_generation=t;
            for (unsigned i=0;i<h.count;++i) {
                unsigned k=h.item[i].slot;
                if (seen[k/8]&(1u<<(k%8))) return FX_DAMAGED;
                seen[k/8]|=1u<<(k%8);
                if (t>ticks[b][k]) journal.cursor[b].valid[k/8]&=~(1u<<(k%8));
            }
            if (h.changed<40 && t>ticks[b][LLP_SLOTS]) {
                ticks[b][LLP_SLOTS]=t;
                journal.cursor[b].uid=h.uid;
                journal.cursor[b].selected=h.selected;
                if (t>journal.tick) {
                    bank_active=b;
                    journal.active=h.uid;
                    journal.tick=t;
                }
            }
        }
    }
    unsigned rc=bank_focus(bank_active);
    if (!rc) journal_good=1;
    return rc;
}

static unsigned llp_cache(unsigned slot)
{
    if (slot>=40) return FX_BOUNDS;
    if (!llp_ready && llp_mount()) return FX_IO;
    if (llp_cached==(int)slot) return FX_OK;
    llp_cached=-1;
    if (!llp_exists(slot)) { memset(&llp_bank,0,sizeof llp_bank); return FX_OK; }
    unsigned g=bank_pos[slot]/BANK_ROWS,i=bank_pos[slot]%BANK_ROWS,s=bank_pages[bank_active][g];
    BankHeader h;
    if (bank_header(s,&h) || h.group!=g || h.uid!=library.bank[bank_active].uid ||
        i>=h.count || h.item[i].slot!=slot) return FX_DAMAGED;
    unsigned rc=bank_record(s,&h,i,&llp_bank);
    if (!rc) { llp_bank.scene=llp_last_scene(slot); llp_cached=slot; }
    return rc;
}

static unsigned bank_free(unsigned start)
{
    for (unsigned i=0;i<STORE_SECTORS-2;++i) {
        unsigned s=2+(i+start)%(STORE_SECTORS-2);
        if (!library.owner[s]) return s;
    }
    return 0;
}

static __attribute__((noinline)) unsigned bank_membership(unsigned b,unsigned g,unsigned add,unsigned drop)
{
    StoreDirectory next=library;
    if (add) next.owner[add]=STORE_PRESET_BANK;
    if (drop) next.owner[drop]=0;
    unsigned mask=bank_mask(next.bank+b);
    bank_set_mask(next.bank+b,add ? mask|(1u<<g) : mask&~(1u<<g));
    next.watermark=llp_generation+1;
    ++next.revision;
    return store_commit(&next);
}

// Stream into one 256-byte programming buffer. Keep the first 160 bytes
// aside to publish with the header. Each NOR page is programmed at most once.
static __attribute__((noinline)) unsigned bank_program(unsigned dst,unsigned src,
    BankHeader *h,unsigned change,const LlpPreset *replacement,unsigned omit)
{
    uint8_t page[256],head[256];
    BankHeader before=*h;
    unsigned n=0,base=store_addr(dst),offset=sizeof *h;
    if (store_recycle(base)) return FX_IO;
    for (unsigned i=0;i<before.count+(replacement && change==before.count);++i) {
        if (i==omit) continue;
        LlpPreset data;
        unsigned slot=before.item[i].slot;
        if (!src && !replacement) {
            memcpy(&data,fx_transfer+BANK_RECORD*(h->group*BANK_ROWS+i)+1,sizeof data);
        } else if (i!=change) {
            if (bank_record(src,&before,i,&data)) return FX_DAMAGED;
            data.scene=llp_last_scene(slot);
        } else data=*replacement;
        unsigned color=preset_color(&data);
        data.color_hi=0;
        const LlpPreset *p=&data;
        bank_describe(h,n++,slot,p,color);
        for (unsigned k=0;k<sizeof *p;) {
            unsigned len=256-(offset%256);
            if (len>sizeof *p-k) len=sizeof *p-k;
            memcpy((offset<256 ? head : page)+offset%256,(const uint8_t *)p+k,len);
            offset+=len;
            k+=len;
            if (!(offset%256) && offset>256) {
                if (store_program(base+offset-256,page,256) || store_verify(base+offset-256,page,256)) return FX_IO;
            }
        }
    }
    if (offset%256) {
        unsigned addr=base+(offset&~255u);
        if (store_program(addr,page,offset%256) || store_verify(addr,page,offset%256)) return FX_IO;
    }
    h->count=n;
    h->prefix_crc=fx_crc32(head+sizeof *h,sizeof head-sizeof *h);
    h->crc=bank_crc(h,sizeof *h);
    memcpy(head,h,sizeof *h);
    if (store_program(base,head,256) || store_verify(base,head,256)) return FX_IO;
    return FX_OK;
}

static unsigned bank_replace(unsigned slot,const LlpPreset *p,unsigned selected)
{
    if (!llp_ready || !store_ready || slot>=40 || llp_generation>=UINT32_MAX-1 ||
        (p && !llp_valid(p))) return FX_ORDER;
    unsigned b=bank_active,g=BANK_PAGES,i=BANK_ROWS;
    int exists=llp_exists(slot)!=0;
    BankHeader h={0};
    if (exists) { g=bank_pos[slot]/BANK_ROWS; i=bank_pos[slot]%BANK_ROWS; }
    else if (!p) return FX_ORDER;
    else {
        for (unsigned k=0;k<BANK_PAGES;++k) {
            unsigned s=bank_pages[b][k];
            if (!s) { if (g==BANK_PAGES) g=k; continue; }
            if (bank_header(s,&h)) return FX_IO;
            if (h.count<BANK_ROWS) { g=k; break; }
        }
    }
    if (g==BANK_PAGES) return FX_FULL;
    unsigned src=bank_pages[b][g],dst=bank_spare;
    if (src) {
        if (bank_header(src,&h) || h.uid!=library.bank[b].uid || h.group!=g) return FX_DAMAGED;
        if (!p && h.count==1) {
            unsigned rc=bank_membership(b,g,0,src);
            if (rc) return rc;
            bank_pages[b][g]=0;
            --bank_counts[b];
            bank_present[b][slot/8]&=~(1u<<(slot%8));
            ++llp_generation;
            return bank_focus(b);
        }
    } else {
        dst=bank_free(0);
        if (!dst) return FX_FULL;
        h=(BankHeader){.magic=BANK_MAGIC,.uid=library.bank[b].uid,.group=g};
    }
    // Rotate the hot pair occasionally, without charging a directory
    // transaction to each save. At full capacity always use the spare.
    if (src && (llp_generation+1)%BANK_ROTATION==0 && library.revision<STORE_REV_MAX) {
        unsigned fresh=bank_free(llp_generation/BANK_ROTATION);
        if (fresh) dst=fresh;
    }
    if (!exists) i=h.count;
    h.item[i].slot=slot;
    h.selected=selected;
    h.changed=slot;
    bank_set_tick(&h,llp_generation+1);
    unsigned rc=bank_program(dst,src,&h,p ? i : BANK_ROWS,p,p ? BANK_ROWS : i);
    if (rc) { llp_ready=0; return rc; }
    if (dst!=bank_spare) {
        rc=bank_membership(b,g,dst,src);
        if (rc) { llp_ready=0; return rc; }
    } else bank_spare=src;
    bank_pages[b][g]=dst;
    bank_counts[b]+=!exists-!p;
    if (p) bank_present[b][slot/8]|=1u<<(slot%8);
    else bank_present[b][slot/8]&=~(1u<<(slot%8));
    ++llp_generation;
    journal.cursor[b].valid[slot/8]&=~(1u<<(slot%8));
    journal.cursor[b].uid=h.uid;
    journal.cursor[b].selected=llp_selected=selected;
    journal.active=h.uid;
    journal.tick=llp_generation;
    if (!p) return bank_focus(b);
    bank_show(&h,i);
    llp_bank=*p;
    llp_cached=slot;
    return FX_OK;
}

static unsigned llp_write_cursor(unsigned slot,unsigned scene,const LlpPreset *p,int force)
{
    if (!llp_ready || scene>=4 || slot>=40) return FX_ORDER;
    if (p) return bank_replace(slot,p,slot);
    if (!llp_exists(slot)) return FX_ORDER;
    if (!force && journal.active==library.bank[bank_active].uid &&
        llp_selected==slot && llp_last_scene(slot)==scene) return FX_OK;
    return bank_select(slot,scene);
}
static unsigned llp_write(unsigned slot,unsigned scene,const LlpPreset *p)
{
    return llp_write_cursor(slot,scene,p,0);
}
