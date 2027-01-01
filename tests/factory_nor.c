// SPDX-License-Identifier: GPL-3.0-only
// Execute the factory RAM writer directly after the stock OTA handoff.
#define COMPUTE_BACKUP 1
#define main stock_model_main
#include "stock.c"
#undef main

static int attempt(unsigned op)
{
    calls=requests=nr=ota_deadline=0;
    cut=op;
    if (setjmp(loss)) return -99;
    return backup_session();
}

int main(int argc,char **argv)
{
    assert(argc==3 && load(argv[1],seed,sizeof seed)==sizeof seed);
    limit=load(argv[2],host,sizeof host);
    const unsigned chips[]={0x123414,0xeb6015,0xb36013,0x856014,0xef4014,0xc84014,0xc22014,0xb36014,0xeb6014};
    for (unsigned j=0;j<sizeof chips/sizeof chips[0];j++) {
        model_jedec=chips[j];
        ota_wr32(host+ST_META+8,model_jedec);
        ota_wr32(host+ST_META+28,stock_crc(0,host+ST_META,28));
        memcpy(nor,seed,sizeof nor);
        if (j<3) {
            assert(attempt(0)<0 && !calls && !memcmp(nor,seed,sizeof nor));
            continue;
        }
        assert(!attempt(0));
        assert(!memcmp(nor,seed,LDR_APP_LO) && !memcmp(nor+0xbd000,seed+0xbd000,8192));
        assert(!memcmp(nor+0xfd000,seed+0xfd000,12288));
        assert(erased(nor+0xb7000,0x6000));
        const unsigned protected[]={0xa3,0xa5,0xdf,0xe6,0xee,0xef};
        for (unsigned k=0;k<sizeof protected/sizeof *protected;++k) {
            unsigned off=protected[k]*ST_BLOCK;
            assert(!memcmp(nor+off,seed+off,ST_BLOCK) && !first_erase[protected[k]]);
        }
    }
    memcpy(result,nor,sizeof nor);
    // Pin, invalidation, first erase, body, last page, header, retirement and cleanup.
    unsigned total=calls, cuts=0;
    unsigned erases[256];
    memcpy(erases,first_erase,sizeof erases);
    // Reject even correctly transported but malformed directory/journal data
    // and a wrong physical slot before committing the transaction pin.
    const unsigned damaged[]={0xbf000+3068,0xc0000+3380,0xa1000+12,0x9af14,ST_META+27};
    for (unsigned j=0;j<sizeof damaged/sizeof *damaged;++j) {
        memcpy(nor,seed,sizeof nor);
        unsigned a=damaged[j], block=a & ~4095u;
        uint8_t *m=host+ST_META;
        for (unsigned pass=0;pass<2;++pass) {
            host[a]^=1;
            if (a<ST_META) ota_wr32(m+32+(block>>12)*4,stock_crc(0,host+block,4096));
            ota_wr32(m+12,stock_crc(0,m+32,1024));
            ota_wr32(m+28,stock_crc(0,m,28));
            if (!pass) assert(attempt(0)<0 && !calls && !memcmp(nor,seed,sizeof nor));
        }
    }
    if (pending(seed+0xb7f00)) {
        // Recompute the host sector table so the device's own checks run.
        const unsigned bad[]={0xb2000,0xb3020,0xb6fff,0xb7000,0xb7011,0xb7eff,
                              0xb7f00,0xb7f2c,0xb7f48,0xb7fff,0xb8100,0xb9200};
        for (unsigned j=0;j<sizeof bad/sizeof *bad;j++) {
            memcpy(nor,seed,sizeof nor);
            unsigned a=bad[j], off=a&~4095u;
            uint8_t *entry=host+ST_META+1088+(off>>12)*4;
            nor[a]^=1;
            ota_wr32(entry,stock_crc(0,nor+off,4096));
            assert(attempt(0)<0 && !calls);
            ota_wr32(entry,stock_crc(0,seed+off,4096));
        }
        // Cut exactly after B6 erase and before B7 (including the old request).
        memcpy(nor,seed,sizeof nor);
        assert(attempt(first_erase[0xb6])==-99);
        memset(nor+0xb6000,255,4096);
        assert(erased(nor+0xb2000,5*4096) && !memcmp(nor+0xb7000,seed+0xb7000,4096));
        assert(!attempt(0) && !memcmp(nor,result,sizeof nor));
    }
    for (unsigned i=1;i<=total;i++) {
        int residue=0;
        for (unsigned j=0xb2;j<=0xb9;j++) if (i==erases[j]) residue=1;
        if (!residue && i>4 && i<total-23 && i!=total/2 &&
            i!=erases[0xa1]+1 && i!=erases[0xbf]+1 && i!=erases[0xc0]+1) continue;
        ++cuts;
        memcpy(nor,seed,sizeof nor);
        assert(attempt(i)==-99);
        if (pending(nor+BACKUP_RECORD)) {
            assert(!attempt(0));
            assert(!memcmp(nor,result,sizeof nor));
        } else {
            assert(!memcmp(nor,result,0xba000));
            assert(!memcmp(nor+0xbd000,result+0xbd000,sizeof nor-0xbd000));
        }
    }
    printf("PASS factory writer at 0x%x, 6 IDs, 3 refusals, 5 corruptions, %u cuts\n",LDR_APP_LO,cuts);
}
