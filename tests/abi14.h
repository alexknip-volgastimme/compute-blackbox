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
    image[4] &= ~128u;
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
    assert(!strcmp(fx_choice(amp->image,0,4),"ULTRA"));
    assert(!strcmp(fx_choice(amp->image,8,2),"STOMP"));
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,0,4,0},4));
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,8,1,0},4));
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,9,65,0},4));
    assert(fx_get(amp,0)==4 && fx_get(amp,8)==1 && fx_get(amp,9)==65 && fx_live.enabled==1);
    uint8_t q[13]={ED_SLOT,1}, reply[132];
    uint32_t rev=editor_revision();
    memcpy(q+7,&rev,4);
    q[11]=8;
    unsigned size=0;
    assert(!editor_exchange(q,12,reply,&size) && size==109 && reply[20]==12);
    assert(!strcmp((const char *)reply+21,"MODE") && reply[42]==3);
    q[0]=ED_CHOICES;
    assert(!editor_exchange(q,13,reply,&size) && size==36 && !strcmp((const char*)reply+24,"STOMP"));
    slot_set_buttons(&llp_edit.slot[0],2);
    assert(!llp_save(0,1));
    assert(store_pause_audio()>=0 && llp_boot());
    amp=fx_live.slot[0];
    assert(llp_edit.slot[0].reserved[0]=='S' && assigned_slot(1)==0);
    assert(fx_get(amp,0)==4 && fx_get(amp,8)==1 && fx_get(amp,9)==65);
    llp_learn(0,10); // BOOST at field 9, with serialized coordinate 8 reserved for bypass.
    llp_midi(0x0037b00b);
    llp_midi(0x7f37b00b);
    assert(fx_get(amp,9)==100 && fx_get(amp,8)==1 && fx_live.enabled==1);
    LlpPreset legacy=llp_edit;
    LlpInstance *slot=&legacy.slot[0];
    *slot=(LlpInstance){.id=0x5254414d,.count=9,.reserved={'P','4'}};
    uint8_t old_values[]={3,94,12,53,54,24,17,220,1};
    memcpy(slot->parameter,old_values,sizeof old_values);
    memset(legacy.midi,0,sizeof legacy.midi);
    int old_mode=store_pause_audio();
    assert(old_mode>=0 && !llp_write(1,0,&legacy));
    store_resume_audio(old_mode);
    assert(!llp_apply(1));
    amp=fx_live.slot[0];
    for (unsigned k=0;k<amp->image[32];++k) assert(fx_get(amp,k)==fx_control(amp->image,k).initial);
    fx_put(amp->image,amp->value,8,2);
    fx_put(amp->image,amp->value,9,55);
    assert(!llp_save(1,0) && llp_bank.preset[1].slot[0].reserved[0]=='S');
    assert(!llp_apply(0) && !llp_apply(1));
    amp=fx_live.slot[0];
    assert(fx_get(amp,8)==2 && fx_get(amp,9)==55);
    puts("PASS ABI 1.4: DMA8, stable BOOST MIDI and LLP recall, named modes, v6 defaults reset and resave");
    return 0;
}
