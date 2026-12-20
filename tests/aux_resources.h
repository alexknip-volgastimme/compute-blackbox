// SPDX-License-Identifier: GPL-3.0-only
static unsigned aux_frames_seen;
static void aux_probe(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)state;
    const LlfxAuxAudio *port=llfx_aux(p);
    assert(port);
    for (unsigned i=0;i<frames;++i) {
        unsigned n=aux_frames_seen++;
        if (port->send) {
            port->send[2*i]=(123+(int)n)*256;
            port->send[2*i+1]=-(321+(int)n)*256;
        }
        if (port->input) {
            assert(port->input[2*i]==(1000+(int)n)*256);
            assert(port->input[2*i+1]==-(2000+(int)n)*256);
            pcm[2*i]=port->input[2*i];
            pcm[2*i+1]=port->input[2*i+1];
        }
    }
}

static void aux_transfer_test(FxInstance *inst)
{
    LlfxProcess *saved=inst->process;
    fm1_irq_off(); // Drive ALNK explicitly in this test.
    inst->process=aux_probe;
    int32_t rx[256]={0}, tx[256];
    Master master={.position=50,.target=GAIN_ONE,.gain=GAIN_ONE};
    for (unsigned mode=0;mode<3;++mode) {
        fx_put(inst->image,inst->value,0,mode);
        for (unsigned frames=8;frames<=128;frames*=2) {
            usb_stream_set(&usb_audio.capture,48000,1);
            usb_stream_set(&usb_audio.playback,48000,1);
            adaptive_services=LOAD_IN|LOAD_OUT;
            // Publish a slice to request the route change, then simulate the
            // TIMER5 re-prime. Distinct signed samples detect repeated reads.
            aux_frames_seen=0;
            m3_transfer(&master,rx,tx,16);
            usb_stream_set(&usb_audio.capture,48000,1);
            usb_stream_set(&usb_audio.playback,48000,1);
            usb_audio.playback.playing=usb_audio.capture.playing=1;
            for (unsigned i=0;i<frames;++i)
                usb_audio.playback.ready[i]=(1000+i) | ((0u-2000-i)<<16);
            usb_audio.playback.produced=frames;
            aux_frames_seen=0;
            m3_transfer(&master,rx,tx,frames*2);
            assert(aux_frames_seen==frames && usb_audio.playback.consumed==frames &&
                   usb_audio.capture.write==frames);
            for (unsigned i=0;i<frames;++i) {
                unsigned expected=mode==2 ? 0 : (123+i) | ((0u-321-i)<<16);
                assert(usb_audio.capture.samples[i]==expected);
            }
        }
    }
    inst->process=saved;
    adaptive_services=0;
    usb_stream_set(&usb_audio.capture,48000,0);
    usb_stream_set(&usb_audio.playback,48000,0);
    fm1_irq_on();
}
static int test_aux_resources(const char *file)
{
    UsbStream stream={0};
    uint32_t samples[8];
    usb_stream_set(&stream,48000,1);
    stream.playing=1;
    stream.recover=1;
    assert(!usb_take_ready(&stream,samples,8) && !stream.underruns);
    usb_stream_set(&stream,48000,1);
    stream.playing=1;
    assert(!usb_take_ready(&stream,samples,8) && stream.recover && stream.underruns==1);
    static uint8_t bytes[8192];
    unsigned n=read_file(file,bytes,sizeof bytes);
    assert(!fx_install(bytes,n,0,0));
    FxInstance *original=fx_live.slot[0];
    assert(fx_aux_routes()==3);
    for (unsigned mode=1;mode<=2;++mode) {
        fx_put(original->image,original->value,0,mode);
        assert(fx_aux_routes()==mode);
    }
    aux_transfer_test(original);
    assert(!chain_split(1,0,0,1,77));
    aux_transfer_test(original);
    assert(!chain_route(0));
    ++bytes[16]; // same stable ID, different implementation
    uint32_t crc=fx_crc32(bytes,n-4);
    memcpy(bytes+n-4,&crc,4);
    assert(fx_install(bytes,n,1,1)==FX_INSTANCE_LIMIT);
    assert(!fx_toggle(0) && !fx_aux_routes());
    assert(fx_install(bytes,n,1,0)==FX_INSTANCE_LIMIT);
    assert(fx_live.slot[0]==original && !fx_live.slot[1]);
    ++bytes[12]; // distinct module, same endpoints
    crc=fx_crc32(bytes,n-4);
    memcpy(bytes+n-4,&crc,4);
    assert(!fx_toggle(0));
    assert(fx_install(bytes,n,1,1)==FX_AUX_BUSY);
    assert(!fx_toggle(0) && !fx_install(bytes,n,1,1));
    assert(fx_toggle(0)==FX_AUX_BUSY);
    assert(!chain_remove(1) && !fx_aux_routes());
    assert(!chain_remove(0));
    assert(!fx_install(bytes,n,1,0));
    puts("PASS AUX graph ownership, mode selection, bypass, parallel, instance version and rollback");
    return 0;
}
