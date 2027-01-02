// SPDX-License-Identifier: GPL-3.0-only
// Real descriptors and LCD code. The host model never executes PI32 code.
static unsigned menu_time;
static void menu_frame(const char *capture)
{
    menu_time+=300;
    panel_dirty=1;
    status_bar(78,DMA48_8,0,50,menu_time);
    unsigned pixels=ui_pixels;
    frame(menu_time,50);
    if (capture && !strcmp(capture,"dry-mix")) {
        assert(ui_pixels-pixels<=240*40*4);
        pixels=ui_pixels;
        frame(menu_time+1,50);
        assert(ui_pixels==pixels);
    }
    if (page!=SEQUENCE_VIEW) check_frame(menu_time+100,50);
    if (capture) {
        char file[128];
        snprintf(file,sizeof file,"build/host/%s.rgb565",capture);
        FILE *out=fopen(file,"wb");
        assert(out && fwrite(framebuffer,sizeof framebuffer,1,out)==1);
        fclose(out);
    }
}

static int test_tempo_migration(const char *before,const char *after)
{
    static uint8_t original[FX_CAPACITY], updated[FX_CAPACITY];
    unsigned n=read_file(before,original,sizeof original);
    unsigned size=read_file(after,updated,sizeof updated);
    assert(!fx_validate(original,n) && !fx_validate(updated,size));
    unsigned count=original[32], sync=count, division=count, rate=count, filter=count;
    assert(!fx_has_stable(original) && fx_has_stable(updated) && updated[32]==count+1);
    assert(fx_u32(original+12)==fx_u32(updated+12));
    for (unsigned i=0;i<count;++i) {
        const uint8_t *d=fx_param(updated,i);
        if (fx_control(original,i).unit==LLFX_UNIT_SYNC) sync=i;
        if (!memcmp(fx_param(updated,division),d,12)) rate=i;
        if (!strcmp((const char *)d,"FILTER")) filter=i;
        assert(!memcmp(fx_param(original,i)+20,d+20,2));
    }
    assert(sync<count && rate<count && sync!=rate);
    FxInstance old={.image=original}, fresh={.image=updated};
    for (unsigned i=0;i<count;++i) {
        FxControl c=fx_control(original,i);
        fx_put(original,old.value,i,c.initial);
    }
    FxControl free=fx_control(original,rate);
    unsigned free_value=free.initial==free.min ? free.max : free.min;
    fx_put(original,old.value,rate,free_value);
    if (filter<count) fx_put(original,old.value,filter,1);

    llp_empty_defaults(&llp_edit);
    fx_live.slot[0]=&old;
    fx_live.enabled=1;
    llp_edit.enabled[1]=0;
    llp_edit.enabled[2]=1;
    assert(!midi_map(0,0,sync,23,0,0,0));
    assert(!midi_map(1,0,rate,24,0,0,0));
    assert(!midi_map(2,0,MIDI_BYPASS,25,0,0,0));
    for (unsigned value=0;value<=18;++value) {
        fx_live.slot[0]=&old;
        fx_put(original,old.value,sync,value);
        LlpPreset saved=llp_edit;
        MicroRecord micro;
        llp_capture(&saved);
        micro_capture(&old,&micro);
        fx_live.slot[0]=&fresh;
        llp_restore_controls(&fresh,&saved,0);
        for (unsigned i=0;i<count;++i)
            assert(fx_get(&fresh,i)==(i==sync ? !!value : fx_get(&old,i)));
        assert(fx_get(&fresh,division)==(value ? value : 1));
        assert(!micro_check(&fresh,&micro));
        const uint8_t *layout=micro_legacy_layout(updated,&micro);
        assert(layout && micro_control(&fresh,&micro,layout,rate)==free_value);
        assert(micro_control(&fresh,&micro,layout,division)==(value ? value : 1));
        assert(micro_control(&fresh,&micro,layout,sync)==!!value);

        llp_capture(&saved);
        assert(saved.slot[0].reserved[0]==(fx_wide(updated) ? 'Y' : 'S'));
        assert(saved.enabled[0]==1 && saved.enabled[1]==0 && saved.enabled[2]==1);
        assert(midi_field(&saved.midi[0])==sync && midi_field(&saved.midi[1])==rate);
        assert(midi_field(&saved.midi[2])==MIDI_BYPASS);
        memset(fresh.value,0,sizeof fresh.value);
        llp_restore_controls(&fresh,&saved,0);
        assert(fx_get(&fresh,rate)==free_value && fx_get(&fresh,sync)==!!value);
        assert(fx_get(&fresh,division)==(value ? value : 1));
    }

    const uint8_t *fields=fx_ui(updated)+ui_header(fx_ui(updated));
    assert(fields[2*rate]==fields[2*division] && fields[2*sync]==UI_SETUP);
    fx_put(updated,fresh.value,division,4);
    unsigned position=0;
    for (unsigned repeat=0;repeat<6;++repeat) {
        unsigned value=repeat%2;
        fx_put(updated,fresh.value,sync,value);
        FxMenu menu;
        fx_menu=fields[2*rate];
        fx_field=value ? division : rate;
        fx_menu_build(&menu,&fresh);
        assert(menu.items[menu.cursor]==fx_field && fx_writable(&fresh,fx_field));
        if (!repeat) position=menu.cursor;
        else assert(menu.cursor==position);
        assert(fx_get(&fresh,rate)==free_value && fx_get(&fresh,division)==4);
        assert(fx_field_visible(&fresh,rate)!=fx_field_visible(&fresh,division));
    }
    if (filter<count) {
        fx_put(updated,fresh.value,filter,0);
        assert(!fx_field_visible(&fresh,rate) && !fx_field_visible(&fresh,division));
    }
    assert(!midi_arm(LEARN_TARGET,0,division) && !llp_bind(27));
    assert(llp_edit.midi[3].used==2 && midi_field(&llp_edit.midi[3])==division);
    const unsigned bpms[]={30,60,120,180,250};
    for (unsigned j=0;j<sizeof bpms/sizeof bpms[0];++j) {
        unsigned bpm=bpms[j], interval=(60000+bpm/2)/bpm;
        assert(!llp_set_midi_bpm(0));
        tap_reset();
        tempo_tap(3000);
        tempo_tap(3000+interval);
        assert(llfx_master_bpm(fresh.value)==bpm);
        assert(!llp_set_bpm(90) && !llp_set_midi_bpm(1));
        memset(&tempo_clock,0,sizeof tempo_clock);
        for (unsigned tick=0;tick<=24;++tick) {
            unsigned ms=3000+tick*interval/24;
            tempo_clock_tick(ms,ms);
        }
        assert(llfx_master_bpm(fresh.value)==bpm);
        for (unsigned i=1;i<=18;++i) {
            assert(llfx_tempo_frames(bpm,i)==samples_per_tick*divisions[i].ticks);
            assert(llfx_tempo_hz(bpm,i)==bpm*divisions[i].hz_per_bpm);
        }
        assert(fx_get(&fresh,sync)==1 && fx_get(&fresh,division)==4);
    }
    printf("PASS %s: 18 divisions and OFF, LLP, micro presets, MIDI, scenes, panel and clock\n",updated+40);
    return 0;
}

static int test_effect_menu(int count,char **files)
{
    for (int j=0;j<count;++j) {
        unsigned n=read_file(files[j],fx_transfer,sizeof fx_transfer);
        if (fx_validate(fx_transfer,n)) {fprintf(stderr,"Rejected %s\n",files[j]);return 1;}
        FxInstance *inst=fx_instances;
        memset(inst,0,sizeof *inst);
        inst->image=fx_transfer;
        inst->state=fx_state_pool;
        inst->category=llfx_category(fx_transfer+40);
        inst->foot_cc=fx_foot_fields(fx_transfer);
        fx_live.slot[0]=inst;
        fx_live.enabled=1;
        unsigned total=fx_transfer[32];
        for (unsigned k=0;k<total;++k) {
            FxControl c=fx_control(fx_transfer,k);
            fx_put(fx_transfer,inst->value,k,c.initial);
            if (c.unit==LLFX_UNIT_SYNC) inst->sync_field=k+1;
        }
        inst->crc=fx_u32(fx_transfer+n-4);
        if (getenv("LLFX_WIRE")) {
            uint8_t cmd[128], reply[STORE_REPLY_BYTES];
            if (fx_u32(fx_transfer+12)==0x5054534d) fx_put(fx_transfer,inst->value,0,2);
            int length;
            while ((length=getchar())>0) {
                unsigned size=0;
                assert(length<=128 && fread(cmd,1,length,stdin)==(size_t)length);
                ota_wr32(cmd+7,editor_revision());
                if (cmd[0]==ED_SLOT && cmd[12]==3)
                    assert(!editor_slot_values(0,cmd[11],NULL,reply,&size));
                else if (cmd[0]==ED_SLOT && cmd[12]==5) {
                    // This is the shared USB and BLE request handler.
                    size=store_catalog_result(cmd,length,reply);
                    assert(size>=8 && !memcmp(cmd,reply,7) && !reply[7]);
                    size-=8;
                    memmove(reply,reply+8,size);
                } else {
                    assert(cmd[0]==ED_SLOT || cmd[0]==ED_CHOICES || cmd[0]==ED_EDIT);
                    assert(!editor_exchange(cmd,length,reply,&size));
                }
                putchar(size);
                fwrite(reply,1,size,stdout);
                fflush(stdout);
            }
            return 0;
        }
        panel_effect_open(0);
        FxMenu view;
        fx_menu_build(&view,inst);
        const uint8_t *u=fx_ui(fx_transfer);
        int tree=u && (u[0]&UI_TREE);
        if (tree) assert(view.items[view.setup]==total && view.count-view.setup<=total+1);
        else assert(view.count && view.items[view.count-1]==total);
        unsigned initial=fx_field;
        char filename[32];
        snprintf(filename,sizeof filename,"menu-%08x",(unsigned)fx_u32(fx_transfer+12));
        menu_frame(getenv("LLFX_CAPTURE") ? filename : NULL);
        assert(row_y[2]==80 && row_y[6]==240);
        if (fx_field<total && fx_step_index(inst,fx_field)<0 && fx_writable(inst,fx_field)) {
            FxControl c=fx_view_control(inst,fx_field);
            if (c.min<c.max) {
                unsigned v=fx_get(inst,fx_field);
                panel_adjust(v==c.max ? -1 : 1,ENC_PARA);
                assert(fx_get(inst,fx_field)!=v);
                fx_put(inst->image,inst->value,fx_field,v);
            }
        }
        for (unsigned k=0;k<view.count;++k) {
            assert(fx_field==view.items[k]);
            if (k%4==0 || k==view.setup) menu_frame(NULL);
            if (fx_field>FX_BACK) {
                unsigned item=fx_field;
                panel_push();
                assert(fx_field==FX_BACK && fx_menu);
                menu_frame(NULL);
                assert(!strcmp(glass[2][0].text,"< BACK"));
                panel_effect_turn(-1,0);
                menu_frame(NULL);
                panel_effect_turn(1,0);
                panel_push();
                assert(fx_field==item && !fx_menu);
                panel_push(); panel_effect_turn(1,0);
                if (page==SEQUENCE_VIEW) seq_exit();
                chain_panel_back();
                assert(page==FX_VIEW && fx_field==item && !fx_menu);
            }
            if (k==view.graph) {
                assert(page==SEQUENCE_VIEW && seq_current() && !seq.cursor);
                for (unsigned j=1;j<seq.length;++j) {
                    panel_adjust(1,0);
                    assert(page==SEQUENCE_VIEW && seq.cursor==j);
                }
            }
            panel_adjust(1,0);
        }
        assert(fx_field==initial);
        if (!tree && view.count>FX_ROWS) {
            for (unsigned k=1;k<view.count;k++) {
                panel_effect_turn(1,0);
                menu_frame(NULL);
                assert(fx_top[0]==(k<FX_ROWS ? 0 : k+1-FX_ROWS));
            }
            for (unsigned k=view.count-1;k>0;k--) {
                panel_effect_turn(-1,0);
                menu_frame(NULL);
                assert(fx_top[0]==(k-1<view.count-FX_ROWS ? k-1 : view.count-FX_ROWS));
            }
        }
        if (fx_u32(fx_transfer+12)==0x4449434f) {
            assert(tree && view.setup==9 && view.items[5]==6 && !fx_field_visible(inst,5));
            panel_effect_turn(4,0);
            assert(fx_field==4);
            panel_adjust(1,ENC_PARA);
            fx_menu_build(&view,inst);
            assert(view.setup==10 && view.items[5]==5 && fx_get(inst,5)==18);
            panel_effect_turn(1,0);
            panel_adjust(1,ENC_PARA);
            assert(fx_get(inst,5)==19);
            assert(!midi_arm(LEARN_TARGET,0,5));
            llp_midi(0x0000b00b | (27<<16));
            assert(!llp_learning && midi_field(&llp_edit.midi[0])==5);
            panel_effect_turn(-1,0);
            panel_adjust(-1,ENC_PARA);
            fx_menu_build(&view,inst);
            assert(view.setup==9 && view.items[5]==6 && fx_get(inst,5)==19);
            panel_adjust(1,ENC_PARA);
            llp_midi(0x7f00b00b | (27<<16));
            assert(fx_get(inst,5)==36 && fx_get(inst,6)==45);
            midi_remove(0);
        }
        if (tree && fx_u32(fx_transfer+12)==0x55495233) {
            assert(total==3 && view.setup==4);
            panel_effect_turn(3,0); panel_push();
            assert(fx_menu==1 && fx_field==FX_BACK);
            panel_effect_turn(1,0); panel_push();
            assert(page==FX_EDIT && fx_field==0);
            panel_turn(1); panel_push(); menu_frame(NULL);
            assert(page==FX_VIEW && fx_field==0 && fx_menu==1 && fx_get(inst,0)==22);
            panel_effect_turn(1,0); panel_push(); panel_turn(1); panel_push();
            assert(fx_field==2 && fx_get(inst,2)==2 && fx_view_control(inst,0).max==40);
            panel_effect_turn(-2,0); panel_push();
            assert(!fx_menu && fx_field==FX_BACK+1);
            panel_effect_turn(-3,0);
            assert(!fx_field && fx_display_value(inst,0)==22);
            fx_put(inst->image,inst->value,1,0);
            fx_menu_build(&view,inst);
            assert(view.setup==3 && !fx_writable(inst,2));
            fx_menu=1;
            fx_menu_build(&view,inst);
            assert(view.count==3 && view.items[1]==2 && view.items[2]==1);
            uint8_t *r=(uint8_t *)u+UI_HEADER+6+UI_SECTION;
            for (unsigned k=0;k<12;k++) {
                unsigned saved=r[k];
                r[k]=255;
                ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
                assert(fx_validate(fx_transfer,n)==FX_FORMAT);
                r[k]=saved;
            }
            ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
        }
        if (tree && fx_u32(fx_transfer+12)==0x55564231) {
            for (unsigned sync=0;sync<=1;++sync) {
                fx_put(inst->image,inst->value,10,sync);
                panel_effect_open(0);
                fx_menu_build(&view,inst);
                // foot_midi appends two host controls after SYNC and LATCH.
                assert(total==14 && !strcmp((char *)fx_param(inst->image,12),"FOOT SOURCE"));
                assert(!strcmp((char *)fx_param(inst->image,13),"FOOT CC"));
                uint16_t order[]={sync ? 8 : 0,1,2,3,4,5,sync ? 9 : 6,7,14,10,11,12,13};
                assert(view.setup==8 && view.count==13 && !memcmp(view.items,order,sizeof order));
                for (unsigned bank=0;bank<2;++bank) {
                    if (bank) panel_effect_turn(7,0);
                    menu_frame(NULL);
                    for (unsigned k=0;k<4;++k)
                        assert(!strcmp(glass[2+k][0].text,(char *)fx_param(inst->image,order[4*bank+k])));
                }
                panel_effect_turn(1,0); menu_frame(NULL);
                assert(!strcmp(glass[1][0].text,"SETUP") && !strcmp(glass[2][0].text,"SCENE A"));
            }
            // Hidden free rates and divisions share LCD labels but separate stable coordinates.
            LlpPreset preset={0};
            const unsigned fields[]={0,6,8,9,10,11};
            const unsigned values[]={31,96,7,5,1,0};
            for (unsigned j=0;j<6;++j) fx_put(inst->image,inst->value,fields[j],values[j]);
            llp_capture(&preset);
            assert(preset.slot[0].id==0x55564231 && preset.slot[0].reserved[0]=='S');
            memset(inst->value,0,FX_CONTROL_BYTES);
            llp_restore_controls(inst,&preset,0);
            for (unsigned j=0;j<6;++j) assert(fx_get(inst,fields[j])==values[j]);
            fx_put(inst->image,inst->value,10,0);
        }
        if (tree && fx_u32(fx_transfer+12)==0x43505253) {
            panel_effect_turn(3,0); menu_frame(NULL);
            assert(!fx_top[0]);
            panel_effect_turn(1,0); menu_frame("dry-mix");
            assert(fx_top[0]==1 && !strcmp(glass[5][0].text,"DRY MIX"));
            assert(!strcmp(glass[2][0].text,"ATTACK"));
            panel_effect_turn(1,0); menu_frame(NULL);
            assert(!strcmp(glass[1][0].text,"SETUP") && !*glass[3][0].text);
            panel_effect_turn(-1,0); menu_frame(NULL);
            assert(fx_top[0]==1 && !strcmp(glass[5][0].text,"DRY MIX"));
            panel_effect_turn(-3,0); menu_frame(NULL);
            assert(fx_top[0]==1);
            panel_effect_turn(-1,0); menu_frame(NULL);
            assert(!fx_top[0]);
        }
        if (tree && fx_u32(fx_transfer+12)==0x5254414d) {
            fx_menu=1; fx_field=FX_BACK; // Open EQ when replacing the previous module.
            fx_menu_build(&view,inst);
            assert(!fx_menu && fx_field==initial && view.setup==9);
            panel_effect_turn(4,0); menu_frame("ritmik-eq");
            assert(fx_top[0]==1 && !strcmp(glass[5][0].text,"BASS"));
            for (unsigned k=2;k<=5;++k) {
                panel_effect_turn(1,0);
                menu_frame(k==5 ? "ritmik-last" : NULL);
                assert(fx_top[0]==k);
            }
        }
        if (tree && fx_u32(fx_transfer+12)==0x4348454e) {
            menu_frame("chorus");
            assert(view.setup==5 && !strcmp(glass[4][0].text,"WAVE"));
            assert(glass[0][0].width==240);
            panel_effect_turn(4,0);
            menu_frame(NULL);
            assert(!strcmp(glass[5][0].text,"MORE"));
            panel_push();
            menu_frame("more");
            panel_effect_turn(4,0); menu_frame(NULL);
            assert(fx_top[fx_menu]==1);
            panel_effect_turn(-4,0); menu_frame(NULL);
            assert(!strcmp(glass[2][0].text,"< BACK"));
            panel_push();
            panel_effect_turn(1,0);
            menu_frame("setup");
            assert(!strcmp(glass[1][0].text,"SETUP"));
            assert(!strcmp(glass[3][0].text,"SYNC") && !*glass[4][0].text);
        }
        if (tree && fx_u32(fx_transfer+12)==0x5054534d) {
            fx_put(fx_transfer,inst->value,0,2);
            fx_menu_build(&view,inst);
            assert(view.graph<view.setup);
            panel_adjust((int)view.graph-(int)view.cursor,0);
            assert(page==SEQUENCE_VIEW && fx_field==fx_seq_ref(inst,4)-1);
            menu_frame("sequence");
            panel_adjust(-1,ENC_PARA);
            menu_frame("seq-held");
            fx_put(fx_transfer,inst->value,0,0);
            assert(!seq_current() && page==FX_VIEW);
            menu_frame(NULL);
            assert(fx_field_visible(inst,fx_field));
        }
        if (tree && fx_u32(fx_transfer+12)==0x5354524b) {
            menu_frame("streckwerk");
            panel_effect_turn(5,0);
            panel_effect_turn(-2,0);
            unsigned parent=fx_field;
            assert(fx_top[0]==2 && parent>FX_BACK);
            panel_push(); menu_frame(NULL);
            assert(fx_menu && fx_field==FX_BACK);
            panel_effect_turn(-1,0); menu_frame(NULL);
            panel_effect_turn(1,0); panel_push(); menu_frame(NULL);
            assert(!fx_menu && fx_field==parent && fx_top[0]==2);
            assert(!strcmp(glass[3][0].text,"TEXTURE"));
            for (unsigned k=0;k<total;k++) {
                const char *label=(const char *)fx_param(fx_transfer,k);
                if (!strcmp(label,"PEDAL HOLD") || !strcmp(label,"RETRIG RATE")) fx_put(fx_transfer,inst->value,k,1);
            }
            fx_menu_build(&view,inst);
            uint16_t setup_order[]={24,14,16,15,12,22,23};
            assert(total==24 && view.count-view.setup==7);
            assert(!memcmp(view.items+view.setup,setup_order,sizeof setup_order));
            assert(!strcmp((char *)fx_param(inst->image,22),"FOOT SOURCE"));
            assert(!strcmp((char *)fx_param(inst->image,23),"FOOT CC"));
            fx_field=view.items[view.setup]; menu_frame("setup1");
            panel_effect_turn(4,0); menu_frame("setup2");
            assert(!strcmp(glass[5][0].text,"HOLD MODE"));
            assert(!strcmp(glass[2][0].text,"SYNC"));
            panel_effect_turn(-1,0);
            unsigned foot=fx_field;
            fx_put(fx_transfer,inst->value,view.items[view.setup+2],0);
            menu_frame(NULL);
            fx_menu_build(&view,inst);
            assert(fx_field!=foot && view.cursor>=view.first && view.cursor<view.end);
            // The two extra foot controls keep this window full when
            // FOOT MODE disappears. Scroll back one row to SCENE A.
            assert(view.count-view.setup==6 && view.first==view.setup+1);
            assert(view.cursor==view.first && !strcmp(glass[2][0].text,"SYNC"));
            panel_effect_turn(-1,0); menu_frame(NULL);
            fx_menu_build(&view,inst);
            assert(view.first==view.setup && !strcmp(glass[1][0].text,"SETUP"));
            assert(!strcmp(glass[2][0].text,"SCENE A"));
        }
        for (unsigned k=0;k<total;++k) if (tree && fx_control(fx_transfer,k).unit==LLFX_UNIT_TAILS) {
            assert(u[ui_header(u)+2*k]==UI_SETUP);
            fx_put(fx_transfer,inst->value,k,0);
            assert(!fx_tails_on(inst));
            LlpPreset saved=llp_edit;
            llp_capture(&saved);
            fx_put(fx_transfer,inst->value,k,1);
            assert(fx_tails_on(inst));
            llp_restore_controls(inst,&saved,0);
            assert(!fx_tails_on(inst));
        }
    }
    printf("PASS %d LLFX through loader, panel, controls and cold redraw\n",count);
    return 0;
}

// Presentation-only LMD1 entries all have zero coordinates. Replacing an
// installed package must still preserve distinct values in the active slot.
static int test_menu_update(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(fx_transfer[32]==4 && !fx_metadata_control(fx_transfer,0)[1]);
    --fx_transfer[16];
    ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
    assert(!fx_install(fx_transfer,n,0,0));
    FxInstance *old=fx_live.slot[0];
    for (unsigned i=0;i<4;i++) fx_put(old->image,old->value,i,10+i);
    assert(read_file(file,fx_transfer,sizeof fx_transfer)==n);
    assert(!fx_install(fx_transfer,n,0,0));
    for (unsigned i=0;i<4;i++) assert(fx_get(fx_live.slot[0],i)==10+i);
    puts("PASS active KENTAUR upgrade with distinct presentation-only controls");
    return 0;
}

// Capture the production renderer on a populated pedal, including transitions.
static int test_chain_screens(char **files)
{
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!store_mount());
    for (unsigned i=0;i<2;++i) {
        unsigned size=read_file(files[i],fx_transfer,sizeof fx_transfer);
        assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,size,0));
    }
    boot_with_presets(0);
    assert(!llp_new());
    assert(!chain_add(0,0) && !chain_add(1,1));
    assert(!rename_preset((const uint8_t *)"Glass Echo",10));
    assert(!llp_save(0,1));
    panel_default_page();
    assert(page==CHAIN_VIEW && chain_cursor==CH_TITLE);
    menu_frame("ui-chain");
    model_ext_ready=1;
    menu_frame("ui-chain-midi");
    for (unsigned s=0;s<4;++s) {
        const char *names[]={"ui-scene-a","ui-scene-b","ui-scene-c","ui-scene-d"};
        assert(!llp_scene(s));
        menu_frame(names[s]);
        for (unsigned i=0;i<4;++i) {
            assert(framebuffer[11][11+i*16]==(i==s ? llp_edit.scene_color[s] : UI_TRACK));
            assert(framebuffer[11][4+i*16]==(i==s ? llp_edit.scene_color[s] : BLK));
        }
        unsigned pixels=ui_pixels;
        status_bar(78,DMA48_8,0,50,menu_time+1);
        assert(ui_pixels==pixels);
    }
    memcpy(reference_frame,framebuffer,sizeof framebuffer);
    status_bar(78,DMA48_8,1,50,menu_time+1);
    assert(memcmp(reference_frame,framebuffer,sizeof framebuffer));
    status_bar(78,DMA48_8,0,50,menu_time+2);
    assert(!memcmp(reference_frame,framebuffer,sizeof framebuffer));
    assert(!fx_toggle(0));
    menu_frame("ui-chain-dirty");
    assert(framebuffer[11][187]==RED && framebuffer[11][66]==BLK);
    panel_effect_open(0);
    menu_frame("ui-fx-dirty");
    assert(framebuffer[11][187]==RED && framebuffer[11][116]==BLK);
    memcpy(reference_frame,framebuffer,sizeof framebuffer);
    status_bar(78,DMA48_8,1,50,menu_time+1);
    status_bar(78,DMA48_8,0,50,menu_time+2);
    assert(!memcmp(reference_frame,framebuffer,sizeof framebuffer));
    assert(!fx_toggle(0));
    menu_frame(NULL);
    assert(framebuffer[11][187]==BLK);
    panel_home();
    assert(!llp_scene(0));
    model_ext_ready=0;
    assert(!editor_action(ED_TEMP,NULL,0) && llp_active==LLP_TEMP);
    menu_frame("ui-editor-empty");
    assert(!llp_apply(0));
    menu_frame(NULL);
    chain_panel_turn(1);
    assert(chain_cursor==0);
    menu_frame("ui-serial");
    live_mode=1; panel_home();
    menu_frame("ui-live");
    assert(!editor_action(ED_PANEL,(uint8_t[]){0,1},2));
    page=SETTINGS_GROUP; setup_group=GLOBAL_GROUP;
    for (setup_cursor=0;setup_item(setup_cursor)->field!=GLOBAL_FSW ||
         setup_item(setup_cursor)->service!=GLOBAL_PICK;++setup_cursor)
        assert(setup_cursor+1<setup_count());
    assert(setup_item(setup_cursor)->field==GLOBAL_FSW && !live_fsw);
    panel_push(); panel_turn(1); panel_push();
    assert(live_fsw && page==SETTINGS_GROUP);
    menu_frame("ui-global-fsw");
    panel_push(); panel_turn(1);
    menu_frame("ui-fsw-ext");
    panel_push();
    assert(live_fsw==2);
    panel_turn(1);
    assert(setup_item(setup_cursor)->field==GLOBAL_RECALL && !recall_last);
    menu_frame("ui-global-recall");
    panel_push(); panel_turn(1); panel_push();
    assert(recall_last && page==SETTINGS_GROUP);
    assert(!set_panel_option(GLOBAL_RECALL,0));
    model_ext_ready=1;
    panel_home();
    menu_frame("ui-live-midi");
    model_ext_ready=0;
    menu_frame("ui-live-disconnected");
    assert(!set_panel_option(GLOBAL_FSW,1));
    menu_frame("ui-live-presets");
    assert(!set_panel_option(GLOBAL_FSW,0) && !prefs_save(logo_enabled,0));
    live_mode=0; panel_home();
    double_home();
    assert(page==LLP_VIEW && llp_field==LLP_SAVE);
    menu_frame("ui-presets");
    for (int i=0;i<3;++i) llp_panel_turn(1,0);
    assert(llp_field==LLP_SAVE_AS && !llp_panel_push());
    menu_frame("ui-save-as");
    assert(!llp_panel_push());
    menu_frame("ui-save-copy");
    panel_home();
    replace_from_chain(0);
    direct_push(); direct_push();
    assert(page==CONFIRM_VIEW && confirm_kind==ASK_REPLACE && confirm_choice==1);
    menu_frame("ui-replace");
    panel_home();
    assert(!create_split(0));
    chain_cursor=0;
    menu_frame("ui-parallel");
    assert(!chain_add(0,CH_INSERT+1) && !chain_add(0,CH_INSERT+2));
    chain_panel_open();
    assert(fx_live.mid==2 && fx_live.end==4);
    menu_frame("ui-pairs");
    chain_cursor=CH_SPLIT;
    menu_frame("ui-split");
    chain_cursor=CH_MERGE;
    menu_frame("ui-merge");
    chain_panel_push();
    for (int i=0;i<12;++i) chain_panel_turn(-1);
    menu_frame("ui-balance");
    return 0;
}

static void pick_amp(unsigned at)
{
    chain_panel_open();
    chain_cursor=at;
    chain_library();
    chain_choice=LLFX_CAT_AMP;
    chain_panel_push();
    assert(!picking_category);
    chain_panel_push();
    assert(fx_live.slot[fx_selected] && fx_live.slot[fx_selected]->category==LLFX_CAT_AMP);
}

static int test_cabinet_offer(char **files)
{
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!store_mount());
    for (unsigned i=0;i<2;++i) {
        unsigned size=read_file(files[i],fx_transfer,sizeof fx_transfer);
        assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,size,0));
    }
    boot_with_presets(0);
    assert(!llp_new());
    pick_amp(0);
    assert(page==CONFIRM_VIEW && confirm_kind==ASK_CABINET && confirm_choice);
    menu_frame("ui-add-cabinet");
    panel_turn(1);
    assert(!confirm_choice);
    menu_frame("ui-no-cabinet");
    panel_push();
    assert(page==CHAIN_VIEW && chain_level==CH_BLOCKS && chain_count()==1);
    assert(!llp_new());
    panel_home(); shortcut_tap(1);
    panel_push(); panel_push(); panel_push();
    assert(page==CONFIRM_VIEW && confirm_origin==FX_VIEW);
    chain_panel_back();
    assert(page==FX_VIEW && chain_count()==1);
    assert(!llp_new());
    pick_amp(0);
    panel_push();
    assert(chain_count()==2 && fx_live.slot[1]->category==LLFX_CAT_CAB);
    assert(!fx_toggle(1) && !(fx_live.enabled&2));
    assert(!chain_remove(0));
    pick_amp(1);
    assert(page!=CONFIRM_VIEW && fx_live.slot[2]->category==LLFX_CAT_CAB && !(fx_live.enabled&4));
    for (unsigned part=1;part<=2;++part) {
        assert(!llp_new() && !chain_route(1));
        pick_amp(CH_INSERT+part);
        assert(page==CONFIRM_VIEW);
        panel_push();
        assert(chain_count()==2 && fx_selected && route_part(fx_selected)==part);
        assert(route_part(fx_selected-1)==part && fx_live.slot[fx_selected-1]->category==LLFX_CAT_AMP);
        assert(fx_live.slot[fx_selected]->category==LLFX_CAT_CAB);
    }
    assert(!llp_new());
    pick_amp(15);
    assert(page==CONFIRM_VIEW);
    panel_push();
    assert(fx_live.slot[14]->category==LLFX_CAT_AMP && fx_live.slot[15]->category==LLFX_CAT_CAB);
    assert(!llp_new());
    uint8_t add[9]={0};
    memcpy(add,&library.entries[0].id,4);
    memcpy(add+4,&library.entries[0].generation,4);
    assert(!editor_action(ED_ADD,add,sizeof add) && page!=CONFIRM_VIEW);
    const uint8_t *native=fx_live.slot[0]->image;
    read_file("web/modules/pedal-effects-v1/NAM-DUAL.llfx",fx_transfer,sizeof fx_transfer);
    assert(fx_nam(fx_transfer));
    fx_live.slot[0]->image=fx_transfer;
    offer_cabinet();
    assert(page!=CONFIRM_VIEW);
    fx_live.slot[0]->image=native;
    llp_missing=0xfffe;
    offer_cabinet();
    assert(page!=CONFIRM_VIEW);
    llp_missing=0;
    store_damaged[1]=1;
    offer_cabinet();
    assert(page!=CONFIRM_VIEW);
    store_damaged[1]=0;
    assert(!llp_new());
    pick_amp(0);
    assert(page==CONFIRM_VIEW);
    store_damaged[1]=1;
    assert(confirm_push()!=FX_OK && chain_count()==1 && chain_message);
    puts("PASS panel CABINET offer, NAM, Home/No/Yes, bypass, serial, both lanes, full, missing, rejected and editor add");
    return 0;
}
