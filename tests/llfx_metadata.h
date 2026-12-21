// SPDX-License-Identifier: GPL-3.0-only
static int test_metadata_update(const char *path)
{
    static uint8_t old[16384], newer[16384];
    unsigned size=read_file(path,old,sizeof old);
    const uint8_t *meta=fx_metadata(old);
    assert(meta && fx_has_stable(old) && !fx_validate(old,size));
    memcpy(newer,old,size);
    uint8_t *a=newer+(fx_metadata_control(old,0)-old);
    uint8_t *b=newer+(fx_metadata_control(old,1)-old);
    unsigned tmp=a[0]; a[0]=b[0]; b[0]=tmp;
    // The new implementation also narrows an independent numeric range.
    uint8_t *sens=newer+(fx_param(old,3)-old);
    sens[14]=80;
    // Change the implementation version independently of the stable schema.
    ++newer[16];
    uint32_t crc=fx_crc32(newer,size-4);
    memcpy(newer+size-4,&crc,4);
    assert(!fx_validate(newer,size));
    b[0]=a[0];
    crc=fx_crc32(newer,size-4);
    memcpy(newer+size-4,&crc,4);
    assert(fx_validate(newer,size)==FX_FORMAT);
    b[0]=tmp;
    crc=fx_crc32(newer,size-4);
    memcpy(newer+size-4,&crc,4);

    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount());
    unsigned id=fx_u32(old+12);
    assert(!store_edit(id,old,size,0));
    assert(!fx_install(old,size,0,0) && !fx_install(old,size,1,0));
    assert(!fx_toggle(1));
    for (unsigned i=0;i<2;++i) {
        FxInstance *inst=fx_live.slot[i];
        fx_put(inst->image,inst->value,0,2+i);
        fx_put(inst->image,inst->value,1,7+i);
    }
    FxInstance *first=fx_live.slot[0];
    LlpPreset legacy=llp_edit;
    legacy.slot[0].reserved[0]='P';
    legacy.slot[0].count=11;
    uint8_t *values=(uint8_t *)legacy.slot[0].parameter;
    values[10]=24;
    llp_restore_controls(first,&legacy,0);
    assert(fx_get(first,10)==0 && fx_get(first,11)==24);
    fx_put(first->image,first->value,0,2);
    fx_put(first->image,first->value,1,7);
    fx_put(first->image,first->value,3,96);
    assert(first->peak_request && !fx_meta_visible(first,12));
    fx_put(first->image,first->value,2,201);
    assert(fx_meta_visible(first,12) && fx_meta_promoted(first,2)==201);
    uint8_t q[17]={ED_EDIT,1,0,0,0,ED_PARAM,0x80}, response[132];
    unsigned count;
    memcpy(q+7,&(uint32_t){editor_revision()},4);
    q[12]=3; q[13]=95;
    assert(!editor_exchange(q,15,response,&count) && count==9 && fx_u16(response+7)==95);
    assert(fx_u32(response)==editor_revision() && fx_u16(response+4)==fx_live.enabled);
    assert(editor_exchange(q,15,response,&count)==FX_ORDER);
    memcpy(q+7,&(uint32_t){editor_revision()},4);
    q[0]=ED_SLOT; q[5]=q[6]=0; q[12]=3;
    assert(!editor_exchange(q,13,response,&count) && response[8]==first->image[32]);
    assert(count==9+5u*response[8] && fx_u16(response+9+3*5)==95);
    memcpy(q+13,response+4,4);
    assert(!editor_exchange(q,17,response,&count) && !count);
    fx_put(first->image,first->value,3,96);
    memcpy(q+7,&(uint32_t){editor_revision()},4);
    assert(!editor_exchange(q,17,response,&count) && count && fx_u16(response+9+3*5)==96);
    assert(!llp_save(0,1));
    llp_learn_slot=0; llp_learn_control=0;
    const unsigned cc=26; // CC21 is reserved for Scene Next in the factory map.
    assert(!llp_bind(cc) && llp_edit.midi[0].used==2);
    uint16_t enabled[4];
    memcpy(enabled,llp_edit.enabled,sizeof enabled);
    MicroRecord row;
    micro_capture(first,&row);
    assert(row.reserved[0]==1);

    assert(!store_edit(id,newer,size,0));
    assert(fx_live.enabled==1 && !memcmp(enabled,llp_edit.enabled,sizeof enabled));
    for (unsigned i=0;i<2;++i) {
        FxInstance *inst=fx_live.slot[i];
        assert(fx_u32(inst->image+16)==fx_u32(newer+16));
        assert(fx_get(inst,0)==7+i && fx_get(inst,1)==2+i);
    }
    first=fx_live.slot[0];
    assert(!micro_apply(first,&row) && fx_get(first,1)==2 && fx_get(first,3)==80);
    llp_midi(0x7f00b00b | (cc<<16));
    assert(fx_get(first,1)==14 && fx_get(first,0)==7);
    assert(!llp_save(0,0) && !llp_apply(0));
    first=fx_live.slot[0];
    assert(fx_get(first,1)==14 && fx_get(first,0)==7);
    assert(!store_edit(id,old,size,0) && fx_get(fx_live.slot[0],0)==14);
    assert(!llp_apply(0) && fx_get(fx_live.slot[0],0)==14 && fx_get(fx_live.slot[1],0)==3);
    assert(fx_get(fx_live.slot[0],3)==96);
    unsigned entry=0;
    while (library.entries[entry].id!=id) ++entry;
    assert(!store_edit(id,NULL,0,library.entries[entry].generation));
    assert((llp_missing&3)==3 && !fx_live.slot[0] && !fx_live.slot[1]);
    assert(!store_edit(id,newer,size,0) && !(llp_missing&3));
    assert(fx_get(fx_live.slot[0],1)==14 && fx_get(fx_live.slot[1],1)==3);
    puts("PASS LLFX metadata validation, active duplicate update, rollback, MIDI, micro presets and missing-module recovery");
    return 0;
}
