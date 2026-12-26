// SPDX-License-Identifier: GPL-3.0-only
// Reuse the stock NOR, OTA wire, fault injection and restart model.
#define COMPUTE_BACKUP 1
#if COMPUTE_DUAL
unsigned compute_modern=MODEL_PROFILE;
#endif
#define main stock_model_main
#include "stock.c"
#undef main

static int run(unsigned op, unsigned packet)
{
    calls=requests=nr=ota_deadline=0;
    cut=op; drop=packet;
    if (setjmp(loss)) return -99;
    return backup_session();
}

#if COMPUTE_SERVICE_LIB6
static void cleanup_cut(unsigned n)
{
    calls=0;
    cut=n;
    if (!setjmp(loss)) {
        ota_boot_cleanup();
        assert(!"Expected torn sector erase");
    }
    cut=0;
    assert(!pending(nor+OTA_RES));
    assert(!memcmp(nor,result,OTA_AREA));
    assert(!memcmp(nor+OTA_AREA+OTA_AREA_LEN,result+OTA_AREA+OTA_AREA_LEN,
                   sizeof nor-OTA_AREA-OTA_AREA_LEN));
    ota_boot_cleanup();
    assert(!memcmp(nor,result,sizeof nor));
}

static void geometries(void)
{
    uint32_t ids[]={0xef4014,0xc84014,0xc22014,0x123414,0x856014};
    for (unsigned j=0;j<sizeof ids/sizeof ids[0];j++) {
        model_jedec=ids[j];
        ota_wr32(host+ST_META+8,model_jedec);
        ota_wr32(host+ST_META+28,stock_crc(0,host+ST_META,28));
        memcpy(nor,seed,sizeof nor);
        if (model_jedec==0x123414) {
            assert(run(0,0)<0 && !calls);
            continue;
        }
        assert(!run(0,0));
        assert(!pending(nor+OTA_RES));
        cleanup_cut(j+1);
    }
    memcpy(nor,seed,sizeof nor);
    assert(!run(0,0));
    cleanup_cut(4);
}
#endif

int main(int argc,char **argv)
{
    assert(argc==5);
    assert(load(argv[1],nor,sizeof nor)==sizeof nor);
    limit=load(argv[2],host,sizeof host);
#if COMPUTE_SERVICE_LIB6
    memcpy(seed,nor,sizeof nor);
    calls=requests=0;
    assert(!ota_session());
    unsigned stages=calls;
    for (unsigned i=1;i<=stages;++i) stage_fault(i,0);
    memcpy(nor,seed,sizeof nor);
    calls=requests=cut=drop=0;
#endif
    assert(!ota_session());
    memcpy(seed,nor,sizeof nor);
    limit=load(argv[3],host,sizeof host);
    assert(load(argv[4],result,sizeof result)==sizeof result);
    nor[0xbe006]^=1;
    assert(run(0,0)<0 && !calls);
    memcpy(nor,seed,sizeof nor);
    ota_wr32(nor+0xe7000,0x55aaaa55);
    assert(run(0,0)<0 && !calls);
    memcpy(nor,seed,sizeof nor);
    host[LDR_APP_LO+0x100]^=1;
    assert(run(0,0)<0 && !calls);
    host[LDR_APP_LO+0x100]^=1;
    int rc=run(0,0);
    if(rc) fprintf(stderr,"Writer refused %d after %u calls and %u reads\n",rc,calls,requests);
    assert(!rc);
    unsigned total=calls, reads=requests;
    assert(total>10 && reads>3000);
#if COMPUTE_SERVICE_V3
#if COMPUTE_SERVICE_LIB6
    for (unsigned i=1;i<=total;i+=getenv("ALL_CUTS") || i<5 || i>=total-22 ? 1 : 113) {
        memcpy(nor,seed,sizeof nor);
        assert(run(i,0)==-99);
        if (pending(nor+OTA_RES)) {
            int rc=run(0,0);
            if(rc) fprintf(stderr,"Resume cut %u of %u returned %d after %u calls\n",i,total,rc,calls);
            assert(!rc);
        }
        assert(!memcmp(nor,result,OTA_AREA));
        assert(!memcmp(nor+OTA_AREA+OTA_AREA_LEN,result+OTA_AREA+OTA_AREA_LEN,
                       sizeof nor-OTA_AREA-OTA_AREA_LEN));
    }
    for (unsigned i=1;i<reads;i+=357) {
        memcpy(nor,seed,sizeof nor);
        assert(run(0,i)<0 && pending(nor+OTA_RES));
        assert(!run(0,0));
    }
    // The final confirmation may vanish after the recovery record retired.
    memcpy(nor,seed,sizeof nor);
    assert(!run(0,reads) && !pending(nor+OTA_RES));
    ota_boot_cleanup();
    assert(!memcmp(nor,result,sizeof nor));
    geometries();
    printf("Four allowed NOR IDs, unknown chip refused, all cleanup erases, ");
    printf("Stages %u, %s power cuts and packet loss, ",stages,getenv("ALL_CUTS") ? "all" : "sampled");
#endif
    if (getenv("UNIFIED_CUT")) {
        memcpy(nor,seed,sizeof nor);
        assert(run(6,0)==-99 && pending(nor+OTA_RES));
        FILE *torn=fopen(getenv("UNIFIED_CUT"),"wb");
        assert(torn && fwrite(nor,1,sizeof nor,torn)==sizeof nor && !fclose(torn));
        assert(!run(0,0));
    }
#else
    for (unsigned i=1;!getenv("STOCK_FOCUSED") && i<=total;i+=i<5 || i>=total-22 ? 1 : 137) {
        memcpy(nor,seed,sizeof nor);
        assert(run(i,0)<0);
        if (pending(nor+OTA_RES)) {
            if (i>1) {
                uint8_t *digest=host+ST_META+sizeof meta;
                digest[0]^=1;
                ota_wr32(host+ST_META+16,stock_crc(0,digest,32));
                assert(run(0,0)<0 && !calls);
                digest[0]^=1;
                ota_wr32(host+ST_META+16,stock_crc(0,digest,32));
            }
            assert(!run(0,0));
        }
        assert(!memcmp(nor,result,OTA_AREA));
        assert(!memcmp(nor+OTA_AREA+OTA_AREA_LEN,result+OTA_AREA+OTA_AREA_LEN,
                       sizeof nor-OTA_AREA-OTA_AREA_LEN));
    }
    for (unsigned i=1;!getenv("STOCK_FOCUSED") && i<reads;i+=723) {
        memcpy(nor,seed,sizeof nor);
        assert(run(0,i)<0 && pending(nor+OTA_RES));
        assert(!run(0,0));
    }
#endif
    ota_boot_cleanup();
    assert(!memcmp(nor,result,sizeof nor));
    printf("PASS backup writer and protected data (%u operations)\n",total);
}
