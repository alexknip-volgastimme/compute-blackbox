// SPDX-License-Identifier: GPL-3.0-only
// A foreground lease gates the Master ramp, never the DMA driver. Each
// storage command still owns its own drain, park and recovery.
enum { ED_MAINTENANCE=69, MAINTENANCE_USB=1, MAINTENANCE_BLE=2,
       MAINTENANCE_IDLE_MS=4000, MAINTENANCE_MAX_MS=10*60*1000 };
static struct {
    uint32_t token, generation, started, touched;
    uint8_t owner;
} maintenance;

static void maintenance_end(void)
{
    maintenance.token=0;
    fm1_irq_off();
    master.maintenance=0;
    if (active_mode>=0 && amp_state==AMP_READY) {
        master_ramp(&master,master.position);
        if (store_audio_restarted) store_audio_restarted=STORE_AUDIO_AUDIBLE;
    }
    fm1_irq_on();
}

static __attribute__((noinline,minsize)) void maintenance_service(void)
{
    if (!maintenance.token) return;
    uint32_t now=usb_ms;
    if (now-maintenance.touched>=MAINTENANCE_IDLE_MS ||
        now-maintenance.started>=MAINTENANCE_MAX_MS ||
        (maintenance.owner==MAINTENANCE_USB &&
         (!usb.config || usb.suspended || maintenance.generation!=usb.resets))
#if COMPUTE_BLE
        || (maintenance.owner==MAINTENANCE_BLE && !bt_editor_owns(maintenance.generation))
#endif
    ) maintenance_end();
}

static int maintenance_owns(unsigned owner,uint32_t generation)
{
    return maintenance.token && maintenance.owner==owner && maintenance.generation==generation;
}

static __attribute__((noinline,minsize)) unsigned maintenance_exchange(
    const uint8_t *p,unsigned n,unsigned owner,uint32_t generation)
{
    if (n!=7 || !fx_u32(p+1) || p[6] || p[5]>1) return FX_FORMAT;
    maintenance_service();
    uint32_t token=fx_u32(p+1);
    int own=maintenance_owns(owner,generation) && maintenance.token==token;
    if (p[5]) {
        if (own) maintenance_end();
        return FX_OK; // Also acknowledges retries after expiry.
    }
    if (own) return FX_OK;
    if (maintenance.token) return 20; // Another library transfer is in progress.
    if (resume_mode>=0) return FX_RESUME_FAILED;
    if (owner==MAINTENANCE_USB && (!usb.config || usb.suspended)) return FX_ORDER;
    maintenance.token=token;
    maintenance.owner=owner;
    maintenance.generation=generation;
    maintenance.started=maintenance.touched=usb_ms;
    fm1_irq_off();
    master.maintenance=1;
    master_ramp(&master,0);
    fm1_irq_on();
    return FX_OK;
}

static __attribute__((noinline,minsize)) void maintenance_reply(
    const uint8_t *p,unsigned n,unsigned owner,uint32_t generation,unsigned status)
{
    if (!maintenance_owns(owner,generation)) return;
    if (p[0]==ED_BANK) {
        if (n<9 || (p[7]!=BANK_READ && p[7]!=BANK_DELETE && p[7]!=BANK_SWITCH)) return;
    } else if (p[0]!=FX_REMOVE && p[0]!=IR_REMOVE && p[0]!=STORAGE_READ) return;
    if (status) maintenance_end();
    else maintenance.touched=usb_ms;
}
