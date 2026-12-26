// SPDX-License-Identifier: GPL-3.0-only
// Foreground owns the single staging buffer. Local preset/chain operations
// already invalidate fx_upload.id before borrowing it.
enum { LIBRARY_ABORT=60, TRANSFER_USB=1, TRANSFER_BLE=2, TRANSFER_TIMEOUT=20000 };
static struct {
    uint32_t touched, generation;
    unsigned owner;
} transfer_lease;

static int transfer_active(void)
{
    if (!fx_upload.id) return 0;
    if (usb_ms-transfer_lease.touched>=TRANSFER_TIMEOUT ||
        (transfer_lease.owner==TRANSFER_USB && !usb.config) ||
        (transfer_lease.owner==TRANSFER_BLE && !bt_editor_owns(transfer_lease.generation))) {
        fx_upload.id=0;
        return 0;
    }
    return !fx_upload.committed || fx_upload.committed==STORAGE_READ;
}

static int library_upload_op(unsigned op)
{
#if COMPUTE_LIB6
    if (op==ED_BANK_IMPORT) return 1;
#endif
    return op==FX_BEGIN || op==FX_WRITE || op==FX_PERSIST || op==IR_PERSIST || op==LIBRARY_ABORT;
}

static __attribute__((noinline,minsize)) unsigned wireless_library_request(const uint8_t *p,unsigned n,unsigned generation,int authorized)
{
    if (!authorized || !bt_editor_owns(generation)) return 18;
    unsigned op=p[0], id=fx_u32(p+1);
    uint8_t reply[STORE_REPLY_BYTES];
    if (!library_upload_op(op)) {
        if (transfer_active()) return 20;
        return store_result(p,n,reply) ? reply[7] : FX_FORMAT;
    }
    int busy=transfer_active();
    if (busy && transfer_lease.owner!=TRANSFER_BLE) return 20;
    int own=fx_upload.id && transfer_lease.owner==TRANSFER_BLE &&
            transfer_lease.generation==generation;
    if (op==LIBRARY_ABORT) {
        if (n!=7 || !id || fx_u16(p+5)) return FX_FORMAT;
        if (own && fx_upload.id==id && !fx_upload.committed) fx_upload.id=0;
        return FX_OK;
    }
    if (op!=FX_BEGIN && (!own || fx_upload.id!=id)) return FX_ORDER;
    if (busy && fx_upload.id!=id) return 20;
    // The wireless library only stages persistent files, always in slot zero.
    if (op==FX_BEGIN && (n!=9 || p[7] || p[8])) return FX_FORMAT;
    if (op==FX_BEGIN && !own && id==fx_upload.id) fx_upload.id=0;
    store_dispatch(p,n,reply);
    unsigned rc=reply[7];
    if (!rc) {
        transfer_lease.owner=TRANSFER_BLE;
        transfer_lease.generation=generation;
        transfer_lease.touched=usb_ms;
    }
    return rc;
}


// Called before dispatching USB traffic, including legacy upload/restore opcodes.
static unsigned usb_transfer_request(const uint8_t *p)
{
    unsigned op=p[0];
    int busy=transfer_active();
    if (transfer_lease.owner==TRANSFER_BLE && fx_upload.id) {
        int read=op==FX_LIST || op==IR_LIST || op==FX_SLOT_COUNT || op==SPL_STATS ||
                 (op>=ED_STATE && op<=ED_NAMES) || op==ED_CHOICES ||
                 op==CP_STATE || op==CP_PREVIEW || op==ED_NAM_MODELS || op==ED_EVENTS || op==58;
        if (busy && !read) return 20;
        if (!read) fx_upload.id=0;
    }
    if (op==FX_BEGIN || op==STORAGE_READ ||
        (transfer_lease.owner==TRANSFER_USB && fx_upload.id && fx_u32(p+1)==fx_upload.id)) {
        transfer_lease.touched=usb_ms;
        transfer_lease.owner=TRANSFER_USB;
    }
    return FX_OK;
}
