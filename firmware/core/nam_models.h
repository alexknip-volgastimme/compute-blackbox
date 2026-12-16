// SPDX-License-Identifier: GPL-3.0-only
// Derived cache. The library stores model names in the first sector of each
// bank, so only the count and descriptor layout need to stay resident.
enum { NAM_MODEL_BYTES=7488, NAM_MODEL_NAME=12 };
static uint8_t nam_model_banks[STORE_SLOTS];

static void nam_model_update(unsigned entry,const uint8_t *p,unsigned n)
{
    nam_model_banks[entry]=0;
    const StoreEntry *e=&library.entries[entry];
    if (!p || n<140 || e->kind!=STORE_FX || memcmp(p,"LLFX",4) ||
        fx_u32(p+8)!=e->size || fx_u32(p+12)!=e->id || !fx_nam(p) ||
        p[6]!=4 || p[32]!=(p[33]==7 ? 6 : 3)) return;
    unsigned count=fx_u16(p+82)+1, label=68+24*p[32];
    unsigned code=fx_u16(p+28);
    if (count>7 || fx_u16(p+90)!=1 || fx_u32(p+64)<NAM_MODEL_NAME*count ||
        label+NAM_MODEL_NAME*count>n || code<NAM_MODEL_BYTES*count+32 ||
        code+label+NAM_MODEL_NAME*count+4>e->size) return;
    for (unsigned i=0;i<count;++i)
        if (!fx_label(p+label+NAM_MODEL_NAME*i,NAM_MODEL_NAME)) return;
    nam_model_banks[entry]=count|((p[33]==7)<<7);
}

static unsigned nam_model_count(unsigned entry)
{
    return store_damaged[entry] ? 0 : nam_model_banks[entry]&7;
}
