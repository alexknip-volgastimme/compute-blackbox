// SPDX-License-Identifier: GPL-3.0-only
#define llfx_process raw_probe_process
#include "fixtures/raw-input/probe.c"
#undef llfx_process

static const int32_t *probe_rx;
static unsigned raw_probe_frames[2], probe_calls[2], probe_in_gate;
static FxInstance *probe_instances[2];

static void raw_probe_observe(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    if (!probe_rx) { raw_probe_process(state,p,pcm,frames); return; }
    unsigned slot=p==probe_instances[0]->value ? 0 : 1;
    assert(p==probe_instances[slot]->value);
    unsigned offset=raw_probe_frames[slot];
    const int32_t *raw=llfx_raw_input(p);
    assert(raw==probe_rx+2*offset && pcm!=raw);
    assert(llfx_raw_input_frames(p,frames)==frames && frames<=EFFECT_FRAMES);
    if (probe_in_gate)
        for (unsigned i=0;i<2*frames;++i) assert(!pcm[i]);
    raw_probe_process(state,p,pcm,frames);
    raw_probe_frames[slot]+=frames;
    ++probe_calls[slot];
}

static void probe_block(unsigned frames,unsigned mask,int inspect_gate,int passthrough)
{
    int32_t rx[MAX_FRAMES*2], tx[MAX_FRAMES*2];
    for (unsigned i=0;i<2*frames;++i)
        rx[i]=(int32_t)(0xa5000000u | ((i*1023u-10000u)&0xffffffu));
    memset(raw_probe_frames,0,sizeof raw_probe_frames);
    memset(probe_calls,0,sizeof probe_calls);
    probe_rx=rx;
    probe_in_gate=inspect_gate;
    scene_arm=scene_left=0;
    Master unity={.position=50,.target=GAIN_ONE,.gain=GAIN_ONE};
    // This call models an IRQ. Timer reads inside LLFX must not inject a
    // second modeled ALNK callback into the explicitly supplied RX block.
    fm1_irq_off();
    m3_transfer(&unity,rx,tx,2*frames);
    probe_rx=NULL;
    fm1_irq_on();
    assert(!raw_input_slice);
    for (unsigned i=0;i<2;++i) {
        assert(raw_probe_frames[i]==((mask&(1u<<i)) ? frames : 0));
        assert(probe_calls[i]==((mask&(1u<<i)) ? (frames+EFFECT_FRAMES-1)/EFFECT_FRAMES : 0));
        assert(!llfx_raw_input(probe_instances[i]->value));
    }
    for (unsigned i=0;i<2*frames;++i) {
        assert(rx[i]==(int32_t)(0xa5000000u | ((i*1023u-10000u)&0xffffffu)));
        if (passthrough) assert(tx[i]==pcm24(rx[i]));
    }
}

static int test_raw_input(const char *file)
{
    unsigned size=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,size) && fx_raw_input_requested(fx_transfer));
    // Reject the new capability on asynchronous port formats. The resource
    // check runs only after every relevant container bound has been checked.
    const uint8_t *image=fx_transfer;
    unsigned label_bytes=fx_u32(image+64);
    unsigned size_metadata=fx_u16(fx_param(image,image[32])+label_bytes-2);
    fx_transfer[35]=1;
    assert(fx_metadata_validate(image,label_bytes-size_metadata,size_metadata)==FX_ABI);
    fx_transfer[35]=0;

    static const int modes48[]={DMA48_8,DMA48_16,DMA48_32,DMA48_64,DMA48_128};
    assert(!fx_install(image,size,0,0) && !fx_install(image,size,1,0));
    for (unsigned i=0;i<2;++i) {
        probe_instances[i]=fx_live.slot[i];
        probe_instances[i]->process=raw_probe_observe;
    }
    for (unsigned i=0;i<sizeof modes48/sizeof *modes48;++i) {
        assert(!set_latency(modes48[i],90));
        unsigned frames=modes[modes48[i]].frames;
        mode_is(frames);
        // Serial: the first probe erases the entire wet path before the
        // second returns the original stereo receive half.
        FxSetup next=fx_live;
        next.enabled=3; next.parallel=0;
        fx_put(image,probe_instances[0]->value,0,1);
        assert(!fx_publish(&next) && guitar_route.raw_input);
        probe_block(frames,3,0,1);
        // Parallel: both branches see the same raw address and produce
        // the same pulse even with the Gate explicitly holding closed.
        next.parallel=1;
        fx_put(image,probe_instances[0]->value,0,0);
        assert(!fx_publish(&next));
        gate=(SmartGate){.enabled=1,.threshold=25};
        adaptive_services|=LOAD_GATE;
        probe_block(frames,3,1,1);
        adaptive_services&=~LOAD_GATE;
        gate.enabled=0;
        next.enabled=0;
        assert(!fx_publish(&next) && !guitar_route.raw_input);
        probe_block(frames,0,0,1);
    }
    puts("PASS raw RX bit identity, serial erasure, parallel Gate, two consumers, bypass and DMA8/16/32/64/128");
    return 0;
}
