// SPDX-License-Identifier: GPL-3.0-only
// Demo palette mirrors firmware/core/m7_store.h. Connected editors read RGB565 from the pedal.
export const presetColorWords=[
  0xffe0,0xfd20,0x07ff,0x7d5f,0x8fe0,0xc31f,0xf8b2,0xf9c7,
  0xffff,0xad97,0xb7f9,0x064c,0x04f3,0x435f,0xd63f,0xfc6e
];
export const presetColorNames=[
  "Yellow","Orange","Cyan","Sky Blue","Lime","Purple","Pink","Red",
  "White","Silver","Mint","Emerald","Teal","Royal Blue","Lavender","Coral"
];
export const legacyColorNames=["Yellow","Orange","Cyan","Blue","Lime","Purple","Pink","Amber"];

export const presetColorFlag=0x40; // bit 6 of the LLP channel byte
export const presetColor=p=>((p[434]>>3)&7)|((p[432]&presetColorFlag)>>3);
export function setPresetColor(p,color) {
  p[432]=(p[432]&~presetColorFlag)|((color&8)<<3);
  p[434]=(p[434]&~0x38)|((color&7)<<3);
}
