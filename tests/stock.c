// SPDX-License-Identifier: GPL-3.0-only
// Full physical NOR model. Run both real OTA stages, including SysEx packing.
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#if COMPUTE_UNIFIED
#include "../firmware/core/m6_layout.h"
#define FELUCCA_ID "BlackBox_974"
// The terminal updater borrows dirty LLFX transfer storage. Exercise the
// supported override and catch writes outside the header + one block.
static uint8_t borrowed[16 + 0x400 + 512 + 16];
#define OTA_SCRATCH (borrowed + 16)
static void check_scratch(void) {
    for (unsigned i=0;i<16;++i)
        assert(borrowed[i]==0xa5 && borrowed[sizeof borrowed-1-i]==0xa5);
}
#else
#define FELUCCA_ID "BlackBox_972"
#endif
#if COMPUTE_DUAL && !COMPUTE_BACKUP
unsigned compute_modern=MODEL_PROFILE;
#endif
#include "../firmware/hardware/bsp/ota.c"
#include "../firmware/loader/ldr_core.c"
static uint32_t model_jedec=0x856014;
static uint32_t fl_jedec_ram(void) { return model_jedec; }
#include "../firmware/loader/stock.c"
#if COMPUTE_BACKUP
#include "../firmware/loader/backup.h"
#endif
#if COMPUTE_STOCK == 2
#if COMPUTE_DUAL
// This model links both stages in one TU. The RAM loader owns its
// own decoded frame, while the paired application uses local storage.
static uint8_t ota_dec[OTA_FRAME_MAX];
#endif
#include "../firmware/loader/stock_usb.h"
#endif

static uint8_t nor[ST_META], seed[ST_META], result[ST_META], host[ST_META+sizeof meta+sizeof stage+1024];
static uint8_t reply[640];
static uint32_t nr, now, limit, calls, cut, requests, drop;
static jmp_buf loss;
static int web;
static unsigned tail_cut;
static int ota_wire_send(const uint8_t *p,uint32_t n)
{
    if (web) {
        assert(fwrite(p,1,n,stdout)==n && !fflush(stdout));
        assert(getchar()==0xf0);
        nr=0;
        for (int c;(c=getchar())!=0xf7;) {
            assert(c>=0 && c<128 && nr<sizeof reply);
            reply[nr++]=(uint8_t)c;
        }
        return 0;
    }
    uint8_t msg[528];
    assert(ota_unpack7(p+1,n-2,msg,sizeof msg)==15 && msg[2]==0x30);
    uint32_t a=ota_rd32(msg+7), len=ota_rd24(msg+11);
    if (++requests==drop) return -1;
    assert(len<=512);
    if (a==0xe0000000 || a==0xf0000000 || (a&0xffffff00u)==0xf1000000u) {
        assert(len==8);
        memcpy(msg+14,"success",8);
    } else {
        assert(a<limit && len<=limit-a);
        memcpy(msg+14,host+a,len);
    }
    ota_wr16(msg+3,8+len);
    unsigned sum=0;
    for (unsigned i=6;i<14+len;i++) sum+=msg[i];
    msg[14+len]=(uint8_t)~sum;
    nr=ota_pack7(msg,15+len,reply);
    return 0;
}
static int ota_frame_get(const uint8_t **p,uint32_t *n) { *p=reply; *n=nr; return nr!=0; }
static void ota_frame_done(void) { nr=0; }
static uint32_t ota_now_ms(void) { return now++; }
static void ota_idle(void) {}
static void ota_show(uint32_t s,int32_t c) { (void)s; (void)c; }
static void ota_commit(const uint8_t *p) { assert(pending(p)); }
static void ldr_record_clear(void) {}
static void ldr_progress(uint32_t a,uint32_t n) { (void)a; (void)n; }
static int ldr_fread(uint32_t a,void *p,uint32_t n) {
    assert(a+n<=sizeof nor); memcpy(p,nor+a,n); return 0;
}
#if COMPUTE_LAYOUT || (FROM_V20 && COMPUTE_BACKUP)
static unsigned first_erase[256];
#endif
static int ldr_erase(uint32_t a) {
#if FROM_V20 && COMPUTE_BACKUP
    assert(!(a%4096) && (backup_range(a) || (a>=0xba000 && a<0xbd000)));
    if (!cut) first_erase[a/4096]=calls+1;
#elif COMPUTE_SERVICE_LIB6 && !COMPUTE_BACKUP
    assert(!(a%4096) && (writable(a) || a==ST_VM ||
       (a>=(COMPUTE_MODERN ? 0xa0000 : 0xa6000) && a<0xba000 && a!=0xa3000 && a!=0xa5000)));
#elif COMPUTE_SERVICE_LIB6
    assert(!(a%4096) && (writable(a) || (a>=OTA_AREA && a<OTA_AREA+OTA_AREA_LEN)));
#elif COMPUTE_LAYOUT
    assert(!(a%4096) && (a<0xbd000 || (a>=ST_BANK && a<ST_END)));
    if (!first_erase[a/4096]) first_erase[a/4096]=calls+1;
#else
    assert(!(a%4096) && (writable(a) || (a>=ST_COPY && a<ST_COPY+sizeof stage)));
#endif
    if (a==0xa3000 && !cut) tail_cut=calls+1;
    if (++calls==cut) { memset(nor+a,255,2031); longjmp(loss,1); }
    memset(nor+a,255,4096); return 0;
}
static int ldr_prog(uint32_t a,const void *p,uint32_t n) {
#if FROM_V20 && COMPUTE_BACKUP
    assert(n && (a&255)+n<=256 && (backup_range(a&~4095u) || a==BACKUP_TAG || a==BACKUP_RECORD));
#elif COMPUTE_SERVICE_LIB6 && !COMPUTE_BACKUP
    assert(n && (a&255)+n<=256 && (writable(a&~4095u) || a==STOCK_PIN ||
        (a>=ST_VM && a<ST_VM+4096) || (a>=ST_COPY && a<ST_COPY+sizeof stage)));
#elif COMPUTE_SERVICE_LIB6
    assert(n && (a&255)+n<=256 && (writable(a&~4095u) || a==BACKUP_TAG || a==BACKUP_RECORD));
#elif COMPUTE_LAYOUT
    assert(n && (a&255)+n<=256 && (a+n<=0xbd000 || (a>=ST_BANK && a+n<=ST_END)));
#else
    assert(n && (a&255)+n<=256 && (writable(a & ~(ST_BLOCK-1)) || (a>=ST_VM && a<ST_VM+4096) || (a>=ST_COPY && a<ST_COPY+sizeof stage)));
#endif
    ++calls;
    for (unsigned i=0;i<n;i++) {
        nor[a+i]&=((const uint8_t*)p)[i];
        if (calls==cut && i==(n-1)/2) longjmp(loss,1);
    }
    return 0;
}
static int ota_fread(uint32_t a,void *p,uint32_t n) { return ldr_fread(a,p,n); }
static int ota_erase(uint32_t a) { assert(a>=OTA_AREA && a<=OTA_RES); return ldr_erase(a); }
static int ota_prog(uint32_t a,const void *p,uint32_t n) {
    assert(a>=OTA_AREA && a+n<=OTA_AREA+OTA_AREA_LEN);
    ++calls;
    for (unsigned i=0;i<n;i++) {
        nor[a+i]&=((const uint8_t*)p)[i];
        if (calls==cut && i==(n-1)/2) longjmp(loss,1);
    }
    return 0;
}
static unsigned load(const char *file,void *p,unsigned n) {
    FILE *f=fopen(file,"rb"); assert(f);
    unsigned len=fread(p,1,n,f);
    assert(fgetc(f)==EOF && len); fclose(f); return len;
}
static void stage_fault(unsigned operation,unsigned request) {
    memcpy(nor,seed,sizeof nor);
    calls=requests=nr=0; cut=operation; drop=request;
    if (!setjmp(loss)) {
        int rc=ota_session();
        assert(request && rc<0);
    }
    // With no complete update record the original app must still be usable.
    // Once a valid request exists its full body must already be on NOR.
    assert(!memcmp(nor,seed,OTA_AREA));
    unsigned end=OTA_AREA+OTA_AREA_LEN;
    assert(!memcmp(nor+end,seed+end,sizeof nor-end));
    if (pending(nor+OTA_RES)) {
        assert(ota_rd32(nor+OTA_RES+72)==OTA_AREA);
        assert(!memcmp(nor+OTA_AREA+32,host+1024+32,limit-1024-32));
    }
    cut=drop=0;
#if COMPUTE_LIB6
    if (pending(nor+OTA_RES)) {
        unsigned before=calls;
        assert(ota_boot_cleanup()<0 && calls==before);
    } else {
        assert(ota_boot_cleanup()>=0);
        assert(!memcmp(seed,nor,sizeof nor));
    }
#endif
}

#if COMPUTE_LIB6 && !COMPUTE_BACKUP
#if COMPUTE_DUAL
static uint8_t test_xip[0x50000], check_buffer[8192];
static const uint8_t *fm1_xip_ptr(unsigned off)
{
    assert(off==M6_APP_LO);
    memcpy(test_xip,nor+off,M6_STORE_LO-off);
    ldr_sfc(test_xip,M6_STORE_LO-off,0,0x980f);
    return test_xip;
}
static void fm1_wdt_feed(void) {}
#undef OTA_SCRATCH
#define OTA_SCRATCH check_buffer
#include "../firmware/core/m6_image.h"
#include "../firmware/usb/ota_recovery.h"
static void recovery_test(void)
{
    assert(!ota_inspect());
    assert(!ota_session());
    memcpy(seed,nor,sizeof nor);
    assert(ota_inspect()==OTA_PENDING);
    const unsigned unknown[]={0xe3d00,0xbcd00,OTA_RES+13,OTA_AREA+2000};
    for (unsigned j=0;j<sizeof unknown/sizeof *unknown;++j) {
        nor[unknown[j]]^=1;
        assert(ota_inspect()==OTA_UNKNOWN);
        nor[unknown[j]]^=1;
    }
    const unsigned corrupt[]={LDR_APP_LO,LDR_APP_LO+10000,M6_STORE_LO-500,M6_STORE_LO-1};
    for (unsigned j=0;j<sizeof corrupt/sizeof *corrupt;++j) {
        nor[corrupt[j]]^=1;
        assert(ota_inspect()==OTA_PARTIAL);
        nor[corrupt[j]]^=1;
    }
    assert(!memcmp(seed,nor,sizeof nor));
    nor[OTA_RES]=nor[OTA_RES+1]=0;
    assert(!ota_inspect());
    nor[OTA_AREA+2000]^=1;
    assert(ota_inspect()==OTA_UNKNOWN);
    puts("PASS ordinary live, retired, unknown pin, damaged loader and torn application");
}
#endif
static int ota_cut(unsigned op)
{
    cut=op;
    calls=drop=requests=nr=ota_deadline=0;
    if (setjmp(loss)) return -99;
    return ldr_session();
}

static void test_refresh(void)
{
    memcpy(seed,nor,sizeof seed);
    assert(!ota_session());
    unsigned stages=calls;
    for (unsigned i=1;i<=stages;++i) stage_fault(i,0);
    memcpy(nor,seed,sizeof nor);
    calls=requests=nr=0;
    assert(!ota_session() && pending(nor+OTA_RES));
    memcpy(result,nor,sizeof result);
    assert(ota_boot_cleanup()<0 && !memcmp(nor,result,sizeof nor));
    // Exercise a different body and a valid old head, even for an
    // identical input package. Include a dirty final sector.
    result[LDR_APP_LO+4096+110]^=1;
    result[LDR_APP_HI-1]^=1;
    memcpy(nor,result,sizeof nor);
    assert(!ota_cut(0));
    unsigned commands=calls;
    assert(commands==3*17+1);
    for (unsigned i=1;i<=commands;++i) {
        memcpy(nor,result,sizeof nor);
        assert(ota_cut(i)==-99);
        cut=0;
        if (pending(nor+OTA_RES)) {
            if (i==2) {
                // A failed retry must not retire the sole restart path.
                nor[32]^=1;
                assert(ota_cut(0)==-3 && !calls && pending(nor+OTA_RES));
                nor[32]^=1;
                nor[0xbf000]^=1;
                nor[0xc0000]^=1;
                assert(ota_cut(0)==-5 && !calls && pending(nor+OTA_RES));
                nor[0xbf000]^=1;
                nor[0xc0000]^=1;
            }
            assert(!ota_cut(0));
        }
        assert(ota_boot_cleanup()>=0 && !memcmp(nor,seed,sizeof nor));
    }
    printf("PASS LIB6 %u staging and %u refresh cuts including retry refusals and live service preservation\n",stages,commands);
}
#endif

static int session(void) {
    ota_deadline=nr=0;
    memset(stage,0,sizeof stage); memset(meta,0,sizeof meta);
    return stock_session();
}
#if COMPUTE_LAYOUT
#include "stock_layout.h"
#else
static void restart(void) {
    cut=drop=0;
    uint8_t head[32];
    memcpy(head,nor+LDR_APP_LO,32); ldr_sfc(head,32,0,0x980f);
    if (ota_rd16(head)==ota_crc16(head+2,30,0) && !memcmp(nor+LDR_APP_LO,result+LDR_APP_LO,32)) {
        // Loss during final scratch retirement: app and all sounds must already match.
        assert(!memcmp(nor,result,ST_COPY));
        assert(!memcmp(nor+0xb9000,result+0xb9000,sizeof nor-0xb9000));
        return;
    }
    // Model the downward scan at SPL +0x2e26. Resolve the first valid
    // request and check every byte of its referenced loader before retry.
    uint32_t r=0xfef00;
    while (r>4096 && !pending(nor+r)) r-=4096;
    assert(r==OTA_RES || r==ST_RECORD);
    uint32_t base=ota_rd32(nor+r+72);
    assert(base==(r==OTA_RES ? OTA_AREA : ST_COPY));
    const uint8_t *image=r==OTA_RES ? seed+OTA_AREA : host+ST_META+sizeof meta;
    assert(!memcmp(nor+base,image,0x3000));
    assert(!session() && !memcmp(nor,result,sizeof nor));
}
static void fault(unsigned operation,unsigned request) {
    memcpy(nor,seed,sizeof nor);
    calls=requests=0; cut=operation; drop=request;
    if (!setjmp(loss)) {
        int rc=session();
        assert(request && rc<0);
    }
#if COMPUTE_STOCK == 2
    if (pending(nor+OTA_RES) && erased(nor+LDR_APP_LO,ST_BLOCK)) assert(!stock_leave());
#endif
    restart();
}
int main(int argc,char **argv) {
#if COMPUTE_UNIFIED
    memset(borrowed,0xa5,sizeof borrowed);
    assert(!atexit(check_scratch));
    if (argc==3) {
        assert(load(argv[1],nor,sizeof nor)==sizeof nor);
        limit=load(argv[2],host,sizeof host);
        assert(ota_session()==-27 && calls==0);
        puts("PASS incompatible OTA refused before first erase or program");
        return 0;
    }
#endif
    assert(argc==5);
    const int focused=getenv("STOCK_FOCUSED")!=NULL;
    assert(load(argv[1],nor,sizeof nor)==sizeof nor);
    web=!strcmp(argv[2],"midi");
    if (!web) limit=load(argv[2],host,sizeof host);
#if COMPUTE_LIB6 && !COMPUTE_BACKUP
#if COMPUTE_DUAL
    if (!strcmp(argv[3],"recover")) { recovery_test(); return 0; }
#endif
    if (!strcmp(argv[3],"retry")) { test_refresh(); return 0; }
#endif
#if COMPUTE_STOCK == 2
    if (!strcmp(argv[3],"stage")) {
        assert(!ota_session());
        FILE *out=fopen(argv[4],"wb");
        assert(out && fwrite(nor,1,sizeof nor,out)==sizeof nor && !fclose(out));
        memcpy(seed,nor,sizeof nor);
        assert(stock_leave());
        seed[OTA_RES]=seed[OTA_RES+1]=0;
        assert(!memcmp(seed,nor,sizeof nor));
        return 0;
    }
#endif
    if (!web && strcmp(argv[3],"bridge")) {
        memcpy(seed,nor,sizeof nor);
        assert(!ota_session());
        unsigned operations=calls, reads=requests;
        if (!focused) {
            for (unsigned i=1;i<=operations;i++) stage_fault(i,0);
            for (unsigned i=1;i<reads;i+=4) stage_fault(0,i);
            printf("PASS first stage: %u flash cuts, USB disconnects and original app intact\n",operations);
        }
        memcpy(nor,seed,sizeof nor);
        calls=requests=nr=0;
    }
    assert(!ota_session());
    ota_deadline=0;
    if (web) {
        assert(!session());
    } else if (!strcmp(argv[3],"bridge")) {
#if COMPUTE_UNIFIED
        if (getenv("STOCK_REJECT_LIB")) {
            memcpy(seed,nor,sizeof nor);
            assert(ldr_session()==LDR_REFUSED-6);
            assert(!memcmp(seed,nor,OTA_AREA));
            assert(!memcmp(seed+OTA_AREA+OTA_AREA_LEN,nor+OTA_AREA+OTA_AREA_LEN,sizeof nor-OTA_AREA-OTA_AREA_LEN));
            puts("PASS missing LIB5 directory, only staged OTA records retired");
            return 0;
        }
#endif
        assert(!ldr_session());
        ota_boot_cleanup();
    } else {
        memcpy(seed,nor,sizeof nor);
        limit=load(argv[3],host,sizeof host);
        calls=requests=0;
        int rc=session();
        if (rc) fprintf(stderr,"service refused %d after %u reads\n",rc,requests);
        assert(!rc);
        unsigned total=calls, reads=requests;
        memcpy(result,nor,sizeof nor);
        printf("PASS OTA + service: %u requests, %u flash operations\n",requests,total);
        assert(total>100);
        if (tail_cut) {
            unsigned erase=tail_cut;
            fault(erase,0); fault(erase+1,0);
            fault(erase+17,0); fault(erase+18,0);
        }
        if (!focused) {
            const int exhaustive=getenv("STOCK_ALL_CUTS")!=NULL;
            for (unsigned i=1;i<=total;i+=exhaustive || i<45 || i>=total-24 ? 1 : 151) fault(i,0);
            if (exhaustive) printf("PASS all %u service flash cuts\n",total);
            // A Modern restore finishes before the historical V20 request
            // 3560. Exercise the last data packet on the actual trace.
            unsigned drops[]={1,20,650,1807,2100,3400,3560,reads-1};
            for (unsigned i=0;i<sizeof drops/sizeof *drops;i++)
                if (drops[i]<reads) fault(0,drops[i]);
            // The final confirmation can be lost after the service leaves.
            memcpy(nor,seed,sizeof nor);
            calls=requests=cut=0; drop=reads;
            assert(!session() && requests==reads && !memcmp(nor,result,sizeof nor));
            drop=0;
            printf("PASS last data request %u and lost final confirmation\n",reads-1);
        } else if (tail_cut) fault(0,3400);
        memcpy(nor,seed,sizeof nor);
        calls=0;
        host[0xbf570]^=1; assert(session()<0 && !calls); host[0xbf570]^=1;
        nor[0xbe001]^=1; assert(session()<0 && !calls); nor[0xbe001]^=1;
        nor[ST_COPY]=0; assert(session()<0 && !calls);
        memcpy(nor,result,sizeof nor);
        puts("PASS transfer, identity and scratch checks");
    }
    FILE *out=fopen(argv[4],"wb"); assert(out && fwrite(nor,1,sizeof nor,out)==sizeof nor);
    fclose(out); return 0;
}
#endif
