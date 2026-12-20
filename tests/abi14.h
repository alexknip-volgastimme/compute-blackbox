// SPDX-License-Identifier: GPL-3.0-only
// Exercise the released package through the same loader, LLP and editor as M8.
static void seal_test_image(uint8_t *image, unsigned n)
{
    uint32_t crc=~0u;
    for (unsigned i=0;i<n-4;++i) {
        crc^=image[i];
        for (unsigned j=0;j<8;++j) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    crc=~crc;
    memcpy(image+n-4,&crc,4);
}

static void test_packed_fields(void)
{
    uint8_t image[((68+128*24+15)&~15)+2+4]={0};
    memcpy(image,fx_transfer,64);
    uint32_t n=sizeof image;
    memcpy(image+8,&n,4);
    image[28]=2; image[29]=image[30]=image[31]=0;
    image[32]=128;
    FxInstance inst={.image=image};
    for (unsigned i=0;i<128;++i) {
        uint8_t *d=image+68+24*i;
        d[0]='B'; d[14]=1; d[18]=1; d[20]=i; d[21]=1;
        fx_put(image,inst.value,i,i%2);
    }
    seal_test_image(image,n);
    // Current RITMIK has a panel metadata trailer. Our synthetic 128-bit
    // image omits it, so a retained metadata flag must be rejected.
    assert((image[4]&FX_METADATA) && fx_validate(image,n));
    image[4]&=~FX_METADATA;
    seal_test_image(image,n);
    assert(!fx_validate(image,n));
    for (unsigned i=0;i<128;++i) assert(fx_get(&inst,i)==i%2);
    uint8_t *last=image+68+127*24;
    last[20]=126;
    seal_test_image(image,n);
    assert(fx_validate(image,n)==FX_FORMAT); // overlaps field 126
    last[20]=127; last[21]=2;
    seal_test_image(image,n);
    assert(fx_validate(image,n)==FX_FORMAT); // outside the snapshot
    last[20]=111; last[21]=16;
    fx_put(image,inst.value,127,0xb6ed);
    assert(fx_get(&inst,127)==0xb6ed && inst.value[15]>>7==1);
}

static int test_extended_amp(const char *path)
{
    unsigned n=read_file(path,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    test_packed_fields();
    memset(nor,0xff,sizeof nor);
    store_supported=1;
    require_drained=1;
    assert(!llp_boot() && !store_mount());
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,n,0));
    assert(!fx_install(fx_transfer,n,0,0));
    mode_is(8);
    FxInstance *amp=fx_live.slot[0];
    assert(!strcmp(fx_choice(amp->image,0,3),"LEAD"));
    assert(!strcmp(fx_choice(amp->image,8,0),"OFF"));
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,0,3,0},4));
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,8,1,0},4));
    assert(fx_get(amp,0)==3 && fx_get(amp,8)==1 && fx_live.enabled==1);
    uint8_t q[13]={ED_SLOT,1}, reply[132];
    uint32_t rev=editor_revision();
    memcpy(q+7,&rev,4);
    q[11]=8;
    unsigned size=0;
    assert(!editor_exchange(q,12,reply,&size) && size==43 && reply[20]==9);
    assert(!strcmp((const char *)reply+21,"STOMP") && reply[42]==2);
    q[0]=ED_CHOICES;
    assert(!editor_exchange(q,13,reply,&size) && size==24 && !strcmp((const char*)reply+12,"ON"));
    slot_set_buttons(&llp_edit.slot[0],2);
    assert(!llp_save(0,1));
    assert(store_pause_audio()>=0 && llp_boot());
    amp=fx_live.slot[0];
    assert(llp_packed(&llp_edit.slot[0]) && assigned_slot(1)==0);
    assert(fx_get(amp,0)==3 && fx_get(amp,8)==1);
    llp_learn(0,9); // serialized index of the ninth field, 8 is bypass
    llp_midi(0x0037b00b);
    llp_midi(0x0037b00b);
    assert(!fx_get(amp,8) && fx_get(amp,0)==3 && fx_live.enabled==1);
    LlpPreset legacy=llp_edit;
    LlpInstance *slot=&legacy.slot[0];
    *slot=(LlpInstance){.id=0x5254414d,.count=8,.parameter={5,42,53,54,55,56,57,80}};
    int old_mode=store_pause_audio();
    assert(old_mode>=0 && !llp_write(1,0,&legacy));
    store_resume_audio(old_mode);
    assert(!llp_apply(1));
    amp=fx_live.slot[0];
    assert(fx_get(amp,0)==2 && fx_get(amp,8)==1);
    for (unsigned k=1;k<8;++k) assert(fx_get(amp,k)==slot->parameter[k]);
    assert(!llp_save(1,0) && llp_packed(&llp_bank.preset[1].slot[0]));
    puts("PASS ABI 1.4: 128 switches, DMA8 amp, ninth editor/MIDI control, named choices, LLP cold recall and v1 upgrade");
    return 0;
}
