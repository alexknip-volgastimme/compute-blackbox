// SPDX-License-Identifier: GPL-3.0-only
// Little-endian LLP1. Array index identifies an instance, including duplicate IDs.
enum { LLP_PER_GROUP = 8, LLP_GROUPS = 5, LLP_SLOTS = LLP_PER_GROUP * LLP_GROUPS, LLP_SCENES = 4, LLP_TEMP = -2, LLP1_MAGIC = 0x31504c4c, LLP_MAGIC = 0x32504c4c, LLP_CURSOR = 0x31525543, LLP_LONG_TAP_PREFS = 0x3150544c };
typedef struct {
    uint32_t id;
    uint16_t parameter[FX_LEGACY_PARAMS];
    uint8_t count, name_char, reserved[2]; // one preset-name character per slot, in LLP1 padding
} LlpInstance;
// used 1 = positional, 2/3 = stable bit 0..255/256..511.
typedef struct { uint8_t used, cc, slot, control; } LlpMapping;
static void llp_stable_mapping(LlpMapping *m,const uint8_t *d)
{
    m->used=2+(fx_bit(d)>>8);
    m->control=d[0];
}
#if COMPUTE_LIB6
#define LLP_SNAPSHOT_BYTES LLFX_SNAPSHOT64_BYTES
#else
#define LLP_SNAPSHOT_BYTES LLFX_SNAPSHOT32_BYTES
#endif
typedef struct {
    LlpMapping midi[8];
    LlpInstance slot[FX_SLOTS];
    uint16_t enabled[LLP_SCENES];
    // High bits were required to be zero. Legacy readers reject extended
    // routes via the mode byte. LLP size, CRC and extension strides stay fixed.
    uint8_t scene:2, route_mode:2, manual:1, vol_hi:1, route_reserved:2;
    uint8_t parallel:1, mix_code:7, latency:3, pre:5, limit;
    // All eight attack/release codes fit exactly in the existing fields.
    uint8_t gate_on, threshold, attack:3, mid:5, release:3, end:5;
    // LLP files and RAM keep the fourth color bit here. NOR records
    // store it in their metadata so older firmware can read the bodies.
    uint8_t channel:4, usb_extra:2, color_hi:1, long_tap_unmuted:1;
    uint8_t scene_cc, usb_flags, bpm;
    uint16_t scene_color[LLP_SCENES];
    uint8_t extra[FX_SLOTS][LLP_SNAPSHOT_BYTES-FX_CONTROL_BYTES];
    struct { uint16_t lo, hi; } range[8];
    uint8_t custom; // bit per mapping: explicit range, or toggle for bypass
    uint8_t pan_a, vol_b, pan_b; // LLP5, only when route_mode is nonzero
} LlpPreset;

#include "../hardware/panel_palette.h"
// The scene defaults retain the original COMPUTE colors.
enum { PANEL_AMBER=0xfe00, PANEL_ORANGE=0xfb20, PANEL_CYAN=0x47ff,
       PANEL_GREEN=0x8fe0, PANEL_PURPLE=0xc31f, PRESET_COLORS=16 };
static const uint16_t preset_palette[PRESET_COLORS]={
    0xffe0,0xfd20,0x07ff,0x7d5f,0x8fe0,0xc31f,0xf8b2,0xf9c7,
    0xffff,0xad97,0xb7f9,0x064c,0x04f3,0x435f,0xd63f,0xfc6e
};
static const char *const preset_colors[PRESET_COLORS]={
    "Yellow","Orange","Cyan","Sky Blue","Lime","Purple","Pink","Red",
    "White","Silver","Mint","Emerald","Teal","Royal Blue","Lavender","Coral"
};
enum { OC_OFF, OC_AUTO, OC_ON };
static unsigned preset_clock_mode(const LlpPreset *p) { return p->usb_flags >> 6; }
static void set_preset_clock_mode(LlpPreset *p,unsigned mode)
{
    p->usb_flags=(p->usb_flags & 63) | (mode<<6);
}
static unsigned preset_color(const LlpPreset *p) {return ((p->usb_flags>>3)&7) | (p->color_hi<<3);}
static void set_preset_color(LlpPreset *p,unsigned color)
{
    p->usb_flags=(p->usb_flags&~0x38u)|((color&7)<<3);
    p->color_hi=color>>3;
}
static const uint16_t default_scene_colors[]={PANEL_CYAN,PANEL_ORANGE,PANEL_GREEN,PANEL_PURPLE};
enum { LLP1_PRESET_BYTES=436, LLP1_BANK_BYTES=20+LLP_PER_GROUP*LLP1_PRESET_BYTES };
typedef struct {
    uint32_t magic, generation, used, selected;
    LlpPreset preset[LLP_PER_GROUP];
    uint32_t crc;
} LlpBank;
typedef struct { uint32_t magic, generation, slot_scene, crc; } LlpCursor;
enum { LLP2_PRESET_BYTES=444, LLP2_BANK_BYTES=20+LLP_PER_GROUP*LLP2_PRESET_BYTES,
       LLP_LOG=(LLP2_BANK_BYTES+15)&~15u, LLP3_MAGIC=0x33504c4c, LLP_EXT_TAG=0x335842,
       LLP3_PRESET_BYTES=572, LLP4_MAGIC=0x34504c4c, LLP_EXT4_TAG=0x345842, LLP4_PRESET_BYTES=700,
       LLP5_MAGIC=0x35504c4c, LLP_EXT5_TAG=0x355842, LLP5_PRESET_BYTES=736, LLP6_PRESET_BYTES=1248, LLP6_MAGIC=0x36504c4c };
static unsigned llp_extended(const LlpPreset *p)
{
    if (p->custom || p->route_mode) return 3;
    for (unsigned i=0;i<8;++i) if (p->midi[i].used) {
        if (p->midi[i].cc==p->scene_cc) return 3;
        for (unsigned j=0;j<i;++j)
            if (p->midi[j].used && p->midi[j].cc==p->midi[i].cc) return 3;
    }
    unsigned width=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned tag=p->slot[i].reserved[0];
        if (tag=='X' || tag=='Y') return 2;
        if (tag=='W' || tag=='Q') width=1;
    }
    return width;
}
static unsigned llp_extension(uint32_t magic)
{
    unsigned tag=magic&0xffffff;
    return tag==LLP_EXT_TAG || tag==LLP_EXT4_TAG || tag==LLP_EXT5_TAG ? magic>>24 : 0;
}
// Normalize the old per-slot extension strides when reading a preset.
static void llp_unpack(LlpPreset *p,const uint8_t *bytes,unsigned stride)
{
    memset(p,0,sizeof *p);
    if (stride>=LLP4_PRESET_BYTES) {
        memcpy(p,bytes,stride);
        return;
    }
    memcpy(p,bytes,stride==LLP1_PRESET_BYTES ? LLP1_PRESET_BYTES : LLP2_PRESET_BYTES);
    if (stride==LLP1_PRESET_BYTES)
        memcpy(p->scene_color,default_scene_colors,sizeof p->scene_color);
    if (stride==LLP3_PRESET_BYTES)
        for (unsigned i=0;i<FX_SLOTS;++i) memcpy(p->extra[i],bytes+LLP2_PRESET_BYTES+8*i,8);
}

static void llp_pack(uint8_t *bytes,const LlpPreset *p,unsigned stride)
{
    memcpy(bytes,p,stride>=LLP4_PRESET_BYTES ? stride : LLP2_PRESET_BYTES);
    if (stride==LLP3_PRESET_BYTES)
        for (unsigned i=0;i<FX_SLOTS;++i) memcpy(bytes+LLP2_PRESET_BYTES+8*i,p->extra[i],8);
}

static unsigned llp_ext_address(unsigned index) { return LLP_EXT_LO+(index-1)*M6_SECTOR; }
#if COMPUTE_LIB6
_Static_assert(sizeof(LlpPreset)==LLP6_PRESET_BYTES && __builtin_offsetof(LlpPreset,range)==1212 &&
               __builtin_offsetof(LlpPreset,extra)==444,"LLP6 layout");
#else
_Static_assert(LLP_EXT_HI<=0xa3000 && sizeof(LlpBank)-LLP2_BANK_BYTES<=STORE_PAYLOAD,
               "extended bank must fit the preset NOR area");
_Static_assert(sizeof(LlpPreset)==LLP5_PRESET_BYTES && sizeof(LlpInstance)==24 && __builtin_offsetof(LlpPreset,extra)==444 && __builtin_offsetof(LlpPreset,scene_color)==LLP1_PRESET_BYTES &&
               LLP_LOG+sizeof(LlpCursor)<=STORE_PAYLOAD,"LLP1 layout");
#endif
// Explicitly initialized on mount (NOLOAD on the board).
#if COMPUTE_LIB6
static LlpPreset llp_bank __attribute__((section(".noinit")));
#define LLP_VALUE(slot) llp_bank
#define LLP_CACHE_KEY(slot) ((int)(slot))
#else
#define LLP_VALUE(slot) llp_bank.preset[(slot)%LLP_PER_GROUP]
#define LLP_CACHE_KEY(slot) ((int)((slot)/LLP_PER_GROUP))
static LlpBank llp_bank __attribute__((section(".noinit")));
#endif
typedef struct {
    uint32_t generation;
    uint16_t offset;
    int8_t side;
    uint8_t extension;
    uint8_t used, scene[LLP_PER_GROUP], color[LLP_PER_GROUP];
    char name[LLP_PER_GROUP][FX_SLOTS+1];
} LlpGroup;
#if COMPUTE_LIB6
static LlpGroup llp_groups[LLP_GROUPS] __attribute__((section(".noinit")));
#else
static LlpGroup llp_groups[LLP_GROUPS] __attribute__((section(".fx_states")));
#endif
static int llp_cached = -1, llp_ready;
static unsigned llp_selected = LLP_SLOTS, llp_generation;
_Static_assert(LLP_HI - LLP_LO == 2*LLP_GROUPS*M6_SECTOR && LLP_HI <= 0xa3000,
               "preset sectors must fit below VM");

static unsigned llp_address(unsigned group, unsigned side)
{
    return LLP_LO + (2*group + side)*M6_SECTOR;
}

static int llp_exists(unsigned slot)
{
    return slot < LLP_SLOTS && (llp_groups[slot/LLP_PER_GROUP].used & (1u << (slot%LLP_PER_GROUP)));
}

static unsigned llp_last_scene(unsigned slot)
{
    return llp_groups[slot/LLP_PER_GROUP].scene[slot%LLP_PER_GROUP];
}
static int llp_read(unsigned addr, void *p, unsigned n);
static int llp_program(unsigned addr, const void *p, unsigned n);
static int llp_erase(unsigned addr);

static unsigned llp_crc(const void *p, unsigned n)
{
    return ota_crc16((const uint8_t *)p+4,n-8,0);
}

static __attribute__((noinline,minsize)) int llp_packed(const LlpInstance *s)
{
    return (s->reserved[0]=='P' || s->reserved[0]=='N' || s->reserved[0]=='W' || s->reserved[0]=='S' || s->reserved[0]=='Q' || s->reserved[0]=='X' || s->reserved[0]=='Y' || s->reserved[0]=='Z') && (s->reserved[1]=='4' || (s->reserved[1]&0xc0)==0x80);
}

// Old LLP1 slots have zero or the literal P4 here. A tagged second byte
// carries the six panel buttons while the first still identifies packed data.
static int slot_has_binding(const LlpInstance *s)
{
    return (s->reserved[1]&0xc0)==0x80;
}

static unsigned slot_buttons(const LlpInstance *s)
{
    return slot_has_binding(s) ? s->reserved[1]&63 : 0;
}

static void slot_set_buttons(LlpInstance *s,unsigned buttons)
{
    s->reserved[1]=0x80|buttons; // zero means no override on this instance
}

static int llp_valid(const LlpPreset *p)
{
    if (p->route_reserved || (p->route_mode ?
        ((p->mix_code | (p->vol_hi<<7))>200 || p->pan_a>200 || p->vol_b>200 || p->pan_b>200) :
        (p->manual || p->vol_hi || p->pan_a || p->vol_b || p->pan_b || p->mix_code>101)) ||
        ((p->route_mode || p->mix_code) ? (!p->parallel || p->pre>p->mid || p->mid>p->end || p->end>FX_SLOTS || p->pre==p->end)
                     : (p->pre || p->mid || p->end)) || p->latency > 5 || p->limit < 50 || p->limit > 90 ||
        p->gate_on > 1 || p->threshold >= GATE_THRESHOLDS ||
        p->scene_cc > 127 ||
        (p->bpm<=1 ? p->usb_flags>1 : p->bpm<LLFX_MIN_BPM || p->bpm>LLFX_MAX_BPM || preset_clock_mode(p)>OC_ON)) return 0;
    for (unsigned i=0;i<8;++i) {
        const LlpMapping *m=&p->midi[i];
        if (!m->used) {
            if (p->custom&(1u<<i)) return 0;
            continue;
        }
        if (m->used > 3 || m->cc > 127 || m->slot >= FX_SLOTS) return 0;
        unsigned tag=p->slot[m->slot].reserved[0];
        if (m->used==3 && (tag!='Y' || LLP_SNAPSHOT_BYTES<64)) return 0;
        if (tag!='X' && tag!='Y' && tag!='Z' && m->control >= (m->used==2 ? 192 : (tag=='W' || tag=='Q') ? 193 : FX_CONTROL_BITS+1)) return 0;
    }
    unsigned occupied = 0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned tag=p->slot[i].reserved[0];
        if (tag=='Z' && LLP_SNAPSHOT_BYTES<64) return 0;
        unsigned extra=tag=='Y' || tag=='Z' ? LLP_SNAPSHOT_BYTES-16 : tag=='X' ? 16 : tag=='W' || tag=='Q' ? 8 : 0;
        if (extra && (!p->slot[i].id || !llp_packed(&p->slot[i]) || (tag=='Y' && !p->slot[i].count))) return 0;
        for (unsigned j=extra;j<sizeof p->extra[i];++j) if (p->extra[i][j]) return 0;
        if (p->slot[i].name_char && (p->slot[i].name_char < 32 || p->slot[i].name_char > 126)) return 0;
        if (p->slot[i].count > (extra>=16 ? 255 : extra==8 ? 192 : llp_packed(&p->slot[i]) ? FX_CONTROL_BITS : FX_LEGACY_PARAMS) || (p->parallel && !p->route_mode && !p->mix_code && i>=2 && p->slot[i].id)) return 0;
        if (p->slot[i].id) occupied |= 1u<<i;
    }
    for (unsigned scene=0;scene<LLP_SCENES;++scene)
        if (p->enabled[scene] & ~occupied) return 0;
    return 1;
}

#if COMPUTE_LIB6
#include "bank_store.h"
#else
// Read one copy, then replay its selection journal. Revisions are global:
// writes to other groups can separate successive records in this journal.
// LLP2 leaves 12 erased bytes between the snapshot CRC and the aligned
// journal. Older firmware skips this space and can still load every sound.
typedef struct {uint32_t colors, inverse; uint16_t clocks, clocks_inverse;} LlpColors;
_Static_assert(LLP2_BANK_BYTES+sizeof(LlpColors)<=LLP_LOG,"palette outside journal");

static unsigned llp_read_side(unsigned group, unsigned side, LlpBank *b, unsigned *next)
{
    unsigned addr = llp_address(group, side);
    if (llp_read(addr, &b->magic, 4)) return FX_IO;
    int old=b->magic==LLP1_MAGIC;
    unsigned extension=llp_extension(b->magic);
    if (!old && b->magic!=LLP_MAGIC && (!extension || extension>LLP_GROUPS+1)) return FX_FORMAT;
    unsigned size=old ? LLP1_BANK_BYTES : LLP2_BANK_BYTES;
    uint8_t *bytes=(uint8_t *)b;
    if (llp_read(addr+4,bytes+4,size-4)) return FX_IO;
    unsigned format=extension ? ((b->magic&0xffffff)==LLP_EXT5_TAG ? 3 : (b->magic&0xffffff)==LLP_EXT4_TAG ? 2 : 1) : 0;
    unsigned stride=format==3 ? LLP5_PRESET_BYTES : format==2 ? LLP4_PRESET_BYTES : format==1 ? LLP3_PRESET_BYTES :
                    old ? LLP1_PRESET_BYTES : LLP2_PRESET_BYTES;
    unsigned total=20+LLP_PER_GROUP*stride;
    if (extension && llp_read(llp_ext_address(extension),bytes+size,total-size)) return FX_IO;
    if (fx_u32(bytes+total-4)!=llp_crc(b,total)) return FX_FORMAT;
    for (unsigned i=LLP_PER_GROUP;i--;) {
        LlpPreset preset;
        llp_unpack(&preset,bytes+16+i*stride,stride);
        if ((b->used&(1u<<i)) && llp_extended(&preset)>format) return FX_FORMAT;
        b->preset[i]=preset;
    }
    b->crc=0;
    if (!old) {
        LlpColors meta;
        if (llp_read(addr+size,&meta,sizeof meta)) return FX_IO;
        if (meta.colors==~meta.inverse && (meta.colors>>24)==0x43)
            for (unsigned i=0;i<LLP_PER_GROUP;++i)
                set_preset_color(&b->preset[i],(meta.colors>>(3*i))&7);
        if ((meta.clocks ^ meta.clocks_inverse)==0xffff)
            for (unsigned i=0;i<LLP_PER_GROUP;++i)
                set_preset_clock_mode(&b->preset[i],(meta.clocks>>(2*i))&3);
    }
    if (b->selected >= LLP_SLOTS ||
        !b->used || b->used >= (1u<<LLP_PER_GROUP)) return FX_FORMAT;
    for (unsigned i=0; i<LLP_PER_GROUP; ++i)
        if ((b->used & (1u<<i)) && (b->preset[i].usb_extra || b->preset[i].color_hi || !llp_valid(&b->preset[i]))) return FX_FORMAT;
    *next = (size+15)&~15u;
    for (unsigned off=*next; off+sizeof(LlpCursor)<=STORE_PAYLOAD; off+=sizeof(LlpCursor)) {
        LlpCursor c;
        if (llp_read(addr+off, &c, sizeof c)) return FX_IO;
        if ((c.magic & c.generation & c.slot_scene & c.crc) == UINT32_MAX) break;
        *next = off+sizeof c;
        // A release predating AUTO TAP skips unknown journal entries and
        // still reads every preset with its original MIDI channel.
        if (off==LLP_LOG && c.magic==LLP_LONG_TAP_PREFS && c.generation==b->generation &&
            c.crc==llp_crc(&c,sizeof c)) {
            for (unsigned i=0;i<LLP_PER_GROUP;++i) {
                b->preset[i].long_tap_unmuted=(c.slot_scene>>i)&1;
                b->preset[i].usb_extra=(c.slot_scene>>(8+2*i))&3;
                b->preset[i].color_hi=(c.slot_scene>>(24+i))&1;
            }
            continue;
        }
        unsigned slot = c.slot_scene/4, index = slot%LLP_PER_GROUP;
        if (c.magic != LLP_CURSOR || c.crc != llp_crc(&c,sizeof c) || slot/LLP_PER_GROUP != group ||
            !(b->used & (1u<<index)) || (int32_t)(c.generation-b->generation)<=0) continue;
        b->generation = c.generation;
        b->selected = slot;
        b->preset[index].scene = c.slot_scene%4;
    }
    return FX_OK;
}

static void llp_remember(unsigned group, int side, unsigned offset)
{
    LlpGroup *g = &llp_groups[group];
    g->side = side;
    g->extension=llp_extension(llp_bank.magic);
    g->generation = llp_bank.generation;
    g->used = llp_bank.used;
    g->offset = offset;
    for (unsigned i=0; i<LLP_PER_GROUP; ++i) {
        g->color[i]=preset_color(&llp_bank.preset[i]);
        g->scene[i] = llp_bank.preset[i].scene;
        for (unsigned j=0; j<FX_SLOTS; ++j) g->name[i][j]=llp_bank.preset[i].slot[j].name_char;
    }
    llp_cached = group;
    if (llp_selected == LLP_SLOTS || (int32_t)(llp_bank.generation-llp_generation)>0) {
        llp_generation = llp_bank.generation;
        llp_selected = llp_bank.selected;
    }
}

// Separate infrequent preset operations from the ALNK hot path in the XIP cache.
#if COMPUTE_BLE
__attribute__((section(".xip_cold")))
#endif
static unsigned llp_mount(void)
{
    llp_ready = 0;
    llp_cached = -1;
    llp_selected = LLP_SLOTS;
    llp_generation = 0;
    memset(llp_groups, 0, sizeof llp_groups);
    memset(&llp_bank, 0, sizeof llp_bank);
    for (unsigned g=0; g<LLP_GROUPS; ++g) {
        llp_groups[g].side = -1;
        for (unsigned side=0; side<2; ++side) {
            LlpBank b;
            unsigned offset;
            unsigned rc = llp_read_side(g, side, &b, &offset);
            if (rc == FX_IO) return rc;
            if (rc || (llp_groups[g].side >= 0 &&
                       (int32_t)(b.generation-llp_groups[g].generation)<=0)) continue;
            llp_bank = b;
            llp_remember(g, side, offset);
        }
    }
    llp_ready = 1;
    return FX_OK;
}

// Only one eight-preset group occupies SRAM, independently of bank capacity.
static unsigned llp_cache(unsigned slot)
{
    if (slot >= LLP_SLOTS) return FX_BOUNDS;
    if (!llp_ready && llp_mount()) return FX_IO;
    int group = slot/LLP_PER_GROUP;
    if (llp_cached == group) return FX_OK;
    LlpGroup *g = &llp_groups[group];
    llp_cached = -1;
    if (g->side < 0) memset(&llp_bank, 0, sizeof llp_bank);
    else {
        unsigned offset;
        if (llp_read_side(group, g->side, &llp_bank, &offset) ||
            llp_bank.generation != g->generation) {
            llp_ready = 0;
            return FX_IO;
        }
    }
    llp_cached = group;
    return FX_OK;
}

// Verify body before sealing. A lost acknowledgement is resolved by remount.
static unsigned llp_seal(unsigned addr, const void *p, unsigned size)
{
    const uint8_t *bytes=p;
    uint8_t buf[128];
    if (llp_program(addr+4,bytes+4,size-4)) return FX_IO;
    for (unsigned i=4;i<size;) {
        unsigned n = size-i < sizeof buf ? size-i : sizeof buf;
        if (llp_read(addr+i,buf,n) || memcmp(buf,bytes+i,n)) return FX_IO;
        i+=n;
    }
    return llp_program(addr,bytes,4) || llp_read(addr,buf,4) || memcmp(buf,bytes,4) ? FX_IO : FX_OK;
}

static unsigned llp_checkpoint(LlpBank *b)
{
    unsigned group = llp_cached;
    int side = llp_groups[group].side == 0 ? 1 : 0;
    unsigned addr = llp_address(group, side);
    b->magic=LLP_MAGIC;
    b->generation=llp_generation+1;
    LlpColors meta={.colors=0x43000000};
    unsigned prefs=0;
    for (unsigned i=0;i<LLP_PER_GROUP;++i) {
        prefs|=b->preset[i].long_tap_unmuted<<i;
        prefs|=b->preset[i].usb_extra<<(8+2*i);
        prefs|=(uint32_t)b->preset[i].color_hi<<(24+i);
        b->preset[i].usb_extra=0;
        b->preset[i].long_tap_unmuted=0;
        meta.colors|=(preset_color(&b->preset[i])&7)<<(3*i);
        meta.clocks|=preset_clock_mode(&b->preset[i])<<(2*i);
        set_preset_color(&b->preset[i],0);
        set_preset_clock_mode(&b->preset[i],OC_OFF);
    }
    meta.inverse=~meta.colors;
    meta.clocks_inverse=~meta.clocks;
    // Keep every selected bank's extension until its replacement has sealed.
    // Five live groups and one spare suffice even when all 40 presets are full.
    unsigned wide=0, occupied=0;
    for (unsigned i=0;i<LLP_PER_GROUP;++i) {
        unsigned format=llp_extended(&b->preset[i]);
        if ((b->used & (1u<<i)) && format>wide) wide=format;
    }
    for (unsigned i=0;i<LLP_GROUPS;++i) occupied|=1u<<llp_groups[i].extension;
    unsigned stride=wide==3 ? LLP5_PRESET_BYTES : wide==2 ? LLP4_PRESET_BYTES : wide==1 ? LLP3_PRESET_BYTES : LLP2_PRESET_BYTES;
    unsigned total=20+LLP_PER_GROUP*stride;
    uint8_t *body=(uint8_t *)b;
    int failed=0;
    if (stride!=sizeof(LlpPreset))
        for (unsigned i=0;i<LLP_PER_GROUP;++i) {
            LlpPreset p=b->preset[i];
            llp_pack(body+16+i*stride,&p,stride);
        }
    if (wide) {
        unsigned extension=1;
        while (occupied & (1u<<extension)) ++extension;
        b->magic=(wide==3 ? LLP_EXT5_TAG : wide==2 ? LLP_EXT4_TAG : LLP_EXT_TAG) | (extension<<24);
    }
    uint32_t crc=llp_crc(b,total);
    memcpy(body+total-4,&crc,4);
    if (wide) {
        unsigned extra_addr=llp_ext_address(llp_extension(b->magic));
        failed=llp_erase(extra_addr) || llp_seal(extra_addr,body+LLP2_BANK_BYTES,total-LLP2_BANK_BYTES);
    }
    if (!failed) failed=llp_erase(addr);
    if (!failed && (meta.clocks || meta.colors!=0x43000000)) {
        LlpColors verify;
        failed=llp_program(addr+LLP2_BANK_BYTES,&meta,sizeof meta) ||
               llp_read(addr+LLP2_BANK_BYTES,&verify,sizeof verify) || memcmp(&verify,&meta,sizeof meta);
    }
    unsigned journal=LLP_LOG;
    if (!failed && prefs) {
        LlpCursor pref={LLP_LONG_TAP_PREFS,b->generation,prefs,0};
        pref.crc=llp_crc(&pref,sizeof pref);
        failed=llp_seal(addr+journal,&pref,sizeof pref)!=FX_OK;
        journal+=sizeof pref;
    }
    if (!failed) failed=llp_seal(addr,body,LLP2_BANK_BYTES)!=FX_OK;
    if (stride!=sizeof(LlpPreset))
        for (unsigned i=LLP_PER_GROUP;i--;) {
            LlpPreset p;
            llp_unpack(&p,body+16+i*stride,stride);
            b->preset[i]=p;
        }
    for (unsigned i=0;i<LLP_PER_GROUP;++i) {
        b->preset[i].long_tap_unmuted=(prefs>>i)&1;
        b->preset[i].usb_extra=(prefs>>(8+2*i))&3;
        set_preset_color(&b->preset[i],((meta.colors>>(3*i))&7) | (((prefs>>(24+i))&1)<<3));
        set_preset_clock_mode(&b->preset[i],(meta.clocks>>(2*i))&3);
    }
    if (failed) {llp_ready=0; return FX_IO;}
    llp_bank=*b;
    llp_remember(group, side, journal);
    return FX_OK;
}

static unsigned llp_write_cursor(unsigned slot, unsigned scene, const LlpPreset *replacement,int force)
{
    unsigned rc = llp_cache(slot);
    if (rc) return rc;
    if (replacement && !llp_valid(replacement)) return FX_BOUNDS;
    unsigned index = slot%LLP_PER_GROUP;
    LlpGroup *g = &llp_groups[llp_cached];
    if (scene >= LLP_SCENES || (!replacement && !llp_exists(slot))) return FX_ORDER;
    if (!force && !replacement && llp_selected==slot && llp_last_scene(slot)==scene) return FX_OK;
    if (!replacement && g->offset+sizeof(LlpCursor)<=STORE_PAYLOAD) {
        LlpCursor c = {LLP_CURSOR, llp_generation+1, slot*4+scene, 0};
        c.crc = llp_crc(&c, sizeof c);
        rc = llp_seal(llp_address(llp_cached, g->side)+g->offset, &c, sizeof c);
        if (!rc) {
            llp_bank.generation = c.generation;
            llp_bank.selected = slot;
            llp_bank.preset[index].scene = scene;
            llp_remember(llp_cached, g->side, g->offset+sizeof c);
        }
    } else {
        LlpBank b = llp_bank;
        b.used |= 1u<<index;
        b.selected = slot;
        if (replacement) b.preset[index] = *replacement;
        b.preset[index].scene = scene;
        rc = llp_checkpoint(&b);
    }
    if (rc) llp_ready = 0;
    return rc;
}

static unsigned llp_write(unsigned slot,unsigned scene,const LlpPreset *replacement)
{
    return llp_write_cursor(slot,scene,replacement,0);
}

#include "m7_work.h"

#endif
