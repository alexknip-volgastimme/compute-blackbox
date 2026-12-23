// SPDX-License-Identifier: GPL-3.0-only
// One request and one replayable reply per subscribed peripheral link.
// Fragment header: little-endian u32 serial, u8 offset, u8 total, then body.
// Serial increases within the physical connection. Direction is implicit in the GATT operation.
// Foreground services discovery, editor ATT requests, command execution and notifications.
static struct {
    volatile uint32_t generation;
    uint32_t current, completed, touched;
    uint8_t received, total, reply_size, sent, running;
    volatile uint8_t pending, subscribed, decision, requested, bonded;
    uint8_t request[BT_EDITOR_REQUEST], reply[BT_EDITOR_REPLY];
} ed;

// The fixed ATT bearer allows one outstanding request. Standard discovery
// requests fit in 23 bytes, editor writes in 3 + 6 + BT_EDITOR_REQUEST.
static struct {
    volatile uint8_t len, credit;
    uint8_t auth_error, retry, pdu[9+BT_EDITOR_REQUEST];
} att_work;

// Only one ATT request can be outstanding on the fixed bearer. Reuse its
// storage for an immediate response blocked by TX, without repeating writes.
static int ed_enqueue(const uint8_t *p,unsigned n)
{
    BtAttRecord *a=bt_last_request();
    a->reply=p[0];
    a->length=n;
    a->error=p[0]==1 ? p[4] : 0;
    bt_discovery.mtu=batt.mtu;
    if (!ble_ll_send(L2CAP_CID_ATT,p,n)) {
        a->flags|=BT_BUSY;
        return 0;
    }
    response_end=bll.wr;
    a->flags|=BT_QUEUED;
    return 1;
}

static void ed_response(const uint8_t *p,unsigned n)
{
    if (ed_enqueue(p,n)) return;
    if (n>sizeof att_work.pdu || bll.lproc==P_TERM) {
        bt_last_request()->flags|=BT_LOST;
        ++bt_discovery.lost;
        return;
    }
    ble_cpy(att_work.pdu,p,n);
    att_work.retry=1;
    RING_PUBLISH();
    att_work.len=n;
}

// WL82 fills TX buffers at the end of RX, not on ble_hw_tx_kick().
// Only the fixed five-byte challenge bypasses foreground ATT processing.
static int ed_auth_error(uint8_t op,uint16_t handle)
{
    unsigned n=att_error_value(batt.buf,op,handle,ATT_ERR_AUTHEN);
    if (!ed_enqueue(batt.buf,n)) return 0;
    auth_end=bll.wr;
    security[0].drained=0;
    ++security[0].admitted;
    return 1;
}

static int ed_defer_att(const uint8_t *p,unsigned n)
{
    unsigned op=p[0], handle=n>=3 ? ble_rd16(p+1) : 0;
    if ((op&0x41) || op==0x1e) return 0; // commands, responses, confirmation
    if (att_work.len || ((bt_last_request()->flags & (BT_QUEUED|BT_DRIVER))==BT_QUEUED && bll.rd!=response_end)) {
        ++bt_discovery.rejected;
        return 1; // keep the first transaction intact
    }
    int range=op==4 || op==6 || op==8 || op==0x10;
    int single=op==0x0a || op==0x0c || op==0x12 || op==0x16;
    BtAttRecord *a=&bt_discovery.requests[bt_discovery.next++ & 7u];
    *a=(BtAttRecord){.op=op,.size=n,.first=range || single ? handle : 0,
                     .last=range && n>=5 ? ble_rd16(p+3) : 0};
    bt_discovery.stage=5;
    int editor=handle==H_EDITOR_IO || handle==H_EDITOR_CCC;
    if (n>sizeof att_work.pdu || (!range && !(editor && (op==0x0a || op==0x0c || op==0x12)))) return 0;
    if ((op==0x0a && n!=3) || (op==0x0c && n!=5)) return 0;
    att_work.auth_error=editor && (op==0x0a || op==0x0c || op==0x12) && att_need_enc(handle);
    if (editor && !security[0].first_op && (op==0x0a || op==0x0c || op==0x12)) {
        security[0].first_op=op;
        security[0].first_handle=handle;
    }
    if (att_work.auth_error) {
        ++security[0].auth;
        if (ed_auth_error(op,handle)) return 1;
        ++security[0].deferred;
    }
    ble_cpy(att_work.pdu,p,n);
    RING_PUBLISH();
    att_work.len=n;
    return 1;
}

static void ed_event_credit(void) { att_work.credit=1; }

static void ed_reset(void)
{
#if BLE_CCM_CACHE_ROUNDS && !defined(BLE_AES_HW)
    ble_zero((uint8_t *)&ccm_schedule,sizeof ccm_schedule);
#endif
    att_work.len=att_work.credit=att_work.auth_error=att_work.retry=0;
    ++ed.generation;
    ed.current=ed.completed=ed.received=ed.total=ed.reply_size=ed.sent=0;
    ed.pending=ed.running=ed.subscribed=ed.requested=ed.bonded=ed.decision=0;
}

static uint8_t bonded_editor_ccc;

static void ed_subscribe(unsigned on)
{
    // CCC is subscription state. Permission and the replay watermark belong to the link.
    if (on) ++security[0].subscribed;
    ed.subscribed=on;
    if (ed.bonded) bonded_editor_ccc=on;
    if (!on) {ed.received=ed.pending=0; ed.sent=ed.reply_size;}
}

static uint8_t ed_write(const uint8_t *p,unsigned n)
{
    if (!ed.subscribed || !ble_ll_encrypted() || ble_ll_central()) return 0x08;
    if (n<=6 || n>batt.mtu-3u || !p[5] || p[5]>sizeof ed.request ||
        p[4]+n-6u>p[5]) return ATT_ERR_VAL_LEN;
    uint32_t serial=ble_rd32(p);
    if (!serial) return ATT_ERR_PDU;
    if (serial==ed.completed || ed.pending || ed.running) {
        // While executing or replaying, only accept the identical fragments.
        int cached=serial==ed.completed && !ed.received && !ed.pending && !ed.running;
        int executing=serial==ed.current && (ed.pending || ed.running);
        if ((!cached && !executing) || p[5]!=ed.total || !ble_eq(ed.request+p[4],p+6,n-6))
            return 0x0e;
        if (cached && p[4]+n-6u==p[5]) ed.sent=0;
        return 0;
    }
    if (serial<=ed.completed || serial<ed.current) return 0x0e;
    if (serial!=ed.current && p[4]) return ATT_ERR_OFFSET;
    if (bt_receipt_ms()-ed.touched>3000) ed.received=0;
    if (!p[4]) {ed.current=serial; ed.received=0; ed.total=p[5];}
    if (p[4]!=ed.received || p[5]!=ed.total) return ATT_ERR_OFFSET;
    ble_cpy(ed.request+ed.received,p+6,n-6);
    ed.received+=n-6;
    ed.touched=bt_receipt_ms();
    if (ed.received==ed.total) ed.pending=1;
    return 0;
}

static void ed_notify(void)
{
    if (!ed.subscribed || !ble_ll_encrypted() || ed.sent>=ed.reply_size) return;
    unsigned n=ble_min(ed.reply_size-ed.sent,batt.mtu-9u);
    if (ble_ll_tx_room()<9u+n+BLE_ATT_RESERVE) return;
    batt.buf[0]=0x1b;
    ble_wr16(batt.buf+1,H_EDITOR_IO);
    for (unsigned i=0;i<4;++i) batt.buf[3+i]=ed.completed>>(8*i);
    batt.buf[7]=ed.sent;
    batt.buf[8]=ed.reply_size;
    ble_cpy(batt.buf+9,ed.reply+ed.sent,n);
    if (ble_ll_send(L2CAP_CID_ATT,batt.buf,9+n)) ed.sent+=n;
}
