// SPDX-License-Identifier: GPL-3.0-only
// Interleaved anti-phase input catches channel swaps as well as duplicate calls.
static void route_probe(void *opaque,int32_t *pcm,unsigned frames)
{
    int *p=opaque;
    ++p[0];
    for (unsigned j=0;j<frames*2;++j) pcm[j]=p[1]*pcm[j]+p[2];
}

static uint32_t latency_probe(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)p; (void)pcm; (void)frames;
    return *(uint32_t *)state;
}

static void split_pcm(void)
{
    uint32_t latency=LLFX_LATENCY_UNCHANGED;
    FxInstance live={.state=(uint8_t *)&latency,.process_latency=latency_probe,
                     .dynamic_latency=1,.latency_frames=9};
    fx_sync_process(&live,NULL,8);
    assert(live.latency_frames==9);
    latency=65536;
    fx_sync_process(&live,NULL,8);
    assert(live.latency_frames==latency);
    latency=0;
    fx_sync_process(&live,NULL,8);
    assert(live.latency_frames==0);
    int probe[][3]={{0,1,100},{0,2,0},{0,1,-50},{0,-1,0},{0,1,25},{0,3,-10}};
    EffectInstance active[6];
    for (int i=0;i<6;++i) active[i]=(EffectInstance){route_probe,probe[i]};
    int32_t tx[32],scratch[32],history[16]={0};
    // Normalized ALNK entry is called with 8 or 16 frames. A separate RX
    // needs sign extension. In-place Gate output must remain wide.
    for (unsigned frames=8;frames<=16;frames*=2) {
        EffectRoute dry={0};
        int32_t protected_tx[34]={0};
        for (unsigned i=0;i<32;++i) tx[i]=(i&1) ? 0x7f800000 : 0x127fffff;
        effect_chain_process(&dry,tx,protected_tx+1,frames);
        assert(!protected_tx[0] && !protected_tx[frames*2+1]);
        for (unsigned i=0;i<frames*2;++i) {
            assert(protected_tx[i+1]==(i&1 ? -8388608 : 8388607));
            assert(tx[i]==(i&1 ? 0x7f800000 : 0x127fffff));
        }
    }
    EffectRoute r={.count=6,.active=active,.scratch=scratch,.split=3,.pre=1,.post=1,
                   .gain={128,128}};
    for (int b=0;b<=100;b+=25) {
        for (int i=0;i<32;++i) tx[i]=(i&1 ? -10000 : 10000)+i;
        r.position=r.target=b*65536/100;
        effect_chain_process(&r,tx,tx,16);
        for (int i=0;i<32;++i) {
            int x=(i&1 ? -10000 : 10000)+i+100;
            int value=(2*x-50)*(100-b)+(-x+25)*b;
            assert(tx[i]==3*((value+5000050)/100-50000)-10);
        }
        for (int i=0;i<6;++i) assert(probe[i][0]==1+b/25);
    }
    r.pre=r.post=0; r.split=0; r.count=1;
    probe[0][2]=0;
    for (int i=0;i<32;++i) tx[i]=(i&1) ? -67108864 : 67108863;
    r.position=r.target=32768;
    effect_chain_process(&r,tx,tx,16);
    for (int i=0;i<32;++i) assert(tx[i]==((i&1) ? -67108864 : 67108863));
    probe[0][1]=-1;
    r.position=0; r.target=65536;
    for (int j=0;j<16;++j) {
        for (int i=0;i<32;++i) tx[i]=(i&1) ? -65536 : 65536;
        effect_chain_process(&r,tx,tx,16);
        for (int i=0;i<32;++i) assert(tx[i]==(i&1 ? -1 : 1)*(65536-512*(j*16+i/2+1)));
    }
    r.position=r.target=0; r.align8=history;
    for (int i=0;i<32;++i) tx[i]=i+1;
    effect_chain_process(&r,tx,tx,16);
    for (int i=0;i<32;++i) assert(tx[i]==(i<16 ? 0 : i-15));
    // A nonzero dynamic declaration suspends NAM alignment. The existing
    // ring keeps the last eight frames for a gap-free return to zero.
    r.align_suspended=1;
    for (int i=0;i<32;++i) tx[i]=i+100;
    effect_chain_process(&r,tx,tx,16);
    for (int i=0;i<32;++i) assert(tx[i]==i+100);
    r.align_suspended=0;
    effect_chain_process(&r,tx,tx,8);
    for (int i=0;i<16;++i) assert(tx[i]==i+116);
}

static int split_model(const char *file)
{
    split_pcm();
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!store_mount());
    unsigned size=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,size,0));
    boot_with_presets(0);
    for (unsigned i=0;i<4;++i) assert(!chain_add(0,i));
    fx_selected=1;
    chain_panel_open();
    assert(chain_para_gesture(1,PARA_WAIT) && chain_para_gesture(0,PARA_LONG));
    while (chain_field!=CH_CREATE) chain_panel_turn(1);
    chain_panel_push();
    assert(chain_cursor==CH_SPLIT && fx_live.pre==1 && fx_live.mid==2 && fx_live.end==2);
    frame(12100,50);
    assert(!strcmp(glass[3][1].text,"Dry"));
    chain_panel_turn(1); assert(chain_cursor==1);
    chain_panel_turn(1); assert(chain_cursor==CH_INSERT+1);
    chain_panel_turn(1); assert(chain_cursor==CH_INSERT+2);
    assert(!chain_add(0,chain_cursor));
    FxInstance *b=fx_live.slot[2],*post=fx_live.slot[3];
    assert(fx_live.end==3 && b!=post && fx_live.slot[4]);
    chain_cursor=CH_MERGE;
    chain_panel_push();
    assert(chain_level==CH_BALANCE);
    GraphTiming *history=observing;
    unsigned opened=opens;
    for (int i=0;i<23;++i) chain_panel_turn(1);
    assert(route_balance(&fx_live)==73 && opens==opened && history==observing);
    chain_panel_push();
    llp_edit.midi[0]=(LlpMapping){2,53,2,0};
    slot_set_buttons(&llp_edit.slot[2],4);
    llp_edit.enabled[1]=4;
    for (unsigned commit=0;commit<2;++commit) {
        chain_para_gesture(1,PARA_WAIT);
        assert(chain_para_gesture(0,PARA_LONG) && chain_level==CH_POINT);
        chain_panel_push(); chain_panel_turn(1);
        assert(chain_level==CH_BOUNDARY && path_source(3)==2 && fx_live.slot[2]==b);
        frame(12200+100*commit,50);
        if (!commit) {chain_panel_back(); assert(fx_live.mid==2);}
        else chain_panel_push();
    }
    assert(fx_live.mid==3 && fx_live.end==4 && fx_live.slot[3]==b && fx_live.slot[2]==post);
    assert(assigned_slot(2)==3 && llp_edit.midi[0].slot==3 && llp_edit.enabled[1]==8);
    assert(!llp_save(0,0));
    LlpPreset copy;
    uint8_t bytes[LLP4_FILE_BYTES];
    llp_encode(bytes,sizeof bytes,&llp_edit);
    assert(!llp_decode(bytes,sizeof bytes,&copy) && copy.mix_code==74 && copy.mid==3);
    copy.mid=17; assert(!llp_valid(&copy));
    copy=llp_edit; copy.mix_code=102; assert(!llp_valid(&copy));
    assert(!chain_route(0) && !fx_live.parallel && fx_live.slot[3]==b);
    assert(!llp_apply(0) && fx_live.parallel && fx_live.pre==1 && fx_live.end==4 && fx_live.mix_code==74);
    assert(!llp_scene(1) && fx_live.enabled==8 && !llp_scene(0));
    uint8_t request[]={ED_STATE,1,0,0,0,8,0}, reply[132];
    unsigned n=0;
    assert(!editor_exchange(request,sizeof request,reply,&n) && n==132 && reply[18]==129 &&
           reply[19]>>3==1 && reply[23]>>3==3 && reply[24]>>3==4 && reply[52]==73);
    chain_cursor=CH_SPLIT;
    chain_para_gesture(1,PARA_WAIT);
    assert(chain_para_gesture(0,PARA_LONG) && chain_level==CH_POINT);
    chain_panel_push(); chain_panel_turn(1);
    assert(chain_choice==2 && fx_live.pre==1);
    chain_panel_back();
    assert(fx_live.pre==1);
    assert(!chain_split(1,2,3,4,73) && fx_live.slot[3]==b);
    assert(!chain_split(1,1,3,4,73) && fx_live.slot[3]==b);
    FxSetup previous=fx_live;
    assert(chain_split(1,1,5,4,50)==FX_BOUNDS && chain_merge(16)==FX_BOUNDS);
    assert(!memcmp(&previous,&fx_live,sizeof previous));
    // A legacy pair stays parallel even if both LLFX are missing.
    // The old single-ID form was always rendered as Serial.
    copy=(LlpPreset){.limit=80,.parallel=1};
    copy.slot[0].id=0x11223344;
    for (unsigned n=1;n<=2;++n) {
        if (n==2) copy.slot[1].id=0x22334455;
        FxSetup migrated={0};
        unsigned missing=0;
        assert(llp_valid(&copy) && !llp_stage(&copy,&migrated,&missing));
        assert(missing==(1u<<n)-1 && migrated.parallel==(n==2));
        assert(route_balance(&migrated)==50);
    }
    copy.slot[2].id=0x33445566;
    assert(!llp_valid(&copy));
    puts("PASS stereo Split/Merge, ramp, alignment, live gestures, move B, assignments, LLP and scene recall");
    return 0;
}
