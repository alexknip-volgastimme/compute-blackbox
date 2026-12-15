// SPDX-License-Identifier: GPL-3.0-only
// Run the actual C service on the existing physical NOR and SysEx model.
static void interrupted(unsigned op,int resumable) {
    assert(op);
    memcpy(nor,seed,sizeof nor);
    calls=requests=0; cut=op;
    if (!setjmp(loss)) { session(); assert(0); }
    cut=0;
    assert(!memcmp(nor+ST_SAVED,seed+ST_SAVED,8192));
    assert(!memcmp(nor+ST_END,seed+ST_END,0x3000));
    if (!resumable) {
        // Never fake an SPL handoff after a torn head.
        assert(memcmp(nor,result,0x6000) && memcmp(nor,seed,0x6000));
        return;
    }
    unsigned r=0xfef00;
    while (r>4096 && !pending(nor+r)) r-=4096;
    assert(r==BACKUP_RECORD || r==OTA_RES);
    unsigned loader=ota_rd32(nor+r+72);
    assert(loader==(r==OTA_RES ? OTA_AREA : LAYOUT_STAGE));
    unsigned original=FROM_V20 ? LAYOUT_STAGE : OTA_AREA;
    assert(!memcmp(nor+loader+32,seed+original+32,ota_rd32(seed+original+8)-32));
    assert(!session() && !memcmp(nor,result,sizeof nor));
}

int main(int argc,char **argv) {
    assert((argc==5 || argc==6) && load(argv[1],nor,sizeof nor)==sizeof nor);
    if (!FROM_V20) {
        limit=load(argv[2],host,sizeof host);
        assert(!ota_session());
    }
    if (argc==6) {
        FILE *staged=fopen(argv[5],"wb");
        assert(staged && fwrite(nor,1,sizeof nor,staged)==sizeof nor && !fclose(staged));
    }
    memcpy(seed,nor,sizeof nor);
    limit=load(argv[3],host,sizeof host);
    calls=requests=0;
    for (unsigned i=0;i<256;i++) first_erase[i]=0;
    int rc=session();
    if (rc) fprintf(stderr,"layout refused %d after %u reads\n",rc,requests);
    assert(!rc);
    memcpy(result,nor,sizeof nor);
    if (!first_erase[0]) {
        assert(FROM_V20);
        for (unsigned a=0;a<LDR_APP_LO/ST_BLOCK;a++) assert(!first_erase[a]);
        assert(!memcmp(result,seed,LDR_APP_LO));
        assert(!memcmp(result+ST_SAVED,seed+ST_SAVED,8192));
        assert(!memcmp(result+ST_END,seed+ST_END,0x3000));
    } else {
        assert(first_erase[0]>first_erase[1] && first_erase[1]>first_erase[5]);
        if (!FROM_V20) {
            assert(first_erase[0xba]>1 && first_erase[0xba]<first_erase[0xbb]);
            assert(first_erase[0xbb]<first_erase[0xbc] && first_erase[0xbc]<first_erase[0xe4]);
            interrupted(1,1); // torn primary pin
            for (unsigned a=0xba;a<=0xbc;a++) interrupted(first_erase[a],1);
            interrupted(first_erase[0xe4]-2,1); // last page of alternate
            interrupted(first_erase[0xe4]-1,1); // torn publication CRC
            interrupted(first_erase[0xe4],1);
        }
        if (first_erase[6]) interrupted(first_erase[6]+1,1);
        if (first_erase[0x9f]) interrupted(first_erase[0x9f],1);
        if (!FROM_V20) {
            assert(first_erase[0xe4]<first_erase[0xe0]);
            interrupted(first_erase[0xbb]+1,1);
            interrupted(first_erase[0xe0],1);
        }
        if (first_erase[0xa3]) interrupted(first_erase[0xa3],1);
        if (first_erase[0xa5]) interrupted(first_erase[0xa5],1);
        interrupted(first_erase[5],0);
        interrupted(first_erase[0]+1,0);
    }
    memcpy(nor,seed,sizeof nor);
    calls=0;
    host[150]^=1; assert(session()<0 && !calls); host[150]^=1;
    nor[0xff040]^=1; assert(session()<0 && !calls); nor[0xff040]^=1;
#if !FROM_V20
    {
        nor[0xbb021]^=1; assert(session()<0 && !calls); nor[0xbb021]^=1;
        nor[PRIMARY_PIN]=nor[PRIMARY_PIN+32]=0; assert(session()<0 && !calls);
        memcpy(nor,seed,sizeof nor);
        host[ST_META+2080]^=1; assert(session()<0 && !calls); host[ST_META+2080]^=1;
    }
#endif
    nor[0xbe007]^=1; assert(session()<0 && !calls);
    FILE *out=fopen(argv[4],"wb");
    assert(out && fwrite(result,1,sizeof result,out)==sizeof result && !fclose(out));
}
