// SPDX-License-Identifier: GPL-3.0-only
// Transport sinks receive complete MIDI 1.0 messages. Ingress must be called
// in foreground with a receipt timestamp in the COMPUTE frame/ms domains.
enum { MIDI_CLOCK_USB, MIDI_CLOCK_INTERNAL, MIDI_CLOCK_BLE };
static unsigned midi_clock_source, midi_thru, midi_clock_stopped;
typedef int MidiTrySend(const uint8_t *bytes,unsigned length);
typedef struct {
    MidiTrySend *send;
    uint16_t note_channels, panic;
} MidiTransport;
static MidiTransport midi_transport[2];
// Recent channel-voice/SysEx sends provide a short, one-shot echo filter.
// Clock and realtime are never suppressed by comparing byte content.
static struct { uint32_t fingerprint, at; } midi_echo[2][8] __attribute__((section(".panel.scratch")));
static unsigned midi_echo_next[2], midi_now;

static uint32_t midi_fingerprint(const LlfxMidiEvent *event)
{
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<event->length;++i) hash=(hash^event->bytes[i])*16777619u;
    return hash ? hash : 1;
}

static int midi_was_echoed(const LlfxMidiEvent *event,unsigned now)
{
    unsigned port=event->source;
    if (port>=2 || event->port || event->bytes[0]>0xf0 || !midi_echo_next[port]) return 0;
    uint32_t fingerprint=midi_fingerprint(event);
    unsigned entries=midi_echo_next[port]<8 ? midi_echo_next[port] : 8;
    for (unsigned i=0;i<entries;++i) {
        if (midi_echo[port][i].fingerprint!=fingerprint || now-midi_echo[port][i].at>6) continue;
        midi_echo[port][i].fingerprint=0;
        return 1;
    }
    return 0;
}

static unsigned midi_message_size(unsigned status)
{
    if (status>=0x80 && status<0xf0) return status>=0xc0 && status<0xe0 ? 2 : 3;
    switch (status) {
    case 0xf1: case 0xf3: return 2;
    case 0xf2: return 3;
    case 0xf6: case 0xf8: case 0xfa: case 0xfb: case 0xfc: case 0xfe: case 0xff: return 1;
    default: return 0;
    }
}

static int midi_service_sysex(const uint8_t *b,unsigned n)
{
    return n>=5 && ((!b[1] && b[2]==0x32 && (b[3]&3)==1) ||
                     (b[1]==0x22 && b[2]==0x24 && b[3]==0x35));
}

static int midi_message_valid(const uint8_t *bytes,unsigned n)
{
    if (!n || n>LLFX_MIDI_MAX_BYTES) return 0;
    unsigned status=bytes[0], end=n;
    if (status==0xf0) {
        if (n<2 || bytes[n-1]!=0xf7 || midi_service_sysex(bytes,n)) return 0;
        --end;
    } else if (n!=midi_message_size(status)) return 0;
    for (unsigned i=1;i<end;++i) if (bytes[i]&128) return 0;
    return 1;
}

static unsigned midi_type(unsigned status)
{
    if (status<0xa0) return 1;
    if (status<0xf0) return 1u<<((status>>4)-9);
    return status==0xf0 ? 256 : status>=0xf8 ? 128 : 64;
}

// Audio IRQ is masked by the caller. A port can disappear while a bank
// has already been retired. Its previous receiver still owes a release.
static void midi_voice_link_lost(unsigned source)
{
    if (!midi_voices_ready) return;
    for (unsigned i=0;i<FX_BANKS;++i) {
        const LlfxMidiVoice *sent=&midi_voices[i].sent[source];
        if (sent->velocity || sent->bend!=8192) {
            midi_voices[i].release|=1u<<source;
            midi_voice_pending|=1u<<i;
        }
    }
}

static void midi_register(unsigned source,MidiTrySend *send)
{
    if (source>=2) return;
    midi_transport[source].send=send;
    if (send) midi_voice_connected|=1u<<source;
    else midi_voice_connected&=~(1u<<source);
    fm1_irq_off();
    if (!send) midi_voice_link_lost(source);
    midi_voice_pending|=midi_voice_instances;
    if (send && midi_voices_ready) for (unsigned i=0;i<FX_BANKS;++i)
        if (midi_voices[i].release&(1u<<source)) midi_voice_pending|=1u<<i;
    fm1_irq_on();
}

static void midi_panic_output(unsigned ports)
{
    for (unsigned i=0;i<2;++i) {
        if (!(ports&(1u<<i))) continue;
        midi_transport[i].panic|=midi_transport[i].note_channels;
        midi_transport[i].note_channels=0;
    }
}

static void midi_port_output(unsigned port,const LlfxMidiEvent *event)
{
    MidiTransport *transport=&midi_transport[port];
    if (!transport->send || transport->panic) return;
    unsigned status=event->bytes[0], channel=1u<<(status&15);
    if (!transport->send(event->bytes,event->length)) {
        ++midi_tx_overruns;
        if (status<0xf0) midi_panic_output(1u<<port);
        return;
    }
    if (status<=0xf0) {
        unsigned i=midi_echo_next[port]++%8;
        midi_echo[port][i].fingerprint=midi_fingerprint(event);
        midi_echo[port][i].at=midi_now;
    }
    if ((status>>4)==9 && event->bytes[2]) transport->note_channels|=channel;
    if ((status>>4)==11 && event->bytes[1]==120) transport->note_channels&=~channel;
}

static void midi_reset_clock(void)
{
    memset(&tempo_clock,0,sizeof tempo_clock);
    midi_clock_stopped=0;
    tempo_update();
}

static unsigned midi_clock_port(void)
{
    return midi_clock_source==MIDI_CLOCK_USB ? LLFX_MIDI_USB :
           midi_clock_source==MIDI_CLOCK_BLE ? LLFX_MIDI_BLE : LLFX_MIDI_SOURCES;
}

static void midi_disconnect(unsigned source)
{
    if (source>=LLFX_MIDI_SOURCES) return;
    fm1_irq_off();
    if (source<2) midi_voice_link_lost(source);
    midi_source_floor[source]=midi_rx_write;
    midi_source_floor[LLFX_MIDI_MODULE]=midi_rx_write;
    midi_last_reset=(1u<<source)|(1u<<LLFX_MIDI_MODULE);
    ++midi_reset_generation;
    fm1_irq_on();
    if (source<2) {
        midi_echo_next[source]=0;
        memset(midi_down[source],0,sizeof midi_down[source]);
        fx_drop_contacts(2u<<source);
    }
    if (midi_clock_port()==source) midi_reset_clock();
    midi_panic_output(source<2 ? 1u<<source : 3);
}

static void midi_deliver(const LlfxMidiEvent *event,unsigned bus,uint32_t visited)
{
    if (!midi_listeners) return;
    unsigned status=event->bytes[0], type=midi_type(status);
    uint32_t targets=0;
    for (uint32_t active=midi_listeners&~visited;active;) {
        unsigned i=__builtin_ctz(active);
        active &= active-1;
        const FxInstance *inst=&fx_instances[i];
        if (!(inst->midi_flags&MIDI_IN)) continue;
        const uint8_t *cfg=fx_midi_meta(inst->image);
        if (!(cfg[1]&(1u<<event->source)) || !(fx_u16(cfg+5)&type) ||
            (status<0xf0 && !(fx_u16(cfg+3)&(1u<<(status&15)))) ||
            (event->source==LLFX_MIDI_MODULE && cfg[2]!=bus)) continue;
        targets|=1u<<i;
    }
    if (!targets) return;
    MidiInput *entry=&midi_input[midi_rx_write%MIDI_RX];
    fm1_irq_off();
    *entry=(MidiInput){.event=*event,.targets=targets,.visited=visited};
    midi_barrier();
    ++midi_rx_write;
    fm1_irq_on();
}

static void midi_ingest(const LlfxMidiEvent *event,uint32_t received_ms,uint32_t now)
{
    if (event->source>=LLFX_MIDI_MODULE || !midi_message_valid(event->bytes,event->length)) return;
    midi_now=now;
    if (midi_was_echoed(event,now)) return;
    unsigned st=event->bytes[0];
    if (event->source==midi_clock_port() && !event->port) {
        if (st==0xf8 && !midi_clock_stopped) tempo_clock_tick(received_ms,now);
        else if (st==0xfa || st==0xfb || st==0xfc || st==0xff) {
            midi_reset_clock();
            midi_clock_stopped=st==0xfc;
            if (st==0xfa && midi_bpm_on) {fm1_irq_off(); clock_phase=0; fm1_irq_on();}
        } else if (st==0xf2 && midi_bpm_on) {
            unsigned position=event->bytes[1]|(event->bytes[2]<<7);
            fm1_irq_off();
            clock_phase=(position&3)*(CLOCK_BEAT/4);
            fm1_irq_on();
        }
    }
    // USB and BLE share the global channel and scene/learn assignments.
    if ((event->source==LLFX_MIDI_USB || event->source==LLFX_MIDI_BLE) &&
        !event->port && (st>>4==11 || st>>4==12))
        midi_command(event->source,received_ms,(st>>4)|(st<<8)|((unsigned)event->bytes[1]<<16)|
                 (event->length==3 ? (uint32_t)event->bytes[2]<<24 : 0));
    midi_deliver(event,0,0);
    // Transport and timing messages go out in only one direction. An
    // external clock returned by the other port cannot circulate through Thru.
    if (midi_thru && event->source<2 && (st<=0xf0 || event->source==midi_clock_port()))
        midi_port_output(event->source^1,event);
}

#include "midi_voice.h"

static void midi_service_output(uint32_t now)
{
    midi_now=now;
    if (midi_output_lost) {
        fm1_irq_off();
        midi_output_lost=0;
        midi_tx_read=midi_tx_write;
        fm1_irq_on();
        midi_disconnect(LLFX_MIDI_MODULE);
    }
    for (unsigned i=0;i<2;++i) {
        MidiTransport *transport=&midi_transport[i];
        while (transport->send && transport->panic) {
            unsigned channel=__builtin_ctz((unsigned)transport->panic);
            uint8_t all_sound_off[]={0xb0|channel,120,0};
            if (!transport->send(all_sound_off,3)) break;
            transport->panic&=~(1u<<channel);
        }
    }
    if (midi_voice_pending) midi_voice_service();
    uint32_t end=midi_tx_write;
    while (midi_tx_read!=end) {
        MidiOutput out=midi_output[midi_tx_read%MIDI_TX];
        midi_barrier();
        ++midi_tx_read;
        if (out.generation!=midi_generation || out.reset_generation!=midi_reset_generation ||
            !midi_message_valid(out.event.bytes,out.event.length)) continue;
        if (out.destination<2) midi_port_output(out.destination,&out.event);
        else if (out.destination>LLFX_MIDI_BUS && out.destination<=LLFX_MIDI_BUS+LLFX_MIDI_BUS_MAX) {
            // No recursive dispatch. Feedback routes cannot revisit any
            // producer in the ancestry of a block's input.
            if ((int32_t)(out.event.frame-clock_frame)<0) out.event.frame=clock_frame;
            midi_deliver(&out.event,out.destination-LLFX_MIDI_BUS,out.visited);
        }
    }
}
