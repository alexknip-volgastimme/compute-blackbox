// SPDX-License-Identifier: GPL-3.0-only
#include "version.h"
// Black Box controls and chromatic meter adapted from the pinned OpenPocket
// openpocket.c and ui.h (see NOTICE.md). All UI operations run in foreground.
enum { KEY_FX = 1, KEY_HOME = 2, FOOT_UP = 4, FOOT_DOWN = 8, KEY_PUSH = 16,
       FEET = FOOT_UP | FOOT_DOWN, ROM_KEYS = KEY_HOME | KEY_FX };
enum { PLAY, SETTINGS, EDIT_VALUE, TUNER, FX_VIEW, FX_EDIT, CPU_VIEW, LLP_VIEW, CHAIN_VIEW, SETTINGS_HUB, DIRECT_VIEW, SETTINGS_GROUP, SETTING_PICK, LIVE_BANK, CONFIRM_VIEW, ABOUT_VIEW, BT_VIEW, SEQUENCE_VIEW, MASTER_EQ_VIEW, MIDI_VIEW };
enum { GATE_SERVICE, TUNER_SERVICE, USB_SERVICE,
#if COMPUTE_M5
       CPU_SERVICE,
#if COMPUTE_ADAPTIVE
       LATENCY_SERVICE,
#endif
#if COMPUTE_M7
       PRESET_SERVICE, CHAIN_SERVICE, PLAY_GATE_SERVICE, BUTTON_SERVICE, LOGO_SERVICE, DEFAULT_PAGE_SERVICE, SETUP_SERVICE,
#endif
       FX_SERVICE, SERVICE_COUNT = FX_SERVICE + FX_SLOTS
#else
       SERVICE_COUNT
#endif
};
enum { GATE_LEARN, GATE_ON, THRESHOLD, ATTACK, RELEASE, USB_SEND, OUTPUT, LATENCY_MODE, DSP_LIMIT };
static const char *const services[] = {"Smart Gate", "Tuner", "USB Audio"};
static const char *const fields[] = {"LEARN", "ON/OFF", "THRESHOLD", "ATTACK", "RELEASE", "USB send", "USB return", "Mode", "DSP LIMIT"};
static unsigned page, service, field, panel_dirty = 1;
#if COMPUTE_M7
static void tempo_tap(uint32_t ms);
static void tempo_mode_toggle(void);
static void tempo_adjust(int step);
#endif
static unsigned idle_pa, idle_ph, enc_last;
static int enc_partial;
enum { PH_PARA = (1u<<4) | (1u<<6), PH_MOD = (1u<<7) | (1u<<8) };
// TIMER5 is the single producer, the foreground the single consumer.
enum { ENC_QUEUE = 64, ENC_MOD = 1, ENC_PARA = 2 };
// read/write counters start at zero. Every published entry is written first.
static volatile int8_t encoder_events[ENC_QUEUE] __attribute__((section(".noinit")));
static volatile uint32_t encoder_read, encoder_write;
static int shown_note = -2, shown_cents;

// Sample on the 1 ms TIMER5 tick even while the foreground paints the LCD.
// The reference subtracts the quadrature table and uses four edges per detent.
#if COMPUTE_M7
enum { KEY_AMP=32, KEY_MOD=64, KEY_CAB=128, KEY_DLY=256, KEY_REV=512, PH_AMP=1u<<9 };
static volatile unsigned mod_used, para_used;
static volatile unsigned para_shift;
enum { PARA_SHIFT_TICKS=200000u*FM1_TICKS_PER_US };
enum { PARA_WAIT, PARA_CLICK, PARA_LONG };

static int panel_shift(unsigned keys,int use)
{
    if (use) {
        if (keys & KEY_MOD) mod_used=1;
        if (keys & KEY_PUSH) para_used=1;
    }
    return (keys & KEY_MOD) || ((keys & KEY_PUSH) && (para_shift || para_used));
}
static uint8_t mod_replace_preview, mod_replace_slot;
enum { PANEL_DOUBLE_TICKS=270000u*FM1_TICKS_PER_US, PANEL_HOLD_TICKS=700000u*FM1_TICKS_PER_US,
       REPLACE_HOLD_TICKS=1400000u*FM1_TICKS_PER_US };
static volatile uint32_t usb_ms;
static void auto_tap_begin(void);
static void auto_tap_service(void);
static void tap_reset(void);
static int tap_press(uint32_t ms);
static unsigned back_paint_pending, back_paint_page, back_paint_ticks;
static unsigned analog_key, live_mode, logo_enabled=1, default_live, live_fsw, recall_last, pref_edit, pref_error;
enum { ASK_LOAD, ASK_CREATE, ASK_SAVE_AS, ASK_CHAIN_REMOVE, ASK_DIRECT_REMOVE, ASK_REPLACE, ASK_NEW, ASK_SERIAL, ASK_BANK, ASK_CABINET };
enum { PRESET_AUTO_DISCARD, PRESET_FOOT_CONFIRM, PRESET_MANUAL_CONFIRM };
static unsigned preset_change=PRESET_FOOT_CONFIRM, keep_last_state;
static unsigned confirm_foot;
static int save_then_load=-1;
static void preset_confirm_foot(unsigned foot);
static uint8_t confirm_kind, confirm_choice, confirm_origin, confirm_slot, confirm_save;
static uint32_t confirm_revision;
static void confirm_open(unsigned kind, unsigned slot);
static unsigned confirm_push(void);
static unsigned request_preset(unsigned kind,unsigned slot);
// Foreground only. Zero means no queued recall, otherwise slot + 1.
static unsigned live_target, live_numbers;
static uint32_t live_turned;
static void live_turn(int step);
static void live_commit(void);
static void live_service(uint32_t ticks);
static void live_bank_open(void);
static void live_bank_turn(int step);
static void preset_step(int step);
static void tuner_prefs_service(void);
static uint32_t tuner_adjusted_at;
static int saved_reference_offset;
static int prefs_save(unsigned logo, unsigned live);
static uint8_t button_index, button_target, setup_cursor, in_setup;
enum { LLP_SAVE, LLP_LOAD, LLP_NEW_EMPTY, LLP_SAVE_AS, LLP_NAME, LLP_COLOR, LLP_SCENE, LLP_COPY_SCENE, LLP_BACK, LLP_MENU_COUNT,
       LLP_CHANNEL=LLP_MENU_COUNT, LLP_CC, LLP_BPM, LLP_MIDI_BPM, LLP_OVERCLOCK, LLP_LONG_TAP_MUTE };
static const char *const overclock_names[]={"OFF","AUTO","ON"};
enum { PRESET_GROUP, GLOBAL_GROUP, MASTER_EQ_ENTRY,
#if COMPUTE_BLE
       BT_ENTRY,
#endif
       ABOUT_ENTRY, HUB_COUNT };
#if COMPUTE_BLE
static void bt_open_menu(void);
static void bt_menu_turn(int step);
static void bt_menu_apply(void);
static void bt_rescan(void);
#endif
enum { LLP_SETTING=-1, BACK_SETTING=-3, GLOBAL_PICK=-4, MIDI_SETTING=-6, GLOBAL_FSW=6, GLOBAL_RECALL=7, GLOBAL_BANK=8, GLOBAL_VIEW=9 };
#ifndef external_midi_ready
#if COMPUTE_BLE
static int external_midi_ready(void);
#else
#define external_midi_ready() 0
#endif
#endif
static int live_preset_feet(void)
{
    if (live_fsw<2) return live_fsw;
    return live_fsw==2 ? external_midi_ready() : !external_midi_ready();
}
typedef struct {int8_t service; uint8_t field; const char *name;} SetupItem;
static const SetupItem preset_items[]={
    {BUTTON_SERVICE,0,"Panel buttons"},
    {LLP_SETTING,LLP_COLOR,"Color"},
    {MIDI_SETTING,0,"MIDI Assignments"},
    {GATE_SERVICE,GATE_LEARN,"Smart Gate"},
    {LLP_SETTING,LLP_BPM,"Master BPM"},{LLP_SETTING,LLP_MIDI_BPM,"MIDI BPM"},
    {LLP_SETTING,LLP_LONG_TAP_MUTE,"LONG TAP MUTE"},
    {USB_SERVICE,USB_SEND,"USB send"},{USB_SERVICE,OUTPUT,"USB return"},
    {LATENCY_SERVICE,LATENCY_MODE,"BASE LATENCY"},
    {LLP_SETTING,LLP_OVERCLOCK,"Overclock"},
    {LATENCY_SERVICE,DSP_LIMIT,"DSP limit"}
};
static const SetupItem global_items[]={
#if COMPUTE_LIB6
    {GLOBAL_PICK,GLOBAL_BANK,"PRESET BANK"},
#endif
    {GLOBAL_PICK,4,"MASTER RANGE"},{GLOBAL_PICK,5,"LATENCY OVERRIDE"},
    {GLOBAL_PICK,GLOBAL_VIEW,"LIVE VIEW"},
    {GLOBAL_PICK,GLOBAL_FSW,"LIVE FSW"},{GLOBAL_PICK,GLOBAL_RECALL,"RECALL SCENE"},
    {GLOBAL_PICK,0,"PRESET CHANGE"},{GLOBAL_PICK,1,"KEEP LAST STATE"},
    {MIDI_SETTING,0,"MIDI"},
    {GLOBAL_PICK,2,"MIDI CLOCK SOURCE"},{GLOBAL_PICK,3,"MIDI THRU"},
    {TUNER_SERVICE,0,"Tuner"},
    {DEFAULT_PAGE_SERVICE,0,"Default Page"},{LOGO_SERVICE,0,"Startup Logo"},
    {CPU_SERVICE,0,"CPU usage"}
};
static uint8_t setup_group;
static const char *const group_names[]={"PRESET SETTINGS","GLOBAL SETTINGS","MASTER EQ",
#if COMPUTE_BLE
                                      "BLUETOOTH",
#endif
                                      "ABOUT"};
static unsigned setup_count(void)
{
    if (setup_group==GLOBAL_GROUP) return 1+sizeof global_items/sizeof *global_items;
    return 1+sizeof preset_items/sizeof *preset_items - (preset_fixed_mode<0);
}
static const SetupItem *setup_item(unsigned i)
{
    static const SetupItem back={BACK_SETTING,0,"Back"};
    unsigned count=setup_count();
    i%=count;
    if (i==count-1) return &back;
    return &(setup_group==GLOBAL_GROUP ? global_items : preset_items)[i];
}
static void midi_panel(int step,int shift);
static void setup_open_item(void);
static void setup_pick_turn(int step,int shifted);
static void setup_pick_apply(void);
static void master_eq_turn(int step);
static void master_eq_push(void);
static void master_eq_open(void);
static const char *const button_names[]={"FX","AMP","MOD","DLY","REV","CAB"};
static void button_assign_turn(int step);
static void button_assign_push(void);
static void shortcut_gesture(unsigned key,int down,int released,uint32_t duration);
static void working_page(void);
static int working_screen(void);
static void direct_manage(void);
static void direct_turn(int step);
static void direct_push(void);
#endif

static void panel_encoder_tick(void)
{
    static const int8_t qdec[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
    unsigned next = FM1_PR(FM1_PC, FM1_IN) & 3;
    if (next == enc_last) return;
    if ((next ^ enc_last) == 3) enc_partial = 0; // phase skipped
    else enc_partial -= qdec[(enc_last << 2) | next];
    enc_last = next;
    if (enc_partial == 4 || enc_partial == -4) {
        int step = enc_partial / 4;
        // Capture the contacts at the detent while the LCD may delay polling.
        unsigned ph=FM1_PR(FM1_PH,FM1_IN)^idle_ph;
#if COMPUTE_M7
        unsigned shift_keys=(ph & PH_MOD ? KEY_MOD : 0) | (ph & PH_PARA ? KEY_PUSH : 0);
        panel_shift(shift_keys,1);
        unsigned modifiers=(shift_keys & KEY_MOD ? ENC_MOD : 0) |
                           (shift_keys & KEY_PUSH ? ENC_PARA : 0);
        step*=1+(int)modifiers;
#else
        if (ph & PH_MOD) step*=2;
#endif
        if (encoder_write - encoder_read < ENC_QUEUE) {
            encoder_events[encoder_write % ENC_QUEUE] = step;
            ++encoder_write;
        }
        enc_partial = 0;
    }
}

#if COMPUTE_M7
static unsigned llp_learning;
static void llp_learn(unsigned slot, unsigned control);
static void llp_panel_open(void);
static void llp_panel_turn(int step, int shifted);
static unsigned llp_panel_push(void);
static int name_is_open(void);
static void name_done(void);
static void llp_panel_foot(int step);
static int llp_active_for_feet(void);
static const char *panel_fx_notice;
static uint32_t panel_notice_at;
static void panel_notice(const char *text)
{
    panel_fx_notice=text;
    panel_notice_at=fm1_ticks();
    panel_dirty=1;
}
enum { BUTTON_NONE=6 };
static unsigned fx_from_chain, direct_key=BUTTON_NONE;
// A retired instance can be replaced at exactly the same SRAM address.
static unsigned shortcut_owner;
static void panel_default_page(void);
static void pref_saved(unsigned logo,unsigned value);
static void chain_panel_back(void);
static void chain_panel_open(void);
static void chain_recalled(void);
static int chain_present(unsigned slot);
static void chain_panel_turn(int step);
static void chain_panel_push(void);
static int chain_para_gesture(int down,unsigned gesture);
static void chain_panel_draw(void);
#endif

static void panel_init(void)
{
    unsigned push = PH_PARA | PH_MOD;
#if COMPUTE_M7
    push |= PH_AMP;
#endif
    FM1_PR(FM1_PA, FM1_DIR) |= 15;
    FM1_PR(FM1_PA, FM1_DIE) |= 15;
    FM1_PR(FM1_PA, FM1_PU) |= 15;
    FM1_PR(FM1_PC, FM1_DIR) |= 3;
    FM1_PR(FM1_PC, FM1_DIE) |= 3;
    FM1_PR(FM1_PC, FM1_PU) |= 3;
    FM1_PR(FM1_PH, FM1_DIR) |= push;
    FM1_PR(FM1_PH, FM1_DIE) |= push;
    FM1_PR(FM1_PH, FM1_PU) |= push;
    fm1_delay_ms(30);
    idle_pa = FM1_PR(FM1_PA, FM1_IN) & 15;
    idle_ph = FM1_PR(FM1_PH, FM1_IN) & push;
    enc_last = FM1_PR(FM1_PC, FM1_IN) & 3;
}

static void panel_home(void)
{
    fm1_irq_off();
    tuning = 0;
    fm1_irq_on();
#if COMPUTE_M7
    live_target=0;
    fx_from_chain=in_setup=0;
    save_then_load=-1;
    direct_key=BUTTON_NONE;
    working_page();
#else
    page = PLAY;
#endif
    panel_dirty = 1;
}

static void panel_open_tuner(void)
{
    int admitted=m3_admit(m3_load() | LOAD_TUNER);
    fm1_irq_off();
#if COMPUTE_M7
    unsigned was_tuning=tuning;
#endif
    tuning = 0;
    if (admitted) {
        tuner.count = tuner.lag = tuner.multiple = 0;
        tuner.sum = tuner.period = tuner.previous = tuner.before = 0.f;
        tuner.note = -1;
        tuner.cents = 0;
#if COMPUTE_M7
        if (!was_tuning) midi_voice_clear(midi_voice_instances);
#endif
        tuning = 1;
    }
    fm1_irq_on();
    page = TUNER; // the view also identifies an incompatible mode or load
    panel_dirty = 1;
}

static uint32_t gate_started;

// Admission walks the graph while ALNK keeps running.
static int panel_gate_admit(unsigned enabled)
{
    return !enabled || m3_admit(m3_load() | LOAD_GATE);
}

static void panel_gate_write(unsigned enabled, unsigned threshold)
{
    fm1_irq_off();
    if (gate.enabled!=enabled) gate.gain=1.f;
    gate.threshold=threshold;
    gate.enabled=enabled;
    fm1_irq_on();
}

static void panel_gate_learn(void)
{
    if (gate_listening) return;
    gate_started=fm1_ticks();
    fm1_irq_off();
    gate_learn=(GateLearn){0};
    gate_listening=1;
    fm1_irq_on();
    panel_dirty=1;
}

static void panel_gate_service(void)
{
    if (!gate_listening || (gate_learn.frames<GATE_LEARN_FRAMES &&
        fm1_ticks()-gate_started<3000000u*FM1_TICKS_PER_US)) return;
    fm1_irq_off();
    gate_listening=0;
    fm1_irq_on();
    unsigned code=gate_learn_result(&gate_learn);
    if (code) {
#if COMPUTE_ADAPTIVE
        int needs_enable=!(adaptive_services & LOAD_GATE);
#else
        int needs_enable=!gate.enabled;
#endif
        if (!needs_enable) panel_gate_write(1,code);
        else if (panel_gate_admit(1)) {
#if COMPUTE_ADAPTIVE
            SmartGate previous=gate;
#endif
            panel_gate_write(1,code);
#if COMPUTE_ADAPTIVE
            // The first admission only plans the change. Publish the service
            // now so a rejected start cannot leave a learned threshold behind.
            if (commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_SERVICES)) {
                fm1_irq_off();
                gate=previous;
                fm1_irq_on();
            }
#endif
        }
    }
    panel_dirty=1;
}

static void panel_gate_toggle(void)
{
    unsigned enabled=!gate.enabled;
    if (panel_gate_admit(enabled)) panel_gate_write(enabled,gate.threshold);
    panel_dirty = 1;
}

static unsigned wrapped(unsigned index, int step, unsigned count)
{
    return (index + count + step) % count;
}

#if COMPUTE_M5
static void panel_control_text(char *out,unsigned value,unsigned unit)
{
    if (unit==LLFX_UNIT_PITCH_ST) {
        int cents=((int)value-50)*48;
        if (cents<0) { *out++='-'; cents=-cents; }
        else if (cents) *out++='+';
        char *end=number(out,cents/100);
        if (cents%100) {
            *end++='.';
            *end++='0'+cents/10%10;
            *end++='0'+cents%10;
        }
        memcpy(end," ST",4);
    } else if (unit==LLFX_UNIT_DRY || unit==LLFX_UNIT_WET) {
        if (!value) { memcpy(out,"Mute",5); return; }
        if (value<LLFX_LEVEL_UNITY) { *out++='-'; value=LLFX_LEVEL_UNITY-value; }
        else { if (value>LLFX_LEVEL_UNITY) *out++='+'; value-=LLFX_LEVEL_UNITY; }
        memcpy(number(out,value)," dB",4);
    } else {
        char *end=number(out,value);
        if (unit==LLFX_UNIT_MS) memcpy(end," ms",4);
        if (unit==LLFX_UNIT_DUCK) memcpy(end,"%",2);
    }
}
#endif

#if COMPUTE_M5
static unsigned fx_selected, fx_field;
static int cpu0_percent = -1;
#if COMPUTE_M7
#include "sequence_panel.h"
#include "effect_menu.h"
#endif

#if COMPUTE_UNIFIED
static int nam_panel_model_step(FxInstance *inst,int step);
#endif
static void panel_effect_open(unsigned slot)
{
#if COMPUTE_M7
    direct_key=BUTTON_NONE;
    panel_fx_notice=0;
    fx_from_chain=page==CHAIN_VIEW || ((page==FX_VIEW || page==FX_EDIT) && fx_from_chain);
#endif
    fx_selected = slot;
    service = FX_SERVICE + slot;
    fx_field = 0;
    if (page != TUNER) page = FX_VIEW;
#if COMPUTE_M7
    fx_menu=0;
    fx_top[0]=0;
    if (fx_live.slot[slot]) {
        FxInstance *inst=fx_live.slot[slot];
        const uint8_t *u=fx_ui(inst->image);
        if (u && (u[0]&UI_TREE)) {
            FxMenu view;
            fx_field=FX_BACK+33; // The first visible row may be a forward reference.
            fx_menu_build(&view,inst);
            if (view.cursor==view.graph) seq_open(inst);
        } else {
            fx_field=fx_field_order(inst,0);
            if (page==FX_VIEW && fx_graph_title(inst) && !fx_step_index(inst,fx_field)) seq_open(inst);
        }
    }
#endif
    panel_dirty = 1;
}

#if COMPUTE_ADAPTIVE
// Empty-path 48 kHz reference, in latency_modes order. No DSP or USB latency.
static const char *const latency_labels[] = {"MINIMAL","0.8 ms","1.1 ms","1.8 ms","3.1 ms","5.8 ms"};
static uint8_t latency_edit, limit_edit;
static unsigned latency_index(void)
{
    for (unsigned i = 0; i < sizeof latency_modes / sizeof latency_modes[0]; ++i)
#if COMPUTE_M7
        if (latency_modes[i] == preset_fixed_mode) return i;
#else
        if (latency_modes[i] == fixed_mode) return i;
#endif
    return 0;
}
#endif

static const char *panel_service_name(void)
{
#if COMPUTE_ADAPTIVE
    if (service == LATENCY_SERVICE) return "BASE LATENCY";
#endif
#if COMPUTE_M7
    if (service == SETUP_SERVICE) return "Settings";
    if (service == DEFAULT_PAGE_SERVICE) return "Default Page";
    if (service == LOGO_SERVICE) return "Startup Logo";
    if (service == BUTTON_SERVICE) return "Panel buttons";
    if (service == PRESET_SERVICE) return "Presets";
    if (service == CHAIN_SERVICE) return "Effect chain";
    if (service == PLAY_GATE_SERVICE) return services[GATE_SERVICE];
#endif
    if (service == CPU_SERVICE) return "CPU usage";
    if (service >= FX_SERVICE) {
        static char label[18] = "Effect ";
        number(label+7, service-FX_SERVICE+1);
        return label;
    }
    return services[service];
}

static void panel_effect_turn(int step, int modifiers)
{
    FxInstance *inst = fx_live.slot[fx_selected];
    if (!inst) { panel_home(); return; }
    unsigned count = inst->image[32];
    int shifted=modifiers!=0;
#if COMPUTE_M7
    FxMenu view;
    unsigned before=fx_field;
    fx_menu_build(&view,inst);
    int held_edit=page==FX_VIEW && (modifiers & ENC_PARA);
    if ((page==FX_VIEW && !held_edit) || page==SEQUENCE_VIEW) {
        fx_navigate(&view,inst,step);
        return;
    }
    if (before!=fx_field) return;
    if (fx_field>=count || !fx_writable(inst,fx_field)) return;
    if (held_edit) {
        // Bypass and the sequence editor are actions, not editable values.
        if (!fx_field_visible(inst,fx_field) || fx_step_index(inst,fx_field)>=0) return;
        shifted=modifiers & ENC_MOD;
    }
#else
    if (!count) return;
    if (page==FX_VIEW) {
        fx_field=wrapped(fx_field,step,count);
        return;
    }
#endif
#if COMPUTE_M7
#if COMPUTE_UNIFIED
    if (nam_panel_model_step(inst,step)) return;
#endif
    FxControl c=fx_view_control(inst,fx_field);
    int current=fx_display_value(inst,fx_field);
    unsigned promoted=fx_meta_promoted(inst,fx_field);
    if (promoted>c.max) promoted=0;
    if (promoted && current>(int)c.min) {
        if (current==(int)promoted) current=c.min+c.step;
        else if (current<(int)promoted) current+=c.step;
    }
#else
    FxControl c=fx_control(inst->image,fx_field);
    int current=fx_get(inst,fx_field);
#endif
    int value = current + step*(int)c.step*(shifted ? (c.unit==LLFX_UNIT_MS ? 50 : 10) : 1);
#if COMPUTE_M7
    if (page==FX_EDIT && inst->foot_cc==fx_field+1) {
        if (llp_learning) {llp_learning=0; return;}
        if (value<0 || value>127) {
            llp_learn(fx_selected,fx_field+(fx_field>=LLP_BYPASS_CONTROL));
            return;
        }
    }
#endif
    if (value < (int)c.min) value = c.min;
    if (value > (int)c.max) value = c.max;
#if COMPUTE_M7
    if (promoted && value>(int)c.min) {
        if (value==(int)(c.min+c.step)) value=promoted;
        else if (value<=(int)promoted) value-=c.step;
    }
#endif
#if COMPUTE_M7
    // A coarser page can give adjacent wire positions the same label.
    const uint8_t *alt=fx_ui_rule(inst,fx_field,UI_ALT);
    if (alt && step && !promoted) {
        int mode=fx_get(inst,alt[2]-1);
        char a[12],b[12];
        const char *from=fx_label_part(fx_choice(inst->image,fx_field,current),mode,a);
        int stride=step<0 ? -(int)c.step : (int)c.step;
        while (value!=current) {
            const char *to=fx_label_part(fx_choice(inst->image,fx_field,value),mode,b);
            unsigned i=0;
            while (from[i] && from[i]==to[i]) ++i;
            if (from[i]!=to[i]) break;
            value+=stride;
            if (value<(int)c.min || value>(int)c.max) return;
        }
    }
    if (fx_edit_control(inst,fx_field,value,0)) panel_notice(adaptive_reason);
#else
    fm1_irq_off();
    fx_put(inst->image, inst->value, fx_field, value);
    fm1_irq_on();
#endif
}
#else
#define panel_service_name() services[service]
#endif

#if COMPUTE_BLE
static int editor_prompt_turn(void);
static int editor_prompt_buttons(unsigned keys,unsigned up);
#endif
#if COMPUTE_M7
// The host can negotiate a stream during admission. Never publish a pair
// planned for different endpoints, even for an edit of just one direction.
static unsigned set_usb_routes(unsigned send,unsigned ret)
{
    if (send>SEND_OUTPUT || ret>RETURN_OUTPUT) return FX_BOUNDS;
    unsigned io=adaptive_usb_request;
    if (io) {
        unsigned load=usb_services_for(io | (gate.enabled ? LOAD_GATE : 0),send,ret);
        DmaDecision d=plan_graph(&fx_live,load,fixed_mode,dsp_limit);
        if (d.mode<0) {adaptive_notice(d.reason); return FX_MODE;}
    }
    fm1_irq_off();
    int valid=io==adaptive_usb_request;
    if (valid) {send_gated=send; usb_return=ret;}
    fm1_irq_on();
    return valid ? FX_OK : FX_ORDER;
}
#endif
static __attribute__((noinline,minsize)) void panel_adjust(int step, int modifiers)
{
    int shifted=modifiers!=0;
#if COMPUTE_BLE
    if (editor_prompt_turn()) return;
#endif
#if COMPUTE_M7
    if (page==SEQUENCE_VIEW) { seq_adjust(step,!!(modifiers & ENC_PARA)); return; }
    if (tap_mode) {tempo_adjust(step); return;}
#endif
    if (page == TUNER) {
#if COMPUTE_M7
        int hz=TUNE_A4_DEFAULT+tuner.reference_offset+step;
        if (hz>=TUNE_A4_MIN && hz<=TUNE_A4_MAX) {
            tuner.reference_offset=hz-TUNE_A4_DEFAULT;
            tuner_adjusted_at=fm1_ticks();
            panel_dirty=1;
        }
#endif
        return;
    }
#if COMPUTE_M5
#if COMPUTE_M7
    if (page==PLAY) { live_turn(step); return; }
    if (page==LIVE_BANK) {live_bank_turn(step); panel_dirty=1; return;}
    if (page==CONFIRM_VIEW) {
        confirm_choice=wrapped(confirm_choice,step,confirm_save ? 3 : 2);
        panel_dirty=1;
        return;
    }
    if ((page==SETTINGS || page==EDIT_VALUE) && (service==LOGO_SERVICE || service==DEFAULT_PAGE_SERVICE)) {
        if (page==EDIT_VALUE) pref_edit^=1;
        panel_dirty=1; return;
    }
    if (page==SETTINGS_HUB) {setup_group=wrapped(setup_group,step,HUB_COUNT); panel_dirty=1; return;}
#if COMPUTE_BLE
    if (page==BT_VIEW) {bt_menu_turn(step); return;}
#endif
    if (page==ABOUT_VIEW) return;
    if (page==SETTINGS_GROUP) {setup_cursor=wrapped(setup_cursor,step,setup_count()); panel_dirty=1; return;}
    if (page==MIDI_VIEW) {midi_panel(step,shifted); panel_dirty=1; return;}
    if (page==SETTING_PICK) {setup_pick_turn(step,shifted); panel_dirty=1; return;}
    if (page==MASTER_EQ_VIEW) {master_eq_turn(step); panel_dirty=1; return;}
    if ((page==SETTINGS || page==EDIT_VALUE) && service==BUTTON_SERVICE) { button_assign_turn(step); panel_dirty=1; return; }
    if (page == DIRECT_VIEW) { direct_turn(step); panel_dirty=1; return; }
    if (page == CHAIN_VIEW) { chain_panel_turn(step); panel_dirty=1; return; }
    if (page == LLP_VIEW) { llp_panel_turn(step, shifted); panel_dirty=1; return; }
#endif
    if (page == CPU_VIEW) {
#if FM1_CPU1_RECORD
        cpu_diag_page=wrapped(cpu_diag_page,step,CPU_DIAG_PAGES);
        panel_dirty=1;
#endif
        return;
    }
    if (page == FX_VIEW || page == FX_EDIT) panel_effect_turn(step, modifiers);
#if !COMPUTE_M7
    else if (page == PLAY) {
        do service=wrapped(service,step,SERVICE_COUNT);
        while (service>=FX_SERVICE && !fx_live.slot[service-FX_SERVICE]);
        if (service>=FX_SERVICE) fx_selected=service-FX_SERVICE;
    }
#endif
#else
    if (page == PLAY) service = wrapped(service, step, SERVICE_COUNT);
#endif
#if COMPUTE_ADAPTIVE
    else if (service == LATENCY_SERVICE) {
        if (page == SETTINGS) {
#if COMPUTE_M7
            field = preset_fixed_mode >= 0 && field == LATENCY_MODE ? DSP_LIMIT : LATENCY_MODE;
#else
            field = fixed_mode >= 0 && field == LATENCY_MODE ? DSP_LIMIT : LATENCY_MODE;
#endif
        } else if (field == LATENCY_MODE) {
            latency_edit = wrapped(latency_edit, step, sizeof latency_modes / sizeof latency_modes[0]);
        } else if ((step > 0 && limit_edit < 90) || (step < 0 && limit_edit > 50)) {
            int v = (int)limit_edit + step*(shifted ? 10 : 1);
            limit_edit = v < 50 ? 50 : v > 90 ? 90 : v;
        }
    }
#endif
    else if (page == SETTINGS) {
        unsigned first = service == GATE_SERVICE ? GATE_LEARN : USB_SEND;
        unsigned count = service == GATE_SERVICE ? USB_SEND - GATE_LEARN : OUTPUT - USB_SEND + 1;
        field = first + wrapped(field-first, step, count);
#if COMPUTE_M7
    } else if (field==USB_SEND || field==OUTPUT) {
        unsigned send=field==USB_SEND ? wrapped(send_gated,step,3) : send_gated;
        unsigned ret=field==OUTPUT ? wrapped(usb_return,step,3) : usb_return;
        set_usb_routes(send,ret);
#endif
    } else {
#if !COMPUTE_M7
        fm1_irq_off();
        if (field == USB_SEND) send_gated = step > 0;
        else if (field == OUTPUT) {
#if COMPUTE_ADAPTIVE
            unsigned desired = step > 0 ? m3_load() | LOAD_REAMP : m3_load() & ~LOAD_REAMP;
            if (m3_admit(desired)) reamp = step > 0;
#else
            if (step < 0 || m3_admit(m3_load() | LOAD_REAMP)) reamp = step > 0;
#endif
        } else
#endif
        {
            unsigned *value = field == THRESHOLD ? &gate.threshold :
                              field == ATTACK ? &gate.attack : &gate.release;
            unsigned limit = field == THRESHOLD ? GATE_THRESHOLDS : GATE_CHOICES;
            const uint8_t *order=field==THRESHOLD ? gate_threshold_order :
                                 field==ATTACK ? gate_attack_order : gate_release_order;
            int v=(int)gate_position(order,*value)+step*(shifted ? 10 : 1);
            if (field==THRESHOLD) gate_listening=0;
            *value=order[v<0 ? 0 : (unsigned)v>=limit ? limit-1 : (unsigned)v];
        }
#if !COMPUTE_M7
        fm1_irq_on();
#endif
    }
    panel_dirty = 1;
}

static void panel_turn(int step) { panel_adjust(step, 0); }

static __attribute__((noinline,minsize)) void panel_push(void)
{
    if (page == TUNER) panel_home();
#if COMPUTE_M5
#if COMPUTE_M7
    else if (page==PLAY) { if (live_target) live_commit(); else live_bank_open(); }
    else if (page==CONFIRM_VIEW) confirm_push();
    else if (page==LIVE_BANK) llp_panel_push();
#if COMPUTE_BLE
    else if (page==BT_VIEW) bt_menu_apply();
#endif
    else if (page==SETTINGS_HUB) {
        switch (setup_group) {
#if COMPUTE_BLE
        case BT_ENTRY: bt_open_menu(); break;
#endif
        case MASTER_EQ_ENTRY: master_eq_open(); break;
        case ABOUT_ENTRY: page=ABOUT_VIEW; break;
        default: setup_cursor=0; page=SETTINGS_GROUP; break;
        }
    }
    else if (page==SETTINGS_GROUP) setup_open_item();
    else if (page==ABOUT_VIEW) chain_panel_back();
    else if (page==MIDI_VIEW) midi_panel(0,0);
    else if (page==EDIT_VALUE && service==USB_SERVICE) return;
    else if (page==SETTING_PICK) setup_pick_apply();
    else if (page==MASTER_EQ_VIEW) master_eq_push();
    else if ((service==LOGO_SERVICE || service==DEFAULT_PAGE_SERVICE) && (page==SETTINGS || page==EDIT_VALUE)) {
        unsigned is_logo=service==LOGO_SERVICE;
        unsigned current=is_logo ? logo_enabled : default_live;
        pref_error=0;
        if (page==SETTINGS) {pref_edit=current; page=EDIT_VALUE;}
        else {
            if (page==EDIT_VALUE && pref_edit!=current) {
                pref_error=prefs_save(is_logo ? pref_edit : logo_enabled,is_logo ? default_live : pref_edit)!=0;
                if (!pref_error) pref_saved(is_logo,pref_edit);
            }
            if (page==EDIT_VALUE && !is_logo && !pref_error) {panel_default_page(); return;}
            page=in_setup && !pref_error ? SETTINGS_GROUP : SETTINGS;
        }
    }
    else if (service==BUTTON_SERVICE && (page==SETTINGS || page==EDIT_VALUE)) button_assign_push();
    else if (page == LLP_VIEW) llp_panel_push();
    else if (page == CHAIN_VIEW) chain_panel_push();
    else if (page == DIRECT_VIEW) direct_push();
#endif
#if !COMPUTE_M7
    else if (page==PLAY && service>=FX_SERVICE) {
        if (fx_live.slot[service-FX_SERVICE]) panel_effect_open(service-FX_SERVICE);
    }
#endif
    else if (page == FX_VIEW || page == FX_EDIT) {
        if (!fx_live.slot[fx_selected]) panel_home();

#if COMPUTE_M7
        else if (llp_learning) llp_learning=0;
        else if (fx_menu_press(fx_live.slot[fx_selected])) panel_dirty=1;
        else if (fx_field==fx_live.slot[fx_selected]->image[32]) {
            if (fx_toggle(fx_selected)) panel_notice(adaptive_reason);
        }
        else if (fx_step_index(fx_live.slot[fx_selected],fx_field)==0) seq_open(fx_live.slot[fx_selected]);
        else if (!fx_writable(fx_live.slot[fx_selected],fx_field)) return;
#endif
        else if (fx_live.slot[fx_selected]->image[32]) page = page == FX_VIEW ? FX_EDIT : FX_VIEW;
    }
#if COMPUTE_ADAPTIVE
    else if (service == LATENCY_SERVICE && page == PLAY) {
        field = LATENCY_MODE;
        page = SETTINGS;
    } else if (service == LATENCY_SERVICE && page == SETTINGS) {
        latency_edit = latency_index();
        limit_edit = dsp_limit;
        page = EDIT_VALUE;
    } else if (service == LATENCY_SERVICE && page == EDIT_VALUE) {
#if COMPUTE_M7
        if (!set_latency(latency_modes[latency_edit],limit_edit))
            page = in_setup ? SETTINGS_GROUP : SETTINGS;
#else
        set_latency(latency_modes[latency_edit],limit_edit);
        page = SETTINGS;
#endif
    }
#endif
    else if (page == PLAY && service == CPU_SERVICE) page = CPU_VIEW;
    else if (page == CPU_VIEW) {
#if COMPUTE_M7
        back_paint_ticks=0;
#endif
        fm1_irq_off();
        dma_meter = (DmaMeter){.fault_base = dma.stats ? dma.stats->faults : 0};
        fm1_irq_on();
    }
#endif
    else if (page == PLAY && service == TUNER_SERVICE) panel_open_tuner();
    else if (page == PLAY) {
        field = service == GATE_SERVICE ? GATE_LEARN : USB_SEND;
        page = SETTINGS;
    } else if (page == SETTINGS && field == GATE_ON) panel_gate_toggle();
    else if (page == SETTINGS && field == GATE_LEARN) panel_gate_learn();
    else page = page == SETTINGS ? EDIT_VALUE : SETTINGS;
    panel_dirty = 1;
}

#if COMPUTE_M7
// Foreground only. LCD initialization finishes in INVON (normal colors).
static uint8_t lcd_inverted, foot_up_invert;
static void panel_lcd_invert(unsigned active)
{
    if (active==lcd_inverted) return;
    // Finish pixel DMA before lcd_cmd changes CS and D/C.
    lspi_wait();
    lcd_cmd(active ? 0x20 : 0x21, NULL, 0);
    lcd_inverted=active;
}
enum { PANEL_RECOVERY=1, PANEL_EDITOR_PROMPT };
#endif

#if COMPUTE_M7
static unsigned panel_live_navigation(void)
{
    if (!live_mode || page==TUNER) return 0;
    if (page==CONFIRM_VIEW) return 3;
    if (page==PLAY && live_preset_feet()) return 2;
    return llp_active_for_feet();
}
#endif

// Navigation occurs on release. Consume both chord releases before rearming.
// HOME + FX retains ROM recovery.
static __attribute__((noinline,minsize)) int panel_buttons(unsigned keys, uint32_t ticks)
{
    static unsigned previous, stable;
    static uint8_t foot_chord, home_fired, rom_chord;
    static uint32_t feet_since, home_since, rom_since;
#if COMPUTE_M7
    static uint32_t home_release, key_since[6], push_since;
    static uint16_t held, drain_keys;
    static uint8_t push_pending, push_page;
    static struct {
        uint32_t at, right_at;
        uint8_t single, long_press, contact, context, epoch, releasing;
        uint8_t tap_entry; // The current press opened TAP or AUTO TAP.
        uint8_t hold_mode; // 0 until a fresh solo press, otherwise 1 + live_mode.
    } foot;
    // A foot or HOME press owns the gesture from its first edge, before
    // debounce or a delayed HOME single-click can race the recall timer.
    if (keys & ~KEY_PUSH) live_target=0;
    drain_keys &= keys;
    keys &= ~drain_keys;
    enum { FOOT_HOLD_TICKS=300000u*FM1_TICKS_PER_US, AUTO_TAP_HOLD_TICKS=1200000u*FM1_TICKS_PER_US };
    static const uint16_t key_bits[]={KEY_FX,KEY_AMP,KEY_MOD,KEY_DLY,KEY_REV,KEY_CAB};
    static uint8_t pending_tap, second_tap;
    if (page!=SEQUENCE_VIEW && pending_tap && !(stable & KEY_HOME) && ticks-home_release>=PANEL_DOUBLE_TICKS) {
        pending_tap=0;
        if (working_screen()) {live_mode^=1; panel_home();}
    }
#endif
#if COMPUTE_M7
    // Qualify PARA independently so a bouncing shortcut cannot discard its edge.
    unsigned raw=keys, changes=keys^previous;
    previous=keys;
    unsigned unsettled=(changes & KEY_PUSH) | (changes & ~KEY_PUSH ? ~(unsigned)KEY_PUSH : 0u);
    keys=(keys & ~unsettled) | (stable & unsettled);
#else
    if (keys != previous) { previous = keys; return 0; }
#endif
    unsigned down = keys & ~stable, up = stable & ~keys;
    stable = keys;
#if COMPUTE_M7
    // Release and overlays can return early. A cancelled gesture stays
    // disarmed until the next press, even if a chord loses one contact.
    if (keys!=FOOT_UP || tap_mode || page==SEQUENCE_VIEW || foot.hold_mode!=1+live_mode) {
        foot.hold_mode=0;
        foot_up_invert=0;
    }
    unsigned live_nav=0;
    if ((raw|keys|up) & FOOT_UP) {
        live_nav=panel_live_navigation();
        unsigned context=(page+1) | (live_mode<<5) | (live_nav<<6);
        // Bind the target at the same raw edge that starts the hold clock.
        // A recall during debounce must not arm a different scene or effect.
        if (!foot.context) {
            foot.right_at=ticks;
            foot.context=context;
            foot.epoch=fx_foot_epoch;
        }
        int cancelled=tap_mode || foot.epoch!=fx_foot_epoch || foot.context!=context;
        if (foot.contact && (cancelled || (up & FOOT_UP))) {
            fx_foot(LLFX_FOOT_UP,FX_FOOT_RELEASE);
            foot.contact=0;
        }
        if (cancelled && !tap_mode) {
            foot.context=0xff; // Latch cancellation until a confirmed release.
            down &= ~FOOT_UP;
        }
        if (cancelled && foot.single==FOOT_UP)
            foot.single=foot.long_press=foot.hold_mode=foot_up_invert=0;
    }
    // A single low sample during debounce does not start a new gesture.
    if (!((raw|changes|keys) & FOOT_UP)) foot.context=0;
#if COMPUTE_BLE
    if (editor_prompt_buttons(keys,up)) {
        pending_tap=second_tap=push_pending=foot_up_invert=0;
        return PANEL_EDITOR_PROMPT;
    }
#endif
    unsigned para_consumed=para_used, mod_consumed=mod_used;
    if (!((keys|raw) & KEY_PUSH)) para_shift=para_used=0;
    if (!((keys|raw) & KEY_MOD)) mod_used=0;
    if (page==SEQUENCE_VIEW && !((keys|up)&KEY_HOME) && !rom_chord) {
        pending_tap=second_tap=held=mod_replace_preview=0;
        foot.single=foot_chord=foot.long_press=rom_chord=0;
        if (down & ~KEY_PUSH) {
            // Return to the preceding menu item, never to a GRAPH launcher.
            if (seq_current()) panel_effect_turn(-1-(int)seq.cursor,0);
        }
        else {
            if (down & KEY_PUSH) push_pending=1;
            if (up & KEY_PUSH) {
                if (push_pending && !para_consumed && !seq.resizing) seq_click();
                seq.resizing=0;
                panel_dirty=1;
                push_pending=0;
            }
        }
        if (page!=SEQUENCE_VIEW) {
            drain_keys=keys|raw;
            previous=stable=push_pending=para_shift=para_used=mod_used=0;
        }
        return 0;
    }
    int chord=(keys & ROM_KEYS)==ROM_KEYS || rom_chord || (!tap_mode && (keys & FEET)==FEET);
    if (chord) {
        push_pending=0;
        mod_replace_preview=0;
        if (keys & KEY_MOD) mod_used=1;
        // A chord takes ownership until both contacts are released.
        foot.single=foot.long_press=foot.tap_entry=0;
        if (tap_mode) tempo_mode_toggle();
    }
#endif
    if ((keys & ROM_KEYS) == ROM_KEYS) {
#if COMPUTE_M7
        pending_tap=second_tap=0;
#endif
        if (!rom_chord) { rom_since = ticks; rom_chord = 1; }
        return ticks - rom_since >= 2000000u * FM1_TICKS_PER_US;
    }
    if (rom_chord) {
        if (!(keys & ROM_KEYS)) rom_chord = 0;
        return 0;
    }
#if COMPUTE_M7
    if (!tap_mode && foot.single==FOOT_DOWN && (raw & FEET)!=FEET && ticks-foot.at>=FOOT_HOLD_TICKS) {
        tempo_mode_toggle();
        foot.tap_entry=1;
        pending_tap=second_tap=push_pending=held=mod_replace_preview=0;
    }
    if (tap_mode) {
        if (down & FOOT_DOWN) {
            foot.single=FOOT_DOWN;
            foot.at=ticks;
            foot.tap_entry=0;
        }
        if (foot.single==FOOT_DOWN && (keys & FOOT_DOWN) &&
            ticks-foot.at>=AUTO_TAP_HOLD_TICKS && !(auto_tap.mode & AUTO_LISTEN)) {
            auto_tap_begin();
            foot.tap_entry=1;
        }
        if (auto_tap.mode & AUTO_LISTEN) auto_tap_service();
        unsigned panel_exit=down & (KEY_HOME|KEY_PUSH|KEY_FX|KEY_AMP|KEY_MOD|KEY_DLY|KEY_REV|KEY_CAB);
        unsigned foot_exit=((down & FOOT_DOWN) && (keys & FOOT_UP)) ||
            ((up & FOOT_DOWN) && foot.single==FOOT_DOWN && !foot.tap_entry);
        if (panel_exit || foot_exit) {
            foot.single=foot.long_press=foot.tap_entry=0;
            tempo_mode_toggle();
            // The overlay owns these contacts through release.
            drain_keys=keys|raw;
            previous=stable=0;
            return 0;
        }
        if (up & FOOT_DOWN) foot.single=foot.long_press=foot.tap_entry=0;
        if (!(auto_tap.mode & AUTO_LISTEN) && (down & FOOT_UP)) tempo_tap(usb_ms);
        return 0;
    }
#endif
    if ((keys & FEET) == FEET) {
        if (!foot_chord) { feet_since = ticks; foot_chord = 1; }
        if (foot_chord == 1 && ticks - feet_since >= 700000u * FM1_TICKS_PER_US) {
            if (page == TUNER) panel_home(); else panel_open_tuner();
            foot_chord = 2;
        }
        return 0;
    }
    if (foot_chord) {
        if (!(keys & FEET)) foot_chord = 0;
        up &= ~FEET;
    }
#if COMPUTE_M7
    unsigned released=up & FEET;
    up &= ~FEET;
    if (foot.single) {
        // The first raw release can qualify a hold while the debouncer still
        // owns the contact. Later polls cannot lengthen an observed short tap.
        if (!foot.long_press && ticks-foot.at>=FOOT_HOLD_TICKS &&
            (foot.single!=FOOT_UP ||
             (!foot.releasing && (keys & (raw|changes) & FOOT_UP) && !(raw & FOOT_DOWN)))) {
            foot.long_press=1;
            // CHAIN and LIVE share the same local contact. Until the
            // threshold even a latch or a retrigger must see no edge.
            if (foot.single==FOOT_UP && page!=TUNER) {
                fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS);
                foot.contact=1;
            }
        }
        if (released & foot.single) {
            if (!foot.long_press) up |= foot.single;
            foot.single=foot.long_press=0;
        }
    }
    // One high sample during release bounce must not stretch a short
    // tap past 300 ms. Require a stable high before rearming the hold.
    if (!(raw & FOOT_UP)) foot.releasing=1;
    else if (!(changes & FOOT_UP)) foot.releasing=0;
    if (!foot_chord && (down & FEET)) {
        foot.single=down & FEET;
        foot.at=foot.single==FOOT_UP ? foot.right_at : ticks;
        if (keys==FOOT_UP) foot.hold_mode=1+live_mode;
    }
    if (foot.hold_mode && foot.single==FOOT_UP && foot.long_press && raw==FOOT_UP) foot_up_invert=1;
    if (down & KEY_HOME) { second_tap=pending_tap; pending_tap=0; }
#endif
    if (down & KEY_HOME) { home_since = ticks; home_fired = 0; }
    if ((keys & KEY_HOME) && !home_fired && ticks - home_since >= 700000u * FM1_TICKS_PER_US) {
        home_fired = 1;
#if COMPUTE_M7
        second_tap=0;
        panel_home(); in_setup=1; setup_group=PRESET_GROUP; page=SETTINGS_HUB; service=SETUP_SERVICE;
#else
        if (page != TUNER) panel_open_tuner();
#endif
    }
    if ((up & KEY_HOME) && !home_fired) {
#if COMPUTE_M7
        if (!working_screen() || second_tap) {
            second_tap=0;
            if (working_screen()) llp_panel_open();
            else chain_panel_back();
            panel_dirty=1;
            back_paint_page=page;
            back_paint_pending=1;
        } else { pending_tap=1; home_release=ticks; }
#else
        panel_home();
#endif
    }
#if COMPUTE_M7
    if ((down & KEY_PUSH) && live_target && page==PLAY) {
        push_pending=0; // commit on press, do not open LIVE BANK on release
        live_commit();
    } else if (down & KEY_PUSH) {
        push_since=ticks;
        push_page=page;
        push_pending=1;
        chain_para_gesture(1,PARA_WAIT);
    }
    if ((keys & KEY_PUSH) && push_pending && ticks-push_since>=PARA_SHIFT_TICKS)
        para_shift=1;
    // The existing MIDI-learn chord works in either contact order.
    if ((keys & (KEY_PUSH|KEY_MOD))==(KEY_PUSH|KEY_MOD) && (down & (KEY_PUSH|KEY_MOD))) {
        int used=!push_pending || para_consumed;
        panel_shift(keys,1);
        push_pending=0;
        if (!used && (page==FX_EDIT || page==FX_VIEW) && fx_live.slot[fx_selected]) {
            FxInstance *inst=fx_live.slot[fx_selected];
            FxMenu view;
            fx_menu_build(&view,inst);
            if (fx_field==inst->image[32] ||
                (fx_field<inst->image[32] && fx_step_index(inst,fx_field)<0))
                llp_learn(fx_selected,page==FX_EDIT ? fx_field+(fx_field>=LLP_BYPASS_CONTROL) : LLP_BYPASS_CONTROL);
        }
    }
    if (push_pending && page!=push_page) push_pending=0;
    if (up & KEY_PUSH) {
        if (push_pending && !para_consumed) {
            uint32_t duration=ticks-push_since;
            unsigned gesture=duration>=PANEL_HOLD_TICKS ? PARA_LONG : PARA_CLICK;
            if (!chain_para_gesture(0,gesture)) {
                if (gesture==PARA_CLICK) panel_push();
                else if (gesture==PARA_LONG) {
#if COMPUTE_BLE
                    if (page==BT_VIEW) bt_rescan();
                    else
#endif
                    if (name_is_open()) name_done();
                    else if (page==FX_EDIT || page==FX_VIEW) direct_manage();

                }
            }
        }
        push_pending=0;
    }
    for (unsigned i=0;i<6;++i) {
        unsigned bit=key_bits[i];
        if (!((keys|up) & bit)) continue;
        if (down & bit) {
            key_since[i]=ticks;
            held &= ~bit;
        }
        if (held & bit) continue;
        uint32_t duration=ticks-key_since[i];
        if (bit==KEY_MOD && (mod_consumed || mod_used)) {held|=bit; continue;}
        shortcut_gesture(i,down & bit,up & bit,duration);
        if ((up & bit) || (bit!=KEY_MOD && duration>=REPLACE_HOLD_TICKS)) held|=bit;
    }
    if (mod_used || !(keys & KEY_MOD)) mod_replace_preview=0;
#else
    if (down & KEY_PUSH) panel_push();
    if (up & KEY_FX) {
        if (page == TUNER) panel_home(); else panel_gate_toggle();
    }
#endif
    if (up & FEET) {
        if (page == TUNER) panel_home();
#if COMPUTE_M5
#if COMPUTE_M7
        else if (page==CONFIRM_VIEW) preset_confirm_foot(up & FEET);
        else {
            int step=up & FOOT_UP ? 1 : -1;
            if (live_mode && !(page==PLAY && live_preset_feet())) { if (llp_active_for_feet()) llp_panel_foot(step); }
            else preset_step(step);
        }
#else
        else if ((up & FOOT_DOWN) && fx_live.slot[fx_selected]) {
            fx_toggle(fx_selected);
            panel_dirty = 1;
        } else if ((page == FX_VIEW || page == FX_EDIT) && (up & FOOT_UP)) {
            for (unsigned i = 1; i < FX_SLOTS; ++i) {
                unsigned slot = (fx_selected+i) % FX_SLOTS;
                if (fx_live.slot[slot]) { panel_effect_open(slot); break; }
            }
        }
#endif
#endif
#if !COMPUTE_M7
        else panel_turn(up & FOOT_UP ? 1 : -1);
#endif
    }
    return 0;
}

#if COMPUTE_M7
enum { TAP_CLOCK_TRACK, TAP_CLOCK_ACCEPT, TAP_CLOCK_IGNORE };
static uint8_t tap_display_anchor;

static __attribute__((noinline,minsize)) void panel_display_state(int action)
{
    enum { TAP_PULSE_MS=80, TAP_FLASH_GUARD_MS=60000/(2*LLFX_MAX_BPM) };
    static uint32_t previous_phase=CLOCK_BEAT, pulse_at;
    static uint8_t flashed;
    unsigned invert=foot_up_invert;
    if (tap_mode && !action) {
        uint32_t phase=clock_phase, ms=usb_ms;
        unsigned boundary=tap_display_anchor ? tap_display_anchor==TAP_CLOCK_ACCEPT :
                          previous_phase<CLOCK_BEAT && phase+CLOCK_BEAT/2<previous_phase;
        // A small correction across phase zero can cross the same boundary
        // twice. A real quarter can never arrive this soon.
        if (boundary && (!flashed || ms-pulse_at>=TAP_FLASH_GUARD_MS)) {
            flashed=1;
            pulse_at=ms;
        }
        previous_phase=phase;
        invert=flashed && ms-pulse_at<TAP_PULSE_MS;
    } else {
        previous_phase=CLOCK_BEAT;
        flashed=0;
    }
    tap_display_anchor=TAP_CLOCK_TRACK;
    panel_lcd_invert(invert);
}
#endif

static int panel_poll(void)
{
    panel_gate_service();
    while (encoder_read != encoder_write) {
        int event = encoder_events[encoder_read % ENC_QUEUE];
        ++encoder_read;
        int direction=event>0 ? 1 : -1;
        panel_adjust(direction,event*direction-1);
    }
    unsigned keys = (FM1_PR(FM1_PA, FM1_IN) ^ idle_pa) & 15;
    if ((FM1_PR(FM1_PH, FM1_IN) ^ idle_ph) & PH_PARA) keys |= KEY_PUSH;
#if COMPUTE_M7
    unsigned ph=FM1_PR(FM1_PH,FM1_IN)^idle_ph;
    if (ph & PH_AMP) keys|=KEY_AMP;
    if (ph & PH_MOD) keys|=KEY_MOD;
    keys |= analog_key;
#endif
    int recovery=panel_buttons(keys, fm1_ticks());
#if COMPUTE_M7
    if (live_target && !(keys & KEY_PUSH) && encoder_read==encoder_write)
        live_service(fm1_ticks());
    panel_display_state(recovery);
    recovery=recovery==PANEL_RECOVERY;
    if (!recovery && saved_reference_offset!=tuner.reference_offset) tuner_prefs_service();
#endif
    return recovery;
}

static void panel_line(unsigned y, const char *text)
{
    lcd_rect(8, y, 232, LCD_FONT_HEIGHT, BLK);
    lcd_text(8, y, text, WHT, BLK, 1);
}

#if !COMPUTE_M7
// M7 always uses tuner_view(), including when audio is stopped.
static void panel_pitch(void)
{
    static const char *const names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    int note = tuning && m3_available() ? tuner.note : -1;
    int cents = tuner.cents;
    shown_note = note;
    shown_cents = cents;
    char label[12] = "--", offset[16] = "";
    if (note >= 0) {
        char *end = label;
        const char *name = names[note % 12];
        while (*name) *end++ = *name++;
        number(end, note / 12 - 1);
        offset[0] = cents < 0 ? '-' : '+';
        end = number(offset + 1, cents < 0 ? -cents : cents);
        *end++ = ' '; *end++ = 'c'; *end = 0;
    }
    lcd_rect(8, 69, 151, 42, BLK);
    lcd_text(8, 69, label, note >= 0 && cents > -5 && cents < 5 ? GRN : WHT, BLK, 2);
    const char *status = !m3_available() ? "Mode limit" : !tuning ? "Load limit" :
                         note < 0 ? "Listening" : offset;
    lcd_text(note < 0 ? 58 : 91, 81, status, WHT, BLK, 1);
    // Reference meter geometry: two horizontal pixels per cent around the calibrated pitch.
    lcd_rect(18, 113, 204, 14, BLK);
    lcd_rect(18, 116, 204, 8, 0x4208);
    lcd_rect(119, 113, 2, 14, WHT);
    if (note >= 0) {
        int x = 120 + 2*cents;
        if (x < 22) x = 22;
        if (x > 216) x = 216;
        lcd_rect(x-3, 115, 7, 10, cents > -5 && cents < 5 ? GRN : YEL);
    }
}

#endif

#if COMPUTE_M7
static const char *usb_setting(unsigned item)
{
    static const char *const labels[][3]={{"RAW DI","POST GATE","OUTPUT"},{"OFF","INPUT","OUTPUT"}};
    return item==USB_SEND ? labels[0][send_gated] : labels[1][usb_return];
}
#endif

static const char *panel_field_value(unsigned control)
{
    switch (control) {
#if COMPUTE_ADAPTIVE
    case LATENCY_MODE: return latency_labels[page == EDIT_VALUE ? latency_edit : latency_index()];
    case DSP_LIMIT: {
        static char text[6];
        char *end = number(text, page == EDIT_VALUE ? limit_edit : dsp_limit);
        *end++ = '%';
        *end = 0;
        return text;
    }
#endif
    case GATE_LEARN: return gate_listening ? "LISTENING..." : "Press PARA";
    case GATE_ON: return gate.enabled ? "ON" : "OFF";
    case THRESHOLD: {
        if (!gate.threshold) return "AUTO";
        static char label[12];
        unsigned magnitude = -GATE_MIN_DB - (gate_position(gate_threshold_order,gate.threshold) - 1) * GATE_STEP_DB;
        label[0] = '-';
        char *end = number(label + 1, magnitude);
        const char *unit = " dBFS";
        while ((*end++ = *unit++)) {}
        return label;
    }
    case ATTACK: return gate_attack_label[gate.attack];
    case RELEASE: return gate_release_label[gate.release];
#if COMPUTE_M7
    default: return usb_setting(control);
#else
    case USB_SEND: return send_gated ? "Post gate" : "Raw DI";
    default: return reamp ? "USB return" : "Analog";
#endif
    }
}

static const char *panel_value(void) { return panel_field_value(field); }

#if COMPUTE_M5
// Peak rounds up and gap rounds down. Limit screen width even on a stalled run.
static void panel_time(char *out, uint32_t us, unsigned valid)
{
    if (!valid) { memcpy(out, "--", 3); return; }
    if (us > 9999) { memcpy(out, ">9999 us", 9); return; }
    memcpy(number(out, us), " us", 4);
}
#endif

// Keep CLIP, build ID, DMA mode and fault counts visible on every page.
static unsigned painted = ~0u;
static void panel_render(int diagnostics)
{
    static unsigned last_service = ~0u;
#if !COMPUTE_M7
    static int shown_reference;
#endif
    static int last_diagnostics = -1;
#if COMPUTE_M5
    if ((page==FX_VIEW || page==FX_EDIT) && !fx_live.slot[fx_selected]) panel_home();
#endif
#if COMPUTE_M7
    if (painted==CPU_VIEW && page!=CPU_VIEW) panel_line(25,COMPUTE_VERSION);
#endif
    int changed_page = painted != page;
#if COMPUTE_M5
    // A replacement may keep the same slot and page but change every label.
    if (page == FX_VIEW || page == FX_EDIT) changed_page = 1;
#endif
    if (changed_page) {
        lcd_rect(8, 46, 232, 21, BLK);
        lcd_rect(8, 67, 152, 64, BLK);
#if COMPUTE_M5
        lcd_rect(160, 94, 80, 37, BLK);
#else
        lcd_rect(160, 102, 72, 29, BLK);
#endif
#if !COMPUTE_M7
        if (page == TUNER) {
            lcd_rect(8, 46, 224, 21, GRN);
            lcd_text(12, 46, "TUNER", BLK, GRN, 1);
        } else
#endif
#if COMPUTE_M5
        if (page == FX_VIEW || page == FX_EDIT) {
            const uint8_t *name = fx_live.slot[fx_selected]->image + 40;
            char title[24];
            unsigned i = 0;
            while (name[i]) { title[i] = name[i]; ++i; }
            title[i] = 0;
            // Optional category follows the name terminator within the same field.
            if (i+1 < 20 && fx_label(name+i+1, 19-i)) {
                title[i] = ' '; title[i+1] = '/'; title[i+2] = ' ';
                unsigned j = i+1;
                do { title[j+2] = name[j]; } while (name[j++]);
            }
            lcd_text(8, 47, title, WHT, BLK, 1);
        } else
#endif
        lcd_text(8, 47, page == PLAY ? "Master" : panel_service_name(), WHT, BLK, 1);
        painted = page;
    }
#if COMPUTE_M5
    if (page == CPU_VIEW) {
        fm1_irq_off();
        DmaMeter sample = dma_meter;
        fm1_irq_on();
        char peak[24] = "Peak ";
        panel_time(peak+5, sample.peak / FM1_TICKS_PER_US + !!(sample.peak % FM1_TICKS_PER_US), sample.have_peak);
        lcd_rect(8, 69, 152, LCD_FONT_HEIGHT, BLK);
        lcd_text(8, 69, peak, WHT, BLK, 1);
#if COMPUTE_M7
        if (changed_page || !back_paint_ticks) {
            char back[24]="Back paint ";
            if (back_paint_ticks) memcpy(number(back+11,back_paint_ticks/FM1_TICKS_PER_US)," us",4);
            else memcpy(back+11,"--",3);
            panel_line(25,back);
        }
        if (changed_page || panel_dirty) {
            char rate[20]="CPU ";
            if (clock_actual_mhz) memcpy(number(rate+4,clock_actual_mhz)," MHz",5);
            else memcpy(rate+4,"unverified",11);
            panel_line(47,rate);
        }
#endif
        if (!diagnostics) {
            char gap[24] = "Gap est ";
            panel_time(gap+8, sample.gap / FM1_TICKS_PER_US, sample.have_gap);
#if COMPUTE_WET
#if COMPUTE_M7
            if (nam_lane.owner || nam_lane.misses) {
                memcpy(gap,"NAM C1 ",7);
                char *end=number(gap+7,nam_lane.tail_ticks/40);
                memcpy(end,"% miss ",7);
                number(end+7,nam_lane.misses%10000);
            } else
#endif
            if (wet.misses) {
                memcpy(gap, "Wet misses ", 11);
                number(gap+11, wet.misses);
            }
#endif
            panel_line(196, gap);
        }
    }
    if (page == FX_VIEW || page == FX_EDIT) {
        const FxInstance *inst = fx_live.slot[fx_selected];
        const char *mode = (fx_live.enabled & (1u << fx_selected)) ? "Active" : "Bypassed";
        char mode_line[16];
        char *end = number(mode_line, fx_selected+1);
        *end++ = ' ';
        *end++ = ' ';
        while ((*end++ = *mode++)) {}
        lcd_text(8, 69, mode_line, WHT, BLK, 1);
        if (fx_field<inst->image[32]) {
            const uint8_t *param = fx_param(inst->image, fx_field);
            char line[28];
            unsigned i = 0;
            while (param[i]) { line[i] = param[i]; ++i; }
            line[i++] = ' ';
            unsigned value=fx_get(inst,fx_field);
            const char *choice=fx_choice(inst->image,fx_field,value);
            if (choice) memcpy(line+i,choice,12);
            else {
                panel_control_text(line+i,value,fx_control(inst->image,fx_field).unit);
            }
            lcd_text(8, 96, line, page == FX_EDIT ? YEL : WHT, BLK, 1);
        }
    }
#endif
#if !COMPUTE_M7
    if (page == TUNER) {
        int hz=TUNE_A4_DEFAULT+tuner.reference_offset;
        if (changed_page || shown_reference!=hz) {
            char label[12]="A4 = ";
            number(label+5,hz);
            lcd_rect(143,46,89,LCD_FONT_HEIGHT,GRN);
            lcd_text(143,46,label,BLK,GRN,1);
            shown_reference=hz;
        }
        panel_pitch();
    }
#endif
    if (page == SETTINGS || page == EDIT_VALUE) {
        lcd_rect(8, 69, 151, 59, BLK);
        lcd_text(8, 69, fields[field], WHT, BLK, 1);
        lcd_text(8, 96, panel_value(), page == EDIT_VALUE ? YEL : WHT, BLK, 1);
    }
    if (page != CPU_VIEW && !diagnostics && (changed_page || last_service != service || diagnostics != last_diagnostics))
        panel_line(196, page == PLAY ? panel_service_name() : page == TUNER ?
#if COMPUTE_M7
                   "PARA: adjust A4" :
#else
                   "Play a note" :
#endif
#if COMPUTE_M5
                        page == FX_EDIT ? "MOD + PARA: coarse" : page == FX_VIEW ? "Down BYP  Up slot" :
#endif
                        page == SETTINGS ? "Turn: select" : "MOD + PARA: coarse");
#if COMPUTE_M5
    if (page == PLAY || page == CPU_VIEW) {
        char load_line[32] = "CPU0 ";
        char *end = load_line + 5;
        if (cpu0_percent < 0) { *end++ = '-'; *end++ = '-'; }
        else end = number(end, (unsigned)cpu0_percent);
#if COMPUTE_WET
        if (!worker_online()) memcpy(end, "%  CPU1 off", sizeof "%  CPU1 off");
        else {
            memcpy(end, "%  Wet pk ", 10);
            end = number(end+10, wet.peak_ticks/FM1_TICKS_PER_US);
            memcpy(end, "us", 3);
        }
#else
        memcpy(end, "%  CPU1 0%", sizeof "%  CPU1 0%");
#endif
#if COMPUTE_ADAPTIVE
        if (page == CPU_VIEW && m3_available()) {
            fm1_irq_off();
            unsigned window=observing ? observing->window[active_mode] : 0;
            unsigned peak=observing ? observing->demand[active_mode] : 0;
            fm1_irq_on();
            unsigned free_ticks = peak < window ? window - peak : 0;
            char dsp[32] = "DSP ";
            if (window) {
                // Saturate only the display for an exceptionally late interrupt.
                unsigned ticks = peak > 10 * window ? 10 * window : peak;
                char *end = number(dsp+4, ticks * 100 / window);
                memcpy(end, "% free ", 7);
                end = number(end+7, free_ticks / FM1_TICKS_PER_US);
                memcpy(end, " us", 4);
            } else {
                memcpy(dsp+4, "est ", 4);
                char *end = number(dsp+8, 100-adaptive_headroom);
                memcpy(end, "%", 2);
            }
            panel_line(96, dsp);
        } else
#endif
        panel_line(page == PLAY ? 218 : 96, load_line);
    }
#if COMPUTE_ADAPTIVE
#if COMPUTE_M7
    if (page==CPU_VIEW && clock_notice) panel_line(218,clock_notice);
    else
#endif
    if (adaptive_warning) panel_line(218, adaptive_reason);
    else if (page == CPU_VIEW) panel_line(218,
#if FM1_CPU1_RECORD
        "Turn: CPU1  Push: peaks"
#else
        "Push: reset peaks"
#endif
    );
    else
#endif
    if (page != PLAY)
#endif
    if (changed_page)
        panel_line(218, page == PLAY ? "PARA open  Feet tuner" : page == TUNER ? "Any switch: close" :
#if COMPUTE_M5
                        page == CPU_VIEW ? "Push: reset peaks" :
                        page == FX_VIEW ? "PARA: select / edit" : page == FX_EDIT ? "PARA: adjust / set" :
#endif
                        page == SETTINGS ? "Push: edit  HOME: back" : "Push: set  HOME: back");
#if COMPUTE_M7
    if (page == CHAIN_VIEW) chain_panel_draw();
#endif
    last_service = service;
    last_diagnostics = diagnostics;
    panel_dirty = 0;
}
