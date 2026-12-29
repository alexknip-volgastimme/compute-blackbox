// SPDX-License-Identifier: GPL-3.0-only
// Foreground op 58 extensions. Only precompiled tests selected by number.
// Copy the exact linked leaf routines into a temporary free LLFX code region.
// All branches in this section must stay within the section, checked at build time.
#define PROBE_KERNEL __attribute__((noinline,used,section(".probe.kernel")))
static PROBE_KERNEL __attribute__((aligned(32))) unsigned probe_call(unsigned a) { return a*33u+17u; }
static PROBE_KERNEL unsigned probe_kernel(unsigned kind,unsigned n,const float *p,float *out)
{
    float a=.125f,b=.25f,c=.375f,d=.5f;
    unsigned x=n+1;
    switch (kind) {
    case 0: break;
    case 1: for(unsigned i=0;i<n;i++) x=(x*33u+17u)^(x>>9); break;
    case 2: for(unsigned i=0;i<n;i++) a=a*.9375f+b; break;
    case 3: for(unsigned i=0;i<n;i++) {
        a=a*.9375f+.0625f; b=b*.875f+.125f;
        c=c*.96875f+.0625f; d=d*.75f+.5f;
    } break;
    case 4: for(unsigned i=0;i<n;i++) x+=(int)(p[i&63]*32768.f+(float)(x&15)); break;
    case 5: for(unsigned i=0;i<n;i++) a+=p[i&63]; break;
    case 6: for(unsigned i=0;i<n;i++) a+=p[(i*17)&63]; break;
    case 7: for(unsigned i=0;i<n;i++) out[i&63]=a=p[i&63]*.75f+a*.25f; break;
    case 8: for(unsigned i=0;i<n;i++) x=probe_call(x); break;
    case 9: for(unsigned i=0;i<n;i++) {
        float v=p[i&63], y=.25f*v+b;
        b=.125f*v+.25f*y+c; c=.0625f*v-.125f*y; a+=y;
    } break;
    case 10: for(unsigned i=0;i<n;i++) a+=p[i&31]*p[32+(i&31)]; break;
    case 11: for(unsigned i=0;i<n;i++) {
        float v=p[i&63];
        a+=v>.25f ? v*(1.f-v*.25f) : v*.75f;
    } break;
    default: return 0;
    }
    union { float f; uint32_t u; } result={a+b+c+d};
    return result.u^x;
}
#define PROBE_DATA .03125f,.5f,.25f,.125f,.75f,.0625f,.375f,.8125f
static const float probe_table[64] __attribute__((aligned(32)))={
    PROBE_DATA,PROBE_DATA,PROBE_DATA,PROBE_DATA,PROBE_DATA,PROBE_DATA,PROBE_DATA,PROBE_DATA
};
#if !COMPUTE_BARE
static void probe_worker(uint32_t count)
{
    probe_busy=1;
    worker_sync();
    probe_sink=probe_kernel(10,count,probe_table,0);
    worker_sync();
    probe_busy=2;
}

static unsigned probe_test(const uint8_t *p,unsigned *result)
{
    unsigned kind=p[0], mode=p[1], flags=p[2], n=fx_u16(p+3);
    if (kind>11 || mode>2 || flags>3 || n<64 || n>1024) return FX_BOUNDS;
    if (hl_state || probe_trace || active_mode<0 || transfer_active() || uac.alt || uo.alt ||
        tuning || admission_frame || fx_live.enabled || sync_tails.ringing || worker_busy() ||
        !worker_online()) return FX_AUDIO_BUSY;
    extern const uint8_t _probe_start[],_probe_end[];
    unsigned size=(uintptr_t)_probe_end-(uintptr_t)_probe_start;
    uint8_t *room=fx_room(&fx_live,size+63,0);
    if (!room) return FX_STATE_RAM;
    uint8_t *aligned=(uint8_t *)(((uintptr_t)room+63)&~63u);
    __typeof__(&probe_kernel) fn=probe_kernel;
    if (flags&1) {
        memcpy(aligned,_probe_start,size);
        FX_CODE_SYNC();
        fn=(__typeof__(fn))(aligned+((uintptr_t)probe_kernel-(uintptr_t)_probe_start));
    }
    float *input=probe_buffer.data;
    memcpy(input,probe_table,sizeof probe_table);
    int id=active_mode;
    if (!mode && store_pause_audio()!=id) return FX_AUDIO_BUSY;
    unsigned rc=FX_OK;
    result[0]=clock_domain;
    result[1]=mode ? dma.mode->frames : 0;
    result[2]=(uintptr_t)fn;
    result[3]=size;
    result[4]=0;
    if (mode==2) {
        probe_busy=0;
        fm1_irq_off();
        int ok=worker_submit(probe_worker,8192);
        fm1_irq_on();
        if (!ok) return FX_AUDIO_BUSY;
        unsigned wait=fm1_ticks();
        while (!probe_busy && fm1_ticks()-wait<24000) {worker_sync();}
        if (probe_busy!=1) rc=FX_AUDIO_BUSY;
    }
    for (unsigned j=0;j<4;++j) {
        unsigned base=cpu_audio_ticks,timer=cpu_timer_ticks;
        unsigned first=fm1_ticks();
        unsigned begin=fm1_ticks();
        unsigned check=fn(kind,n,flags&2 ? probe_table : input,input+64);
        unsigned end=fm1_ticks();
        unsigned *r=result+5+5*j;
        r[0]=begin-first; r[1]=end-begin; r[2]=check;
        r[3]=cpu_audio_ticks-base; r[4]=cpu_timer_ticks-timer;
        if (mode==2 && probe_busy==1) result[4]|=1u<<j;
    }
    if (mode==2 && fm1_cpu1_wait()) rc=FX_MODE;
    if (!mode && !store_resume_audio(id)) rc=FX_MODE;
    return rc;
}
#undef PROBE_KERNEL
#undef PROBE_DATA
#endif
