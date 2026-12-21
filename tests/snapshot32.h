// SPDX-License-Identifier: GPL-3.0-only
static int test_snapshot32(const char *file)
{
    static uint8_t bytes[16384];
    unsigned n=read_file(file,bytes,sizeof bytes);
    assert(!fx_validate(bytes,n) && bytes[32]==226 && fx_snapshot_bytes(bytes)==32);
    assert(fx_param(bytes,225)[20]+fx_param(bytes,225)[21]==247);
    assert(fx_metadata_control(bytes,225)[0]==248);
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount());
    assert(!store_edit(fx_u32(bytes+12),bytes,n,0));
    assert(!fx_install(bytes,n,0,0));
    FxInstance *inst=fx_live.slot[0];
    MicroRecord row;
    assert(!micro_row(inst,0,&row) && row.reserved[1] && !micro_apply(inst,&row));
    for (unsigned i=0;i<226;++i) assert(fx_get(inst,i)==fx_control(bytes,i).max);
    llp_learn(0,226); // Descriptor 225 with the reserved positional bypass skipped.
    unsigned pkt=0x001ab00b | (llp_edit.channel<<8); // CC26, outside the global MIDI map.
    llp_midi(pkt);
    assert(llp_edit.midi[0].control==248 && llp_edit.midi[0].used==2);
    llp_midi(pkt | (0x4bu<<24));
    unsigned mapped=fx_get(inst,225);
    assert(mapped==151);
    micro_capture(inst,&row);
    assert(row.reserved[0] && row.reserved[1] && row.count==1 && row.values[31]==mapped);
    assert(!llp_save(0,1));
    int mode=store_pause_audio();
    assert(mode!=-2 && !llp_mount() && !llp_cache(0));
    assert(llp_bank.preset[0].slot[0].reserved[0]=='Y' && llp_bank.preset[0].extra[0][15]==mapped);
    assert(store_resume_audio(mode) && !llp_apply(0));
    inst=fx_live.slot[0];
    assert(fx_get(inst,225)==mapped);
    // A positional snapshot from a different layout needs an explicit
    // legacy map. Preserve its bytes and use defaults without that map.
    LlpPreset positional=llp_edit;
    LlpInstance *slot=&positional.slot[0];
    const uint8_t *native=inst->value+fx_parameter_offset(inst->image);
    slot->reserved[0]='X';
    slot->count=226;
    memcpy(slot->parameter,native,16);
    memcpy(positional.extra[0],native+16,16);
    LlpPreset original=positional;
    llp_restore_controls(inst,&positional,0);
    assert(fx_get(inst,225)==0);
    llp_capture(&positional);
    assert(!memcmp(positional.slot[0].parameter,original.slot[0].parameter,16));
    assert(!memcmp(positional.extra[0],original.extra[0],16) && slot->reserved[0]=='X');
    llp_restore_controls(inst,&llp_edit,0);
    // A clock-aware module can also use positional 32-byte snapshots.
    // Model its descriptor without stable metadata. The high fields must
    // survive recall just like the first 16 bytes, including bit 246.
    FxInstance clocked=*inst;
    clocked.image=bytes;
    uint8_t flags=bytes[4], engine=bytes[33];
    bytes[4]&=~128u;
    bytes[33]=3;
    assert(!fx_has_stable(bytes) && fx_wide(bytes));
    llp_restore_controls(&clocked,&original,0);
    assert(fx_get(&clocked,225)==mapped);
    assert(!memcmp(clocked.value+fx_parameter_offset(bytes),original.slot[0].parameter,16));
    assert(!memcmp(clocked.value+fx_parameter_offset(bytes)+16,original.extra[0],16));
    bytes[4]=flags;
    bytes[33]=engine;
    // A newer schema introduces a field. An earlier snapshot uses the new
    // default, while loading it on the earlier version keeps all other bits.
    uint8_t *schema=bytes+(fx_metadata(bytes)-bytes)+META_HEADER+META_CONTROL*bytes[32];
    schema[0]=schema[1+225]=2;
    uint8_t *control=bytes+(fx_param(bytes,225)-bytes);
    control[16]=19;
    ++bytes[16];
    uint32_t crc=fx_crc32(bytes,n-4);
    memcpy(bytes+n-4,&crc,4);
    assert(!store_edit(fx_u32(bytes+12),bytes,n,0));
    inst=fx_live.slot[0];
    assert(fx_get(inst,225)==19 && fx_get(inst,0)==1);
    assert(!micro_apply(inst,&row) && fx_get(inst,225)==19);
    assert(!llp_save(0,0) && !llp_apply(0));
    inst=fx_live.slot[0];
    assert(llp_edit.slot[0].count==2 && fx_get(inst,225)==19);
    puts("PASS 247-bit stable snapshot, MIDI coordinate 248, LLP4 remount and schema migration");
    return 0;
}
