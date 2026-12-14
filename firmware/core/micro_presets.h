// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. One copy-on-write store object holds all user records.
enum { MICRO_USER=128 };
typedef struct {
    uint32_t id, schema, resource;
    uint8_t count, resource_kind, reserved[2];
    char name[16];
    uint8_t values[32];
} MicroRecord;
typedef struct { unsigned count; MicroRecord rows[MICRO_USERS]; } MicroBank;
_Static_assert(sizeof(MicroRecord)==MICRO2_RECORD_BYTES && 12+MICRO_USERS*MICRO2_RECORD_BYTES<=STORE_PAYLOAD,"single library block");
static MicroBank micro_bank __attribute__((section(".fx_states")));
static uint32_t micro_generation;
static int micro_cached;

static unsigned micro_record_bytes(const MicroRecord *r)
{
    return r->reserved[1] ? MICRO2_RECORD_BYTES : MICRO_RECORD_BYTES;
}

// Like preset recall, keep I2S repeating the drained zero banks while NOR
// owns the bus. A warm resume has already validated two new silent halves
// and the serializer. The amp never went cold, so start the normal fade now.
static unsigned micro_resume(int mode,unsigned result)
{
    if (!store_resume_audio(mode)) return FX_MODE;
    if (mode>=0 && amp_state==AMP_READY) {
        fm1_irq_off();
        master_ramp(&master,master.position);
        fm1_irq_on();
    }
    return result;
}

static unsigned micro_open(void)
{
    if (!store_ready) return FX_IO;
    unsigned slot=0;
    while (slot<STORE_SLOTS && library.entries[slot].kind!=STORE_MICRO) ++slot;
    if (slot==STORE_SLOTS) {
        micro_bank.count=0;
        micro_cached=0;
        return FX_OK;
    }
    const StoreEntry *e=&library.entries[slot];
    if (micro_cached && micro_generation==e->generation) return FX_OK;
    micro_cached=0;
    if (e->size>12+MICRO_USERS*MICRO2_RECORD_BYTES) return FX_DAMAGED;
    int mode=park_preset_audio();
    if (mode==-2) return FX_AUDIO_BUSY;
    fx_upload.id=0;
    unsigned rc=micro_resume(mode,store_file(slot,fx_transfer,NULL));
    if (rc) return rc;
    micro_bank.count=fx_u32(fx_transfer+4);
    unsigned offset=8;
    for (unsigned i=0;i<micro_bank.count;++i) {
        MicroRecord *r=&micro_bank.rows[i];
        *r=(MicroRecord){0};
        unsigned n=fx_transfer[offset+15] ? MICRO2_RECORD_BYTES : MICRO_RECORD_BYTES;
        memcpy(r,fx_transfer+offset,n);
        offset+=n;
    }
    micro_generation=e->generation;
    micro_cached=1;
    return FX_OK;
}

static uint32_t micro_hash(uint32_t h,const uint8_t *p,unsigned n)
{
    while (n--) h=(h ^ *p++)*16777619u;
    return h;
}

// Hash the prefix's meaning and packing, excluding defaults and table offsets.
static uint32_t micro_schema(const uint8_t *p,unsigned count)
{
    uint32_t h=micro_hash(2166136261u,p+6,1);
    for (unsigned i=0;i<count;++i) {
        const uint8_t *d=fx_param(p,i);
        unsigned name=p[6]==2 || p[6]==3 ? 8 : 12;
        unsigned word=p[6]==1 ? 1 : 2;
        h=micro_hash(h,d,name+2*word);
        h=micro_hash(h,d+name+3*word,p[6]==4 ? 4 : word);
        if (p[6]==4 && fx_u16(d+22)) {
            FxControl c=fx_control(p,i);
            const uint8_t *table=fx_param(p,p[32])+fx_u16(d+22)-1;
            h=micro_hash(h,table,(1+(c.max-c.min)/c.step)*(c.unit>=LLFX_UNIT_HZ_TABLE ? 2 : 12));
        }
    }
    return h;
}

static unsigned micro_resource(FxInstance *inst,MicroRecord *r)
{
    const uint8_t *p=inst->image;
    if (p[35]==2) {
        unsigned field=fx_payload(p)[12];
        unsigned slot=r->reserved[0] ? fx_snapshot_value(inst,r->values,field,1,NULL,r->reserved[1] ? r->count : 0) :
                      micro_value(p,r->values,field);
        r->resource_kind=1;
        for (unsigned i=0;i<STORE_SLOTS;++i) {
            StoreEntry *e=&library.entries[i];
            if (e->kind==STORE_IR && e->id==slot+1) {
                r->resource=e->file_crc;
                return FX_OK;
            }
        }
        r->resource_kind=3; // empty slot (CAB passes dry)
        return FX_OK;
    }
    if (p[33]==5 || !memcmp(p+40,"NAM",3)) {
        r->resource_kind=2;
        r->resource=inst->crc;
    }
    return FX_OK;
}

static void micro_capture_native(FxInstance *inst,MicroRecord *r)
{
    const uint8_t *p=inst->image;
    *r=(MicroRecord){.id=fx_u32(p+12),.count=p[32],.schema=micro_schema(p,p[32])};
    r->reserved[1]=fx_wide(p);
    memcpy(r->values,inst->value+fx_parameter_offset(p),micro_width(p));
}

static void micro_capture(FxInstance *inst,MicroRecord *r)
{
    micro_capture_native(inst,r);
    const uint8_t *p=inst->image;
    if (fx_has_stable(p)) {
        memset(r->values,0,sizeof r->values);
        r->reserved[0]=1;
        r->schema=0x31444d4c; // LMD1 stable coordinates
        if (r->reserved[1]) {
            r->count=fx_stable_schema(p);
            fx_stable_pack_wide(inst,r->values,0);
        } else fx_stable_pack(inst,r->values,0);
    }
}

static unsigned micro_row(FxInstance *inst,unsigned index,MicroRecord *r)
{
    const uint8_t *p=inst->image;
    if (index>=MICRO_USER) {
        index-=MICRO_USER;
        if (index>=micro_bank.count || micro_bank.rows[index].id!=fx_u32(p+12)) return FX_ORDER;
        *r=micro_bank.rows[index];
        return FX_OK;
    }
    const uint8_t *b=micro_factory(p);
    if (!b || index>=b[5]) return FX_BOUNDS;
    const uint8_t *row=b+8+index*(16+b[6]);
    micro_capture_native(inst,r);
    memcpy(r->name,row,16);
    memcpy(r->values,row+16,b[6]);
    return micro_resource(inst,r);
}

static const uint8_t *micro_legacy_layout(const uint8_t *p,const MicroRecord *r)
{
    if (r->reserved[0]) return NULL;
    if (r->reserved[1]) return fx_legacy_layout(p,'X',r->count,r->schema);
    const uint8_t *d=fx_legacy_layout(p,'P',r->count,r->schema);
    if (!d) d=fx_legacy_layout(p,'N',r->count,r->schema);
    return d ? d : fx_legacy_layout(p,'W',r->count,r->schema);
}

static unsigned micro_control(const FxInstance *inst,const MicroRecord *r,const uint8_t *layout,unsigned i)
{
    FxControl c=fx_control(inst->image,i);
    if (r->reserved[0] || layout)
        return fx_snapshot_value(inst,r->values,i,r->reserved[0],layout,r->reserved[0] && r->reserved[1] ? r->count : 0);
    return i<r->count ? micro_value(inst->image,r->values,i) : c.initial;
}

static unsigned micro_check(FxInstance *inst,const MicroRecord *r)
{
    const uint8_t *p=inst->image,*layout=micro_legacy_layout(p,r);
    if (r->id!=fx_u32(p+12)) return FX_ABI;
    if (r->reserved[0] ? r->schema!=0x31444d4c || !fx_has_stable(p) :
        !layout && (r->reserved[1]!=fx_wide(p) || r->count>p[32] || r->schema!=micro_schema(p,r->count))) return FX_ABI;
    if (!r->reserved[0] && !layout) {
        for (unsigned i=0;i<r->count;++i) {
            FxControl c=fx_control(p,i);
            unsigned v=micro_value(p,r->values,i);
            if (v<c.min || v>c.max || (v-c.min)%c.step) return FX_BOUNDS;
        }
    }
    MicroRecord ref=*r;
    ref.resource_kind=0; ref.resource=0;
    if (p[35]==2 && (r->reserved[0] || layout)) {
        uint8_t controls[LLFX_SNAPSHOT32_PATTERNS]={0};
        unsigned field=fx_payload(p)[12];
        fx_put(p,controls,field,micro_control(inst,r,layout,field));
        memcpy(ref.values,controls+fx_parameter_offset(p),micro_width(p));
        ref.reserved[0]=0;
    }
    unsigned rc=micro_resource(inst,&ref);
    if (rc) return rc;
    return ref.resource_kind==r->resource_kind && ref.resource==r->resource ? FX_OK : FX_NOT_INSTALLED;
}

static unsigned micro_apply(FxInstance *inst,const MicroRecord *r)
{
    unsigned rc=micro_check(inst,r);
    if (rc) return rc;
    const uint8_t *p=inst->image;
    uint8_t port[LLFX_SNAPSHOT32_PATTERNS]={0};
    const uint8_t *layout=micro_legacy_layout(p,r);
    for (unsigned i=0;i<p[32];++i) {
        FxControl c=fx_control(p,i);
        unsigned v=micro_control(inst,r,layout,i);
        if (c.unit==LLFX_UNIT_HOLD || i+1==inst->freeze_foot_field ||
            (i+1==fx_seq_ref(inst,3) || i+1==inst->hold_field)) v=fx_get(inst,i);
        fx_put(p,port,i,v);
    }
    unsigned offset=fx_parameter_offset(p);
    fm1_irq_off();
    memcpy(inst->value+offset,port+offset,micro_width(p));
    fx_controls_written();
    ps_unpack_factory(inst);
    fm1_irq_on();
    return FX_OK;
}

// Caller opened and revision-checked the bank. Re-read committed data after
// errors. Only edits take the normal store write/pause path.
static unsigned micro_write(unsigned index,const MicroRecord *r)
{
    unsigned count=micro_bank.count;
    if (index>count || (!r && index==count)) return FX_BOUNDS;
    if (index==count && count==MICRO_USERS) return FX_FULL;
    int mode=park_preset_audio();
    if (mode==-2) return FX_AUDIO_BUSY;
    micro_cached=0;
    if (!r) {
        for (unsigned i=index;i+1<count;++i) micro_bank.rows[i]=micro_bank.rows[i+1];
        --micro_bank.count;
    } else {
        micro_bank.rows[index]=*r;
        micro_bank.count+=index==count;
    }
    fx_upload.id=0;
    uint8_t *data=fx_transfer;
    uint32_t magic=MICRO_MAGIC;
    unsigned bytes=8;
    for (unsigned i=0;i<micro_bank.count;++i) {
        const MicroRecord *row=&micro_bank.rows[i];
        unsigned n=micro_record_bytes(row);
        if (n==MICRO2_RECORD_BYTES) magic=MICRO2_MAGIC;
        memcpy(data+bytes,row,n);
        bytes+=n;
    }
    memcpy(data,&magic,4);
    memcpy(data+4,&micro_bank.count,4);
    uint32_t crc=fx_crc32(data,bytes);
    memcpy(data+bytes,&crc,4);
    unsigned rc=store_change_kind(1,micro_bank.count ? data : NULL,micro_bank.count ? bytes+4 : 0,micro_generation,STORE_MICRO);
    if (rc && !store_ready) store_mount();
    if (!rc && micro_bank.count) {
        for (unsigned i=0;i<STORE_SLOTS;++i) if (library.entries[i].kind==STORE_MICRO) {
            micro_generation=library.entries[i].generation;
            micro_cached=1;
            break;
        }
    }
    if (!rc) llp_work_checkpoint(1);
    return micro_resume(mode,rc);
}

enum { MP_LIST, MP_EXPORT, MP_LOAD, MP_SAVE, MP_REPLACE, MP_RENAME, MP_DELETE, MP_IMPORT };
static unsigned micro_indices(FxInstance *inst,uint8_t *ids)
{
    const uint8_t *b=micro_factory(inst->image);
    unsigned n=b ? b[5] : 0;
    for (unsigned i=0;i<n;++i) ids[i]=i;
    for (unsigned i=0;i<micro_bank.count;++i)
        if (micro_bank.rows[i].id==fx_u32(inst->image+12)) ids[n++]=MICRO_USER+i;
    return n;
}

static unsigned micro_exchange(FxInstance *inst,const uint8_t *p,unsigned n,uint8_t *out,unsigned *size)
{
    if (n<2 || !inst) return FX_FORMAT;
    unsigned op=p[0], index=p[1], rc=micro_open();
    if (rc) return rc;
    MicroRecord r;
    if (op==MP_LIST && n==2) {
        uint8_t ids[32+MICRO_USERS];
        unsigned count=micro_indices(inst,ids);
        if (index>count) return FX_BOUNDS;
        out[0]=count; *size=1;
        for (unsigned j=index;j<count && j<index+7;++j) {
            unsigned id=ids[j];
            const uint8_t *b=micro_factory(inst->image);
            const void *name=id>=MICRO_USER ? (const void *)micro_bank.rows[id-MICRO_USER].name :
                                (const void *)(b+8+id*(16+b[6]));
            out[(*size)++]=id;
            memcpy(out+*size,name,16); *size+=16;
        }
        return FX_OK;
    }
    if (op==MP_IMPORT) {
        if (micro_validate_record(p+2,n-2)) return FX_FORMAT;
        r=(MicroRecord){0};
        memcpy(&r,p+2,n-2);
        rc=micro_check(inst,&r);
        return rc ? rc : micro_write(micro_bank.count,&r);
    }
    if (op!=MP_SAVE) {
        rc=micro_row(inst,index,&r);
        if (rc) return rc;
    }
    if (op==MP_EXPORT && n==2) {*size=micro_record_bytes(&r); memcpy(out,&r,*size); return FX_OK;}
    if (op==MP_LOAD && n==2) return micro_apply(inst,&r);
    if (op!=MP_SAVE && index<MICRO_USER) return FX_ORDER;
    if (op==MP_DELETE && n==2) return micro_write(index-MICRO_USER,NULL);
    if ((op==MP_SAVE || op==MP_RENAME) && (n!=18 || !fx_label(p+2,16))) return FX_FORMAT;
    if (op==MP_SAVE || (op==MP_REPLACE && n==2)) {
        char name[16];
        memcpy(name,op==MP_SAVE ? p+2 : (uint8_t *)r.name,16);
        micro_capture(inst,&r); memcpy(r.name,name,16);
        rc=micro_resource(inst,&r);
        if (rc) return rc;
    } else if (op==MP_RENAME) memcpy(r.name,p+2,16);
    else return FX_FORMAT;
    return micro_write(op==MP_SAVE ? micro_bank.count : index-MICRO_USER,&r);
}
