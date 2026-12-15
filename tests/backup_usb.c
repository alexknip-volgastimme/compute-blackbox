// SPDX-License-Identifier: GPL-3.0-only
// Reuse the stock NOR, OTA wire, fault injection and restart model.
#define main stock_model_main
#include "stock.c"
#undef main
#include "../firmware/loader/backup.h"

static int run(unsigned op, unsigned packet)
{
    calls=requests=nr=ota_deadline=0;
    cut=op; drop=packet;
    if (setjmp(loss)) return -99;
    return backup_session();
}

int main(int argc,char **argv)
{
    assert(argc==5);
    assert(load(argv[1],nor,sizeof nor)==sizeof nor);
    limit=load(argv[2],host,sizeof host);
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
    host[0x4100]^=1;
    assert(run(0,0)<0 && !calls);
    host[0x4100]^=1;
    assert(!run(0,0));
    unsigned total=calls, reads=requests;
    assert(total>10 && reads>3000);
    for (unsigned i=1;i<=total;i+=i<5 || i>=total-22 ? 1 : 137) {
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
    for (unsigned i=1;i<reads;i+=723) {
        memcpy(nor,seed,sizeof nor);
        assert(run(0,i)<0 && pending(nor+OTA_RES));
        assert(!run(0,0));
    }
    ota_boot_cleanup();
    assert(!memcmp(nor,result,sizeof nor));
    printf("PASS backup writer, protected data, digest-bound resume, torn erase/program and USB loss (%u operations)\n",total);
}
