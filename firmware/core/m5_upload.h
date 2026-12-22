// SPDX-License-Identifier: GPL-3.0-only
// Called by the foreground after M-UPGRADE framing and checksum verification.
enum { FX_COMMAND = 0x48, FX_REPLY = 0x49, FX_BEGIN = 1, FX_WRITE, FX_COMMIT, FX_PERSIST, FX_LIST, FX_REMOVE, FX_ACTIVATE, FX_SERIAL, FX_SLOT_COUNT, FX_CLEAR_SLOT, IR_PERSIST, IR_LIST, SPL_STATS, IR_REMOVE };
enum { STORAGE_INFO=43, STORAGE_READ, STORAGE_PRESET, STORAGE_CHECK_PRESET, STORAGE_CLEAR, STORAGE_CHECK_FILE, STORAGE_PREFS, STORAGE_MICRO_PUT=51, STORAGE_LLP_PUT, STORAGE_LLP_CHECK,
       STORAGE_WORK_INFO, STORAGE_WORK_READ, STORAGE_WORK_PUT, STORAGE_WORK_LOAD };
static struct {
    uint32_t id;
    unsigned size, received, slot, parallel, committed;
} fx_upload;

#if COMPUTE_M7
static unsigned llp_work_upload(const uint8_t *p,unsigned n);
static unsigned llp_large_request(const uint8_t *p,unsigned n);
static void llp_forget(unsigned slot);
static unsigned llp_check_snapshots(const uint8_t *image,const uint8_t *data,unsigned n);
#endif
static unsigned fx_request(const uint8_t *p, unsigned n)
{
    if (n < 7) return FX_FORMAT;
    uint32_t id = fx_u32(p+1);
    unsigned offset = fx_u16(p+5);
    if (!id) return FX_ORDER;
    if (p[0] == FX_BEGIN) {
        if (n != 9 || offset < FX_HEADER+4 || offset > FX_CAPACITY ||
            p[7] >= FX_SLOTS || p[8] > 1) return FX_BOUNDS;
        if (id == fx_upload.id) {
            return offset == fx_upload.size && p[7] == fx_upload.slot &&
                   p[8] == fx_upload.parallel ? FX_OK : FX_ORDER;
        }
        fx_upload.id = id;
        fx_upload.size = offset;
        fx_upload.slot = p[7];
        fx_upload.parallel = p[8];
        fx_upload.received = fx_upload.committed = 0;
        return FX_OK;
    }
    if (id != fx_upload.id || fx_upload.committed==STORAGE_READ) return FX_ORDER;
    if (p[0] == FX_WRITE) {
        unsigned len = n-7;
        if (!len || len > 256 || offset > fx_upload.size || len > fx_upload.size-offset)
            return FX_BOUNDS;
        if (offset < fx_upload.received && len <= fx_upload.received-offset)
            return memcmp(fx_transfer+offset, p+7, len) ? FX_ORDER : FX_OK;
        if (offset != fx_upload.received) return FX_ORDER;
        memcpy(fx_transfer+offset, p+7, len);
        fx_upload.received += len;
        return FX_OK;
    }
#if COMPUTE_M6
#if COMPUTE_M7
    if (p[0]==STORAGE_WORK_PUT)
        return fx_upload.committed ? (fx_upload.committed==p[0] ? FX_OK : FX_ORDER) : llp_work_upload(p,n);
    if (p[0]==STORAGE_LLP_PUT || p[0]==STORAGE_LLP_CHECK)
        return fx_upload.committed ? FX_ORDER : llp_large_request(p,n);
    if (p[0]==STORAGE_MICRO_PUT || (p[0]==STORAGE_CHECK_FILE && fx_upload.slot==2)) {
        if (n!=7 || fx_upload.slot!=2 || offset!=fx_upload.size || offset!=fx_upload.received) return FX_ORDER;
        if (fx_upload.committed) return fx_upload.committed==p[0] ? FX_OK : FX_ORDER;
        unsigned rc=micro_validate_bank(fx_transfer,offset);
        if (rc || p[0]==STORAGE_CHECK_FILE) return rc;
        int mode=store_pause_audio();
        if (mode==-2) return FX_AUDIO_BUSY;
        rc=store_change_kind(1,fx_transfer,offset,0,STORE_MICRO);
        if (!rc) fx_upload.committed=p[0];
        return store_resume_audio(mode) ? rc : FX_MODE;
    }
    if (p[0]==STORAGE_CHECK_FILE) {
        if (fx_upload.size!=fx_upload.received) return FX_ORDER;
        if (fx_upload.slot) return n==7 ? lir_validate(fx_transfer,fx_upload.size) : FX_FORMAT;
        unsigned rc=fx_validate(fx_transfer,fx_upload.size);
        return rc ? rc : llp_check_snapshots(fx_transfer,p+7,n-7);
    }
    if (p[0]==IR_PERSIST) {
        if (n!=7 || offset!=fx_upload.size || offset!=fx_upload.received ||
            fx_upload.slot || fx_upload.parallel) return FX_ORDER;
        if (fx_upload.committed) return fx_upload.committed==IR_PERSIST ? FX_OK : FX_ORDER;
        if (!store_supported) return FX_IO;
        unsigned rc=lir_validate(fx_transfer,offset);
        if (rc) return rc;
        rc=store_edit_ir(fx_u16(fx_transfer+6),fx_transfer,offset,0);
        if (!rc) fx_upload.committed=IR_PERSIST;
        return rc;
    }
#endif
    if (p[0] == FX_PERSIST) {
        if (n != 7 || offset != fx_upload.size || offset != fx_upload.received) return FX_ORDER;
        if (fx_upload.committed == FX_UPDATE_PENDING) return FX_UPDATE_PENDING;
        if (fx_upload.committed) return fx_upload.committed == FX_PERSIST ? FX_OK : FX_ORDER;
        unsigned rc = store_edit(fx_u32(fx_transfer+12), fx_transfer, offset, 0);
        if (!rc) fx_upload.committed = FX_PERSIST;
        if (rc == FX_UPDATE_PENDING) fx_upload.committed = FX_UPDATE_PENDING;
        return rc;
    }
    if (fx_upload.committed == FX_PERSIST) return FX_ORDER;
#endif
    if ((p[0] != FX_COMMIT
#if COMPUTE_ADAPTIVE
         && p[0] != FX_SERIAL
#endif
         ) || n != 7 || offset != fx_upload.size ||
        offset != fx_upload.received) return FX_ORDER;
    if (fx_upload.committed) return fx_upload.committed == p[0] ? FX_OK : FX_ORDER;
    unsigned status =
#if COMPUTE_ADAPTIVE
        p[0] == FX_SERIAL ? fx_serial(fx_transfer, offset) :
#endif
        fx_install(fx_transfer, offset, fx_upload.slot, fx_upload.parallel);
    if (!status) {
#if COMPUTE_M7
        if (p[0]==FX_SERIAL)
            for (unsigned i=0;i<FX_SLOTS;++i)
                if (!fx_live.slot[i]) llp_forget(i);
#endif
        fx_upload.committed = p[0];
        panel_effect_open(p[0] == FX_SERIAL ? 0 : fx_upload.slot);
    }
    return status;
}

#if COMPUTE_M7
#include "split_service.h"
#endif
