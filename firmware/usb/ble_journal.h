// SPDX-License-Identifier: GPL-3.0-only
enum { BT_FLASH_FIRST=PANEL_PREFS_LO+4, BT_FLASH_END=MASTER_EQ_FLASH_FIRST };
_Static_assert(sizeof(BtSettings)==40,"Bluetooth settings record");

static uint32_t bt_settings_crc(const BtSettings *record)
{
    return fx_crc32((const uint8_t *)record,__builtin_offsetof(BtSettings,crc));
}

static int bt_settings_valid(const BtSettings *record)
{
    return record->tag==BT_SETTINGS_TAG && record->enabled<=1 && record->reconnect<=1 &&
           (record->role==BT_PERIPHERAL || record->role==BT_CENTRAL) &&
           record->device.valid<=1 && record->device.random<=1 &&
           !record->device.name[sizeof record->device.name-1] &&
           record->crc==bt_settings_crc(record);
}

_Static_assert(sizeof(BtBond)==sizeof(BtSettings),"Bluetooth bond stride");

static uint32_t bt_bond_crc(const BtBond *record)
{
    return fx_crc32((const uint8_t *)record,__builtin_offsetof(BtBond,crc));
}

static __attribute__((section(".xip_cold"),noinline)) void bt_settings_load(void)
{
    bt.settings=bt_defaults;
    bt.saved=(BtSettings){0};
    bt.flash_next=BT_FLASH_FIRST;
    bt_bond=(BtBond){0};
    bt_bond_offset=bt_journal_error=0;
    if (!store_supported) return;
    // A previous failed program can leave a hole before the last entry.
    for (unsigned off=BT_FLASH_FIRST;off+sizeof(BtSettings)<=BT_FLASH_END;off+=sizeof(BtSettings)) {
        union {BtSettings settings; BtBond bond;} record;
        if (ota_fread(off,&record,sizeof record)) {
            bt_journal_error=1;
            bt_bond=(BtBond){0};
            return;
        }
        const uint8_t *raw=(const uint8_t *)&record;
        unsigned written=0;
        for (unsigned i=0;i<sizeof record;++i) written|=raw[i]^255u;
        if (!written) continue;
        bt.flash_next=off+sizeof record;
        if (bt_settings_valid(&record.settings)) bt.settings=bt.saved=record.settings;
        if (record.bond.tag==BT_BOND_TAG) {
            bt_bond_offset=off;
            bt_bond=record.bond.crc==bt_bond_crc(&record.bond) ? record.bond : (BtBond){0};
        }
    }
}

static int bt_settings_program(unsigned offset,const void *record)
{
    BtSettings check;
    return fl_write(offset,record,sizeof check) ||
           ota_fread(offset,&check,sizeof check) || memcmp(&check,record,sizeof check);
}

// The caller owns a paused audio epoch. A failed verification must not
// authorize this record or let another key be appended past an uncertain slot.
static __attribute__((section(".xip_cold"),noinline)) int bt_bond_append(const BtBond *record)
{
    bt_bond_offset=bt.flash_next;
    bt.flash_next+=sizeof *record;
    if (bt_settings_program(bt_bond_offset,record)) {
        bt_bond=(BtBond){0};
        return -1;
    }
    bt_bond=*record;
    return 0;
}

static int bt_journal_compact(void);

static __attribute__((section(".xip_cold"),noinline)) int bt_bond_save(BtBond *next)
{
    if (bt_journal_error || !store_supported) return -1;
    if (next) {
        next->crc=bt_bond_crc(next);
        if (!memcmp(next,&bt_bond,sizeof *next)) return 0;
    }
    int mode=llp_pause();
    if (mode==-2) return -1;
    int rc=0;
    if (bt_bond_offset) {
        // NOR permits clearing bits. Verify that the entire old key is
        // gone before installing another, including on interrupted writes.
        bt_bond=(BtBond){0};
        rc=bt_settings_program(bt_bond_offset,&bt_bond);
        if (!rc) bt_bond_offset=0;
    }
    if (!rc && next) {
        if (bt.flash_next+sizeof *next>BT_FLASH_END) rc=bt_journal_compact();
        if (!rc) rc=bt_bond_append(next);
    }
    return store_resume_audio(mode) ? rc : -1;
}
