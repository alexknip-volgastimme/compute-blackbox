// SPDX-License-Identifier: GPL-3.0-only
// Separate from the user bank. Append checksummed LLP records and rotate
// sectors only after the current sector fills. The seal is programmed last.
enum { LLP_WORK_OLD=0x31574c4c, LLP_WORK_MAGIC=0x32574c4c };
typedef struct {
    uint32_t magic, sequence, bank;
    uint8_t origin, dirty, reserved[2];
    LlpPreset preset;
    uint32_t crc;
} LlpWorking;
enum { LLP_WORK_ROWS=STORE_PAYLOAD/sizeof(LlpWorking), LLP_WORK_POSITIONS=2*LLP_WORK_ROWS };
_Static_assert(LLP_WORK_HI==0xa3000 && LLP_WORK_ROWS>=2,"working preset NOR area");
static unsigned work_next, work_sequence;
static int work_mounted;

static void llp_work_reset(void) { work_mounted=0; }

static unsigned llp_work_address(unsigned position)
{
    return LLP_WORK_LO+(position/LLP_WORK_ROWS)*M6_SECTOR+(position%LLP_WORK_ROWS)*sizeof(LlpWorking);
}

static int llp_work_valid(const LlpWorking *work)
{
    return work->magic==LLP_WORK_MAGIC && work->crc==llp_crc(work,sizeof *work) &&
           work->origin<=LLP_SLOTS && work->dirty<=1 && !work->preset.usb_extra && !work->preset.color_hi && llp_valid(&work->preset);
}

static unsigned llp_work_mount(LlpWorking *latest)
{
    latest->magic=0;
    unsigned next[2]={0,LLP_WORK_ROWS}, side=0;
    // LLW1 has a shorter stride. Never append over its last good row.
    for (unsigned i=0;i<LLP_WORK_POSITIONS;++i) {
        unsigned base=llp_work_address(i-i%LLP_WORK_ROWS), magic;
        // A torn first row may have no magic. Look for an LLW1 seal at
        // each historical offset, without assuming the sector is full.
        if (llp_read(base+i%LLP_WORK_ROWS*(20+LLP4_PRESET_BYTES),&magic,4)) return FX_IO;
        int old=magic==LLP_WORK_OLD;
        LlpWorking record;
        if (old) {
            unsigned n=20+LLP4_PRESET_BYTES;
            next[i/LLP_WORK_ROWS]=LLP_WORK_POSITIONS;
            if (llp_read(base+i%LLP_WORK_ROWS*n,&record,n)) return FX_IO;
            if (record.magic!=LLP_WORK_OLD || fx_u32((uint8_t *)&record+n-4)!=llp_crc(&record,n)) continue;
            memset((uint8_t *)&record+n-4,0,sizeof record-n+4);
            record.magic=LLP_WORK_MAGIC;
            record.crc=llp_crc(&record,sizeof record);
        } else if (llp_read(llp_work_address(i),&record,sizeof record)) return FX_IO;
        const uint8_t *bytes=(const uint8_t *)&record;
        unsigned at=0;
        while (at<sizeof record && bytes[at]==255) ++at;
        if (!old && at!=sizeof record && next[i/LLP_WORK_ROWS]<i+1) next[i/LLP_WORK_ROWS]=i+1;
        if (llp_work_valid(&record) && (!latest->magic || (int32_t)(record.sequence-latest->sequence)>0)) {
            *latest=record;
            side=i/LLP_WORK_ROWS;
        }
    }
    if (latest->magic) {
        latest->preset.usb_extra=latest->reserved[0]&3;
        latest->preset.color_hi=(latest->reserved[0]>>2)&1;
        latest->reserved[0]=0;
    }
    work_sequence=latest->magic ? latest->sequence : 0;
    work_next=next[side]<(side+1)*LLP_WORK_ROWS ? next[side] : (side^1)*LLP_WORK_ROWS;
    work_mounted=1;
    return FX_OK;
}

static unsigned llp_work_write(LlpWorking *work)
{
    if (!llp_valid(&work->preset)) return FX_FORMAT;
    if (!work_mounted) {
        LlpWorking latest;
        unsigned rc=llp_work_mount(&latest);
        if (rc) return rc;
    }
    unsigned at=work_next, addr=llp_work_address(at);
    work->magic=LLP_WORK_MAGIC;
    work->sequence=work_sequence+1;
    work->reserved[0]=work->preset.usb_extra|(work->preset.color_hi<<2);
    work->preset.usb_extra=0;
    work->preset.color_hi=0;
    work->crc=llp_crc(work,sizeof *work);
    int failed=(at%LLP_WORK_ROWS==0 && llp_erase(addr)) || llp_seal(addr,work,sizeof *work);
    work->preset.usb_extra=work->reserved[0]&3;
    work->preset.color_hi=(work->reserved[0]>>2)&1;
    work->reserved[0]=0;
    if (failed) {
        llp_work_reset();
        return FX_IO;
    }
    work_sequence=work->sequence;
    work_next=(at+1)%LLP_WORK_POSITIONS;
    return FX_OK;
}
