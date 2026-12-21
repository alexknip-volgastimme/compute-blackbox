// SPDX-License-Identifier: GPL-3.0-only
// PITSCHMASCHINE's public parameter indices, including its 16 stored steps.
enum { PS_MODE, PS_A, PS_B, PS_RATE, PS_SYNC, PS_RETRIG, PS_MOMENTARY, PS_MOM_RETRIG,
       PS_GLIDE, PS_FEEDBACK, PS_DRY, PS_WET, PS_PATTERN, PS_DIRECTION, PS_STEPS,
       PS_GLISS_PITCH, PS_GLISS_TIME, PS_FIRST_STEP, PS_COUNT=PS_FIRST_STEP+16, PS_ALGORITHM=PS_COUNT, PS_FALL, PS_NEW_COUNT };
static int ps_historical_schema(const FxInstance *inst)
{
    const uint8_t *p=inst->image;
    return fx_u32(p+12)==0x5054534d && ((p[33]==4 && p[32]==PS_COUNT) || (p[33]==6 && p[32]==PS_NEW_COUNT+(inst->foot_cc ? 2 : 0)));
}
static int fx_pitsch(const FxInstance *inst)
{
    const uint8_t *p=inst->image,*m=fx_metadata(p);
    return (!m || (m[9]&17)==1) && ps_historical_schema(inst);
}
// Keep MIDI/LLP field IDs stable, while the panel presents related controls together.
static unsigned ps_order(const FxInstance *inst,unsigned index)
{
    if (inst->image[33]!=6 || !index || index>=PS_NEW_COUNT) return index;
    if (index==1) return PS_ALGORITHM;
    if (index==PS_FIRST_STEP+1) return PS_FALL;
    return index-(index>PS_FIRST_STEP+1 ? 2 : 1);
}
static int ps_static_gliss_only(const FxInstance *inst,unsigned field)
{
    return inst->image[33]==6 && field==PS_MOMENTARY && fx_get(inst,PS_MODE)!=0;
}
static int ps_visible(const FxInstance *inst,unsigned field)
{
    unsigned mode=fx_get(inst,PS_MODE);
    if (field==PS_MOM_RETRIG) return mode==1 || mode==2;
    if (field==PS_PATTERN) return 0;
    if (field==PS_A) return mode!=2;
    if (field==PS_B) return mode==1 || mode==3;
    if (field==PS_SYNC) return mode && !fx_get(inst,PS_RATE);
    if (field==PS_RATE || field==PS_RETRIG) return mode!=0;
    if (field==PS_GLISS_PITCH || field==PS_GLISS_TIME || field==PS_FALL) return (inst->image[33]!=6 || !mode) && fx_get(inst,PS_MOMENTARY)==2;
    if (field>=PS_FIRST_STEP && field<PS_COUNT) return mode==2;
    if (field>=PS_PATTERN && field<=PS_STEPS) return mode==2;
    return 1;
}
static int ps_signed(unsigned field)
{
    return field==PS_A || field==PS_B || field==PS_GLISS_PITCH || (field>=PS_FIRST_STEP && field<PS_COUNT);
}
