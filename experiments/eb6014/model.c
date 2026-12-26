// SPDX-License-Identifier: GPL-3.0-only
// Host only. Reuse the repository NOR/USB model and real writer state machines.
// No SPI, device access or PI32 binary. Model source checks precede both writers.
#include <openssl/sha.h>
enum { OK, READ_FAIL, ERASE_TIMEOUT, PROGRAM_TIMEOUT, VERIFY_FAIL };
static unsigned io_error, rf_operation, status;
#define main unused_stock_main
#include "host-stock.c"
#undef main

static int digest_is(const uint8_t *p, unsigned n, const char *want)
{
    uint8_t hash[32];
    char s[65];
    SHA256(p,n,hash);
    for (unsigned i=0;i<32;i++) sprintf(s+2*i,"%02x",hash[i]);
    return !strcmp(s,want);
}

// seed models the immutable safety archive reselected after reconnect.
// A future RAM implementation needs a streaming check, not these host buffers.
static int binding(void)
{
    uint8_t sum[65], digest[32];
    static uint8_t scratch[ST_META];
    memcpy(scratch,seed,ST_META);
#if FROM_V20
    SHA256(scratch,ST_META,sum);
    for (unsigned a=0x4000;a<ST_END;a+=ST_BLOCK)
        if (a<0xa3000 || lib4_vm(a) || a>=ST_BANK) memcpy(scratch+a,host+a,ST_BLOCK);
    SHA256(scratch,ST_META,sum+32);
    sum[64]=2;
    SHA256(sum,sizeof sum,digest);
    if (memcmp(digest,host+ST_META+sizeof meta,32)) return 0;
    if (!digest_is(seed+0xba000,0x3000,
        "75cdd3eb0955630bfa2a4d2b660a7887502d1d3b39ed806819763c8e44ec9b48")) return 0;
#else
    memset(scratch+OTA_AREA,255,OTA_AREA_LEN);
    SHA256(scratch,ST_META,digest);
    const uint8_t *pin=host+ST_META+sizeof meta+0x3d00;
    for (unsigned i=0;i<32;i++)
        if (digest[i]!=pin[i] || (pin[i]^pin[32+i])!=255) return 0;
#endif
    return !memcmp(nor+ST_SAVED,seed+ST_SAVED,8192) &&
           !memcmp(nor+ST_END,seed+ST_END,ST_META-ST_END);
}

static int admitted(void)
{
    // Conservative candidate masks only. Never write status or change QE.
    if (status & 0x407f) return 0;
    if (device_id!=0xeb6014 || !binding() || !digest_is(nor,0x4000,
        "d540d2217091c3eb8948bcdcc7133375256cf2d764cf9d024870255e1554ddcf")) return 0;
#if FROM_V20
    const uint8_t *pin=nor+BACKUP_TAG;
    if (!erased(pin,64)) {
        const uint8_t *tag=host+ST_META+sizeof meta;
        int complete=1;
        for (unsigned j=0;j<32;j++) {
            if ((pin[j]&tag[j])!=tag[j] || (pin[j+32]|tag[j])!=255) return 0;
            if ((pin[j]^pin[j+32])!=255) complete=0;
        }
        if (complete) return 1;
        if (memcmp(nor,seed,BACKUP_TAG) ||
            memcmp(nor+BACKUP_TAG+64,seed+BACKUP_TAG+64,ST_META-BACKUP_TAG-64)) return 0;
    }
    if (!digest_is(nor,0xa5000,
        "a992ac21458b07d3b9591e1f23298326cc8fc03133358cb748aa80bfbbef1aa5")) return 0;
    for (unsigned a=ST_VM;a<0xba000;a+=ST_BLOCK) {
        if (erased(nor+a,ST_BLOCK) || !memcmp(nor+a,nor+ST_SAVED,ST_BLOCK)) continue;
        // Fixed hash of both complete relocated heads and all 12,224 body bytes.
        return a==0xb7000 && digest_is(nor+a,3*ST_BLOCK,
            "2670e8fbfe3c35ce5bbeb67e82a5997d40942ccf57902a1c7f09014127a3ef66");
    }
#endif
    return 1;
}

static int run(unsigned op,unsigned packet)
{
    calls=requests=nr=ota_deadline=0;
    cut=op; drop=packet;
    memset(stage,0,sizeof stage);
    memset(meta,0,sizeof meta);
    if (setjmp(loss)) return -99;
    if (!admitted()) return -98;
#if FROM_V20
    return backup_session();
#else
    return stock_session();
#endif
}

static void protected_data(void)
{
    assert(!memcmp(nor,seed,0x4000));
    assert(!memcmp(nor+ST_SAVED,seed+ST_SAVED,8192));
    assert(!memcmp(nor+ST_END,seed+ST_END,ST_META-ST_END));
#if FROM_V20
    assert(!memcmp(nor+0xa3000,seed+0xa3000,4096));
    assert(!memcmp(nor+ST_VM,seed+ST_VM,4096));
#endif
}

static unsigned resumed, retired;
static FILE *reconnects;
static void fault_at(unsigned op,unsigned packet)
{
    memcpy(nor,seed,sizeof nor);
    int rc=run(op,packet);
    assert(op ? rc==-99 : rc<0);
    protected_data();
#if FROM_V20
    unsigned record=BACKUP_RECORD, scratch=0xba000, end=0xbd000;
    // The only change allowed during a torn pin is the pin itself.
    if (op==1) {
        assert(!memcmp(nor,seed,BACKUP_TAG));
        assert(!memcmp(nor+BACKUP_TAG+64,seed+BACKUP_TAG+64,ST_META-BACKUP_TAG-64));
    }
#else
    unsigned record=pending(nor+OTA_RES)?OTA_RES:ST_RECORD, scratch=ST_COPY,end=ST_COPY+sizeof stage;
#endif
    if (pending(nor+record)) {
        unsigned base=ota_rd32(nor+record+72);
        assert(base==(record==OTA_RES?OTA_AREA:scratch));
        const uint8_t *service=record==ST_RECORD?host+ST_META+sizeof meta:seed+base;
        assert(!memcmp(nor+base,service,FROM_V20?0x2d00:0x3000));
        // Preserve the live image before C retries. JS must independently
        // rebuild the same transfer from saved inputs after a reconnect.
        if (FROM_V20) assert(fwrite(nor,1,sizeof nor,reconnects)==sizeof nor);
        int code=run(0,0);
        if(code) fprintf(stderr,"op %u packet %u resume %d\n",op,packet,code);
        assert(!code && !memcmp(nor,result,sizeof nor));
        resumed++;
    } else {
        // After publication the SPL may have no request. Never count leftover
        // service bytes as a byte-identical Resume.
        assert(!memcmp(nor,result,scratch));
        assert(!memcmp(nor+end,result+end,ST_META-end));
        retired++;
    }
    protected_data();
}

int main(int argc,char **argv)
{
    assert(argc==5);
    reconnects=fopen(argv[4],"wb");
    assert(reconnects);
    assert(load(argv[1],seed,sizeof seed)==sizeof seed);
    limit=load(argv[2],host,sizeof host);
    memcpy(nor,seed,sizeof nor);
    device_id=0xab6014;
    assert(run(0,0)<0 && !calls);
    device_id=0xeb6014;
    for (unsigned bit=1;bit<=0x4000;bit<<=1) {
        if (!(bit&0x407f)) continue;
        status=bit;
        assert(run(0,0)<0 && !calls && status==bit);
    }
    status=0x200;
    for (io_error=READ_FAIL;io_error<=VERIFY_FAIL;io_error++) {
        assert(run(0,0)<0);
        if (io_error==READ_FAIL) assert(!calls);
        protected_data();
        memcpy(nor,seed,sizeof nor);
    }
    io_error=OK;
    host[0xbf570]^=1;
    assert(run(0,0)<0 && !calls);
    host[0xbf570]^=1;
    nor[0xbe001]^=1;
    assert(run(0,0)<0 && !calls);
    nor[0xbe001]^=1;
#if FROM_V20
    for (unsigned a=0xb6000;a<=0xb9000;a+=ST_BLOCK) {
        nor[a+45]^=1;
        assert(!admitted() && run(0,0)<0 && !calls);
        nor[a+45]^=1;
    }
    memcpy(nor+BACKUP_TAG,host+ST_META+sizeof meta,32);
    nor[0x4000]^=1;
    assert(run(0,0)<0 && !calls);
    memcpy(nor,seed,sizeof nor);
    assert(stock_leave());
    assert(!pending(nor+BACKUP_RECORD) && !memcmp(nor+ST_VM,seed+ST_SAVED,ST_BLOCK));
    memcpy(nor,seed,sizeof nor);
#endif
    assert(run(1,0)==-99);
    const unsigned pin=FROM_V20?0xbcd00:0xe3d00;
    memset(nor+pin,0,64);
    assert(run(0,0)<0 && !calls);
    memcpy(nor,seed,sizeof nor);
    int rc=run(0,0);
    if(rc) fprintf(stderr,"initial service error %d\n",rc);
    assert(!rc);
    protected_data();
    memcpy(result,nor,sizeof nor);
    unsigned total=calls, reads=requests;
    assert(total>100 && reads>3000);
#if !FROM_V20
    assert(rf_operation);
    const unsigned rf=rf_operation;
    if (rf>=45) fault_at(rf,0);
#endif
    for(unsigned i=1;i<45;i++) fault_at(i,0);
    for(unsigned i=45;i<total-24;i+=73) fault_at(i,0);
    for(unsigned i=total-24;i<=total;i++) fault_at(i,0);
    for(unsigned i=1;i<reads;i+=601) fault_at(0,i);
    printf("PASS %s · %u operations · %u full resumes · %u post-publication cuts\n",
           FROM_V20?"install":"return",total,resumed,retired);
    assert(!fclose(reconnects));
    FILE *f=fopen(argv[3],"wb");
    assert(f && fwrite(result,1,sizeof result,f)==sizeof result && !fclose(f));
}
