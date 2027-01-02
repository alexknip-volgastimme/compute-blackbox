// SPDX-License-Identifier: GPL-3.0-only
// A1/A2. Publish the new snapshot after copying the working sound, never
// erase the selected side. 64 cursor deltas and two independent work rows.
enum { J_MAGIC=0x364c4e4a, LLP_WORK_MAGIC=0x37574c4c, J_ROWS=64, WORK_ROWS=2, WORK_STRIDE=1280 };
typedef struct {
    uint32_t magic, sequence, bank, uid;
    uint8_t origin, dirty, reserved[2];
    LlpPreset preset;
    uint32_t crc;
} LlpWorking;
typedef struct {
    uint32_t uid;
    uint8_t selected, scenes[10], valid[5];
} BankCursor;
typedef struct {
    uint32_t magic, serial, tick, active;
    BankCursor cursor[BANK_COUNT];
    uint32_t crc;
} BankSnapshot;
typedef struct {
    uint32_t tick, uid, position, crc;
} BankDelta;
_Static_assert(sizeof(BankSnapshot)<=256 && sizeof(LlpWorking)<=WORK_STRIDE &&
    256+J_ROWS*sizeof(BankDelta)+WORK_ROWS*WORK_STRIDE==STORE_PAYLOAD,"work journal");
static BankSnapshot journal;
static uint8_t journal_side, journal_row, work_row, bank_active;
static unsigned work_sequence;
static int journal_good;

static void bank_invalidate(void)
{
    llp_ready=journal_good=0;
    llp_cached=-1;
}

static int bank_index(unsigned uid)
{
    if (uid) for (unsigned i=0;i<BANK_COUNT;++i) if (library.bank[i].uid==uid) return i;
    return -1;
}

static unsigned bank_crc(const void *p,unsigned bytes) { return fx_crc32(p,bytes-4); }

static void journal_select(unsigned i,unsigned slot,unsigned scene,unsigned tick)
{
    BankCursor *c=journal.cursor+i;
    if (c->uid!=library.bank[i].uid) *c=(BankCursor){.uid=library.bank[i].uid};
    c->selected=slot;
    if (slot<40) {
        unsigned shift=(slot%4)*2;
        c->scenes[slot/4]=(c->scenes[slot/4]&~(3u<<shift)) | (scene<<shift);
        c->valid[slot/8]|=1u<<(slot%8);
    }
    journal.active=c->uid;
    journal.tick=tick;
}
static unsigned journal_base(void) { return LLP_WORK_LO+journal_side*M6_SECTOR; }
static unsigned work_address(unsigned row) { return journal_base()+256+J_ROWS*sizeof(BankDelta)+row*WORK_STRIDE; }
static int journal_put(unsigned addr,const void *data,unsigned n)
{
    uint8_t check[64];
    if (llp_program(addr,data,n)) return FX_IO;
    for (unsigned i=0;i<n;i+=sizeof check) {
        unsigned k=n-i<sizeof check ? n-i : sizeof check;
        if (llp_read(addr+i,check,k) || memcmp(check,(const uint8_t *)data+i,k)) return FX_IO;
    }
    return FX_OK;
}
static void llp_work_reset(void) { journal_good=0; }

static unsigned llp_work_mount(LlpWorking *latest)
{
    latest->magic=0;
    work_sequence=work_row=0;
    if (!journal.serial) return FX_OK;
    for (unsigned i=0;i<WORK_ROWS;++i) {
        LlpWorking w;
        if (llp_read(work_address(i),&w,sizeof w)) return FX_IO;
        if (w.magic!=UINT32_MAX || w.crc!=UINT32_MAX) work_row=i+1;
        if (w.magic!=LLP_WORK_MAGIC || w.crc!=bank_crc(&w,sizeof w) ||
            w.origin>LLP_SLOTS || w.dirty>1 || w.preset.color_hi || !llp_valid(&w.preset) || w.sequence<=work_sequence) continue;
        work_sequence=w.sequence;
        if (w.uid==library.bank[bank_active].uid) {
            w.preset.color_hi=w.reserved[0]&1;
            w.reserved[0]=0;
            *latest=w;
        } else latest->magic=0;
    }
    return FX_OK;
}

// One timestamp per scene selection, plus the latest cursor of each bank.
// A selection in another bank must not hide a save made before that selection.
static unsigned journal_mount(unsigned ticks[BANK_COUNT][LLP_SLOTS+1])
{
    journal_good=0;
    journal=(BankSnapshot){.magic=J_MAGIC,.active=1,.tick=1};
    journal_row=journal_side=0;
    for (unsigned i=0;i<2;++i) {
        BankSnapshot snap;
        if (llp_read(LLP_WORK_LO+i*M6_SECTOR,&snap,sizeof snap)) return FX_IO;
        if (snap.magic!=J_MAGIC || !snap.serial || snap.crc!=bank_crc(&snap,sizeof snap)) continue;
        if (snap.serial==journal.serial) return FX_DAMAGED;
        if (snap.serial>journal.serial) { journal=snap; journal_side=i; }
    }
    for (unsigned i=0;i<BANK_COUNT;++i)
        for (unsigned k=0;k<=LLP_SLOTS;++k) ticks[i][k]=journal.tick;
    if (journal.serial) for (unsigned i=0;i<J_ROWS;++i) {
        BankDelta d;
        if (llp_read(journal_base()+256+i*16,&d,sizeof d)) return FX_IO;
        if (d.tick==UINT32_MAX && d.uid==UINT32_MAX && d.position==UINT32_MAX && d.crc==UINT32_MAX) continue;
        journal_row=i+1;
        if (d.crc!=bank_crc(&d,sizeof d) || d.tick<=journal.tick || d.position>160) continue;
        int b=bank_index(d.uid);
        if (b>=0) {
            journal_select(b,d.position/4,d.position%4,d.tick);
            ticks[b][LLP_SLOTS]=d.tick;
            ticks[b][d.position/4]=d.tick;
        }
        else journal.tick=d.tick;
    }
    if (journal.tick<library.reset_tick) {
        // A reset may have committed just before losing power. Old cursors
        // and work belong to the previous contents, including DEFAULT.
        journal=(BankSnapshot){.magic=J_MAGIC,.active=1,.tick=library.reset_tick,.serial=journal.serial};
        journal_row=J_ROWS;
    }
    int b=bank_index(journal.active);
    bank_active=b<0 ? 0 : b;
    LlpWorking w;
    if (llp_work_mount(&w)) return FX_IO;
    return FX_OK;
}

static unsigned journal_rotate(const LlpWorking *w)
{
    if (!journal_good || journal.serial==UINT32_MAX) return FX_IO;
    journal_good=0;
    journal_side^=1;
    ++journal.serial;
    journal.crc=bank_crc(&journal,sizeof journal);
    if (llp_erase(journal_base()) || (w && journal_put(work_address(0),w,sizeof *w)) ||
        journal_put(journal_base(),&journal,sizeof journal)) return FX_IO;
    work_row=!!w;
    journal_row=0;
    journal_good=1;
    return FX_OK;
}

static unsigned llp_work_write(LlpWorking *w)
{
    if (!store_ready || !llp_ready || !journal_good || !llp_valid(&w->preset) || work_sequence==UINT32_MAX) return FX_IO;
    w->magic=LLP_WORK_MAGIC;
    w->uid=library.bank[bank_active].uid;
    w->sequence=++work_sequence;
    w->reserved[0]=w->preset.color_hi;
    w->preset.color_hi=0;
    w->crc=bank_crc(w,sizeof *w);
    unsigned rc;
    if (!journal.serial || work_row==WORK_ROWS) rc=journal_rotate(w);
    else {
        rc=journal_put(work_address(work_row++),w,sizeof *w);
        if (rc) journal_good=0;
    }
    w->preset.color_hi=w->reserved[0];
    w->reserved[0]=0;
    return rc;
}

static unsigned bank_select(unsigned slot,unsigned scene)
{
    if (!store_ready || !llp_ready || !journal_good || llp_generation>=UINT32_MAX-1) return FX_IO;
    BankDelta d={llp_generation+1,library.bank[bank_active].uid,slot*4+scene,0};
    d.crc=bank_crc(&d,sizeof d);
    journal_select(bank_active,slot,scene,d.tick);
    // A changed cursor invalidates work bound to the previous selection.
    unsigned rc=(!journal.serial || journal_row==J_ROWS) ? journal_rotate(NULL) :
        journal_put(journal_base()+256+16*journal_row++,&d,sizeof d);
    if (rc) { journal_good=llp_ready=0; return rc; }
    llp_generation=d.tick;
    llp_selected=slot;
    if (slot<40) {
        llp_groups[slot/8].scene[slot%8]=scene;
        if (llp_cached==(int)slot) llp_bank.scene=scene;
    }
    return FX_OK;
}
