// SPDX-License-Identifier: GPL-3.0-only
// The SPL maps physical M6_APP_LO at XIP 0x02000000. Check the installed
// directory and the extent of its nested cfg before enabling the store.
static int store_descriptor(const uint8_t *p, const char *name, unsigned n)
{
    return ota_rd16(p) == ota_crc16(p+2, 30, 0) && !memcmp(p+16, name, n+1);
}
static int store_image_layout(const uint8_t *area)
{
    const unsigned limit = M6_STORE_LO - M6_APP_LO;
    const uint8_t *app = area+32, *tool = area+64;
    unsigned end = ota_rd32(area+8);
    unsigned slot = ota_rd32(app+8);
#if COMPUTE_UNIFIED
    if (slot != M6_APP_SLOT) return 0;
#else
    if (slot != 0x3a740u && slot != 0x3b740u) return 0;
#endif
    if (!store_descriptor(area, "app_area_head", 13) || ota_rd32(area+4) != 0x02000120u ||
        !store_descriptor(app, "app.bin", 7) || ota_rd32(app+4) != 0x120u ||
        end < 0x120u + slot || end > limit-32u ||
        !store_descriptor(tool, "cfg_tool.bin", 12) || ota_rd32(tool+4) != 0x120u + slot ||
        ota_rd32(tool+8) != end - ota_rd32(tool+4)) return 0;
    const uint8_t *cfg = area+end;
    return store_descriptor(cfg, "cfg", 3) && ota_rd32(cfg+4) == 32 &&
           ota_rd32(cfg+8) >= 64 && ota_rd32(cfg+8) <= limit-end;
}
