// SPDX-License-Identifier: GPL-3.0-only
// The three per-preset suggestions must stay out of ED_GLOBAL_CC.
export const cc=Object.freeze({
  expression:11, scene:16, tap:17, foot1:18, foot2:19,
  scenePrev:20, sceneNext:21, presetPrev:22, presetNext:23, tuner:24
});
export const midiDefaults=Object.freeze([
  0,cc.scene,cc.scenePrev,cc.sceneNext,cc.presetPrev,cc.presetNext,cc.tap,cc.tuner
]);
