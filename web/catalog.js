// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js?v=identity-1";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.4.0-alpha.2", "16e23c03d1764332c015b441ad536de58fb7bb70d0ab5d47c413ee40d44e72b9"),
  release("0.4.0-alpha.1", "9118d04f99b54410509646115aebd88bf9f89bc2ebfada745fd4412eef1f3cdf"),
  release("0.3.0", "a9fecf314b391573326211bfc579dd03e651c2ffbec1dc48a4df9b8161cd3cdd"),
  { version: "m12-unified-04", modern: archivedModern, series: "M12", title: "Experimental M12 · Unified 04 · IRQ & DMA recovery", digest: "d0816308c50055f7ce534f9b88cd39f4a8c2cdee12f92aa0eb21fe8e2b74433d" },
  { version: archivedModern, series: "M12", title: "Experimental M12 · Unified v2.1 · Modern", linkOnly:true, digest:"e3fa18a1143172cff429caf7380dcf34ab960e4c776262a6f0a2a4d6cf7afb43" },
  { version: "m12-unified-03", series: "M12", title: "Experimental M12 · Unified v2.1 · LIB4", digest: "77544c19d96da20762168173c79a798da3e6813210b5665495c01e3fa602a4bb" },
  { version: "m12-nor-dump-02", series: "M12", title: "Experimental M12 · Restore Stock preparation", digest: "77c48bca2ebacb1fb8a058ed56df418a9a93f00de661ea648afd0da25c3ebe03", linkOnly: true },
  { version: "m12-dma-live-04", series: "M12", title: "Experimental M12 · DMA pressure and warm preset save", digest: "4d96c7258f76d0b45dbb35c6ed7b1511bfc8b73ff8620e09170d3d7049b8dbfb" },
  { version: "m12-dma-live-03", series: "M12", title: "Experimental M12 · DMA recovery and soft mute", digest: "5ac48a8189dfdbb54293a02f6d68680a7546e30826d05dec092b75dbab7cf945" },
  { version: "m12-memory-01", series: "M12", title: "Experimental M12 · USERSPACE Memory", digest: "9400b13a51c14d35d2a556a4a0468fdb9e32d497e836aa11ec7728b18520f50e" },
  { version: "m12-sync-labels-01", series: "M12", title: "Experimental M12 · Sync labels", digest: "f40cf1f33cc17f1201cb58823498120770e48b561d326760971c88c9bfdb4d76" },
  { version: "m12-nor-dump-01", series: "M12", title: "Experimental M12 · Memory test (USB NOR Flash dumper)", digest: "cc09161273736c3a1f708336a79afbf5e7051ea98d4d2e22fea3b8f45d91c6af" },
  { version: "m12-flash-headroom-01", series: "M12", title: "Experimental M12 · Regular build (4 KiB application headroom)", digest: "56d192bd79a16d0ae00907bbf299a0d8388c222a22c4518af813b80694e9e01f" },
  { version: "m12-adaptive-recovery-01", series: "M12", title: "Experimental M12 · Adaptive DMA recovery", digest: "4d467c6d59ea331822b6f1daed906a89b9fa8c12d99a73ff8667ef12439761f3" },
  { version: "m12-keep-state-01", series: "M12", title: "Experimental M12 · Keep Last State", digest: "ac9aa72c14384bfec5787a5640e69cbffd7aa7398e4bdb88f7fb06a3340df318" },
  { version: "m12-replace-01", series: "M12", title: "Experimental M12 · Replace module in reclaimed RAM", digest: "eaccf8e7a47517b3d99dd5cb86ad0633d64b997c5f3e4e0fb496e32268e0b4e9" },
  { version: "m12-fx-controls-01", series: "M12", title: "Experimental M12 · Effect group controls and retained rotor speed", digest: "6ef7c22d3c2ad5125ab0294d8c068e299e3d84a93f5ceb906866ec377df25170" },
  { version: "m12-dma-policy-02", series: "M12", title: "Experimental M12 · Structural DMA downshift", digest: "980e3387863d04b0aac97e645fc97c875c130ca0378eb84b827e789f1af3da8e" },
  { version: "m12-dma-policy-01", series: "M12", title: "Experimental M12 · Event-driven MINIMAL DMA", digest: "679c69b8e10ad863df717490367125ece42635ea18164ce395c9021aacef1991" },
  { version: "m12-live-edit-01", series: "M12", title: "Experimental M12 · Live parameter edits", digest: "437a6d408a39f1a3bd07e6ae57b8862f5b301fd8fd426900b91bcf65ce6d1b07" },
  { version: "m12-battery-adc-01", series: "M12", title: "Experimental M12 · Non-blocking battery ADC", digest: "7c72e6ab441786d2ded6823eeda7462b2690120d2544fd0ac50ea8b1cd00aa2a" },
  { version: "m12-master-range-01", series: "M12", title: "M12 · Master Range", digest: "d3381df33fc698362cef405792646a54fc22133cd82c4d5af87cc9235177b46d" },
  { version: "m12-bypass-01", series: "M12", title: "Experimental M12 · Soft bypass", digest: "63cecf622c0e9795c3a46868cb28ef76d67f0cf9e82b5ba51312da346bb0fa66" },
  { version: "m12-llfx-release-01", series: "M12", title: "Experimental M12 · LLFX resource release", digest: "c5eaf8c47b5c7cf38df0c4f1521fe48098b5d9baaa4d7fcb042e08300dcdf769" },
  { version: "m12-dma-admission-02", series: "M12", title: "Experimental M12 · Adaptive DMA Admission", digest: "0e5fce4738ae834b3a7cde5754569c5e6113a5083d6196422f9a6382ad0fa3fe" },
  { version: "m12-tuner-bass-01", series: "M12", title: "Experimental M12 · Adaptive Bass Tuner", digest: "c911737dc958d57f0294f01efae6bba84b00f3598802a96a2ac2b378f50c51ea" },
  { version: "m12-dma-admission-01", series: "M12", title: "Experimental M12 · DMA Admission Fallback", digest: "89e1a414ae5448c7959c683828e167f9eefac09bb57b535a74177a5ba53f64f9" },
  { version: "m12-qm-opt-01", series: "M12", title: "M12 · Compact LLFX tables", digest: "694672f8312e8891dec8d4ad42516bf2e40225ee57bded8493d138fe220594cb" },
  { version: "m12-para-edit-01", series: "M12", title: "Experimental M12 · Hold PARA to edit", digest: "e9ae388e298d19255d3fb17f24c5a1b67a5aed32fba9d870dc1f2d60fd828dad" },
  { version: "m12-sequence-live-01", series: "M12", title: "Experimental M12 · Live sequence editing", digest: "a561593c5500b37b375a284da686d7312a399cc081e544255a522df1d375b667" },
  { version: "m12-ble-storage-01", series: "M12", title: "Experimental M12 · Wireless Library Transfer", digest: "18d3908ecf66865680f5d3a04439702942ad5c0c5834e2eddcb0ef6fdc8a1250" },
  { version: "m12-sequence-editor-01", series: "M12", title: "Experimental M12 · Sequence editor", digest: "3e0ebbc5e8e56f6a03603bf41f5afe03fbbce301f2807ba178ab766a5f52d623" },
  { version: "m12-llfx-colors-01", series: "M12", title: "M12 · LLFX colors", digest: "76a0b4c686ee99f145df3d611d845e7472e317ac2951e8bab5a2a64b024dace0" },
  { version: "m9-editor-events-01", series: "M12", title: "M12 · Editor 2.0", displayLabel: "M12 · Editor 2.0", digest: "782d13e815011a3cd873c7f00c98a04c350783ee8e8682c58dc0a0f552f99cd3" },
  { version: "m12-headroom-01", series: "M12", title: "M12 · LLFX audio headroom", digest: "f9ace7d08b78111bc5af0788971fca664db32dbccd7a2b1bb12b94e48ab378b2" },
  { version: "m12-universal-01", series: "M12", title: "M12 · Universal LLFX controls", digest: "a9f8fced30f95721a94eec208096ad7431739eedd75f5e20449d743ddb97e860" },
  { version: "m9-cab-recording-01", title: "Experimental M9 · CAB recording mode", digest: "30cc563c18721bf0622f4b39d71f62076f095ba4c4ec5d435b0e6d8dd17194ab" },
  { version: "m9-cab-fallback-01", title: "Experimental M9 · CAB IR fallback", digest: "f1c2c6ae03c5dcef0ab841754da15177f7da2c2e17614473b47a06323fa3d45c" },
  { version: "m9-ble-editor-03", title: "Experimental M9 · Wireless Editor 03", digest: "8932d665c3d06cf99407aab66c0332c21f8a015217ea7293f93663ced32583c1" },
  { version: "m9-ble-editor-02", title: "Experimental M9 · Wireless Editor 02", digest: "f91bcca4dae650800bc153c2f7aaa2cffcda9ea921cba5bfce9034c19c37f514" },
  { version: "m9-aux-01", title: "Experimental M9 · AUX audio insert", digest: "62b3a689a2f231fdb17fd2cc13675cf4fb757657d92264ba5bb5dc466c1ecda4" },
  { version: "m9-ble-editor-01", title: "Experimental M9 · Wireless Editor and Copilot", digest: "414cd319dc20da16934a124f053b87d9d357dd49b9750b09c6a9b3ba3f9352b6" },
  { version: "m9-ble-menu-01", title: "Experimental M9 · Contextual Bluetooth menu", digest: "ec785b17cc1cb11c5d6588232eb469ec23ec166f6a1b4e8701d6962be0af1075" },
  { version: "m9-preset-midi-01", title: "Experimental M9 · Presets 00–39 and MIDI Scene Control", digest: "2ab5f9d404d19c2ad3ee146276b09848c921e4c8c8287c4f616dc748f9741938" },
  { version: "m9-ble-power-01", title: "Experimental M9 · m9-ble-power-01 · Black Box stock power", digest: "aebe624437d2e031b1c5ecba6a5b871a1c8c4e1243751cad25b907cbf4746301" },
  { version: "m9-ble-bounds-01", title: "Experimental M9 · m9-ble-bounds-01 · Bounded audio DMA", digest: "1d4d00721973d5ccefea234a4cd4addbdc22416ac9f196c2f2bedd3779b6e68b" },
  { version: "m9-ble-save-01", title: "Experimental M9 · m9-ble-save-01 · Save before radio startup", digest: "0a278c3044b782fd696154040d4c81b49e18d090ebe0a46839d00bb7deef9a20" },
  { version: "m9-ble-isolate-01", title: "Experimental M9 · m9-ble-isolate-01 · Wi-Fi DMA isolation", digest: "a541544719f4caebc07e7db77e4a43400b49727984bfd05ea377c00db7b26fc5" },
  { version: "m9-ble-order-01", title: "Experimental M9 · m9-ble-order-01 · Audio before Baseband", digest: "d21e94a741386c7b58889feebf3801b1a247badb848e0c72dc2104f341c143d5" },
  { version: "m9-scale-diag-01", title: "Diagnostic M9 · m9-scale-diag-01 · Bluetooth CPU0", digest: "f5c43835ea8feaf04c6a65beaaf0fb65b66442f7b223854796c8603a712ad4cb" },
  { version: "m9-unified-01", title: "Experimental M9 · Unified BLE and tuner USB capture", digest: "bceb5ac61b73e85c7ac557da020cd73e5514a01623a2275a85bec5072feb0166" },
  { version: "m9-tuner-mute-01", title: "Experimental M9 · Tuner mute", digest: "6146fa86db1d0eb237026dfa4dfc37d5c6eea34d2f2a523e1e35fbb111bafff1" },
  { version: "m9-budget-01", title: "COMPUTE M9 · BLE, MIDI voices and adaptive DMA", digest: "ed7495d394ba8270e8d091e573737ff88864ddb80077431f0d0bceba33b96619" },
  { version: "m9-voice-02", title: "Experimental M9 · managed MIDI voices and MIDIMASCHINE", digest: "dedeac2ea8bd303a9a6f3509c702b05b7655efbfc2264d7f5591786a56e41199" },
  { version: "m9-ble-08", title: "Experimental M9 · m9-ble-08 · CPU1 SSP fix and retained crash contexts", digest: "b26f0ab26fd94e085158a149c72356597cd558334c8ef2e5b388f02346fc3a59" },
  { version: "m9-ble-07", title: "Experimental M9 · m9-ble-07 · Bluetooth Device and Host menus", digest: "2a2b8d0a1419a6d5f39a02881f70e9f88eb09ea2d5fd97abc8a8c005ef27ef9c" },
  { version: "m9-ble-06", title: "Experimental M9 · m9-ble-06 · BLE stability and CPU1 diagnostics", digest: "989bf3b0872e4c76558bc2b7af724fb50446d8958600975d00362d39b5c3e5c1" },
  { version: "m9-ble-05", title: "Experimental M9 · m9-ble-05 · Black Box BLE advertising and RF calibration", digest: "367ad712646df8b1816a317ff858dcf998626ebc147ca63d85f2edd9c64d45d3" },
  { version: "m9-ble-04", title: "Diagnostic M9 · m9-ble-04 · Bluetooth baseband and VCO readback", digest: "aae25aa5c0e77ce52ee2dfdf2feb53abb661e0561e33d23538f0396cf734c77f" },
  { version: "m9-ble-03", title: "Experimental M9 · Bluetooth MIDI and DMA stream recovery", digest: "a975bd9cf5b30c6d6b2a90ba814dbd711bf47d116e384b5c2c8536e1982d6f93" },
  { version: "m8-dma-recover-01", title: "Experimental M8 · DMA stream recovery", digest: "d54f56d7d5c59e21c9b39597661201f952853560efb8c2a55409df9af85cad93" },
  { version: "m9-ble-02", title: "Experimental M9 · m9-ble-02 · Bluetooth startup diagnostics", digest: "f81b6ebbeb8d6cd4cacb4269055b757b538199645dc4bdf489c910583b2986ce" },
  { version: "m9-ble-01", title: "Experimental M9 · BLE MIDI Foundation", digest: "64d317b539765e41d4b95953db32a01c3e1228c7b15e33931820de3c8bcddd50" },
  { version: "m8-panel-library-01", title: "Experimental M8 · m8-panel-library-01 · LLFX categories, panel shortcuts and library", digest: "e0167cbe38c3de8138b8e1aeaa7f4d15265c9a3b7df1b8f7af036eaf2a4cba6e" },
  { version: "m8-midi-router-01", title: "Experimental M8 · m8-midi-router-01 · Universal MIDI Router and LLFX MIDI I/O", digest: "6bc0f5a31a0ca7aeb4bdbb2b7f337567381d5dbe21977454e799a3f25d5743bf" },
  { version: "m8-preset-00-02", title: "Experimental M8 · m8-preset-00-02 · New empty preset opens CHAIN", digest: "20e9aa37c9abbc410d919cd73e4d4d34863433a813436ea860073966d93bad2e" },
  { version: "m8-preset-00-01", title: "Experimental M8 · m8-preset-00-01 · Temporary preset 00 and Keep Last State", digest: "aa180f0c32a594cd9ec64dc5c3af53012a3935db873c708a185e685c5a6bea82" },
  { version: "m8-tuner-ui-01", title: "Experimental M8 · m8-tuner-ui-01 · Tuner UI and PARA Shift", digest: "486fc75ae4ab9f191887e8c8c73a213cbcddf1ce37735b4dd6c78bb897b52e5d" },
  { version: "m8-para-shift-01", title: "Experimental M8 · m8-para-shift-01 · PARA Shift", digest: "4424566e93e637fa598c76f8cb7dfd87e6e50cf6ac8d67ba7908d8148babdd47" },
  { version: "m8-snapshot32-02", title: "Experimental M8 · m8-snapshot32-02 · 32-byte LLFX snapshots", digest: "53c002237ed62bd14eadf2146f5ea94f0c94718d97551a1a9a11acc8ed96f277" },
  { version: "m8-snapshot32-01", title: "Experimental M8 · m8-snapshot32-01 · 32-byte LLFX snapshots", digest: "eea7a8b51e243a7b5727fd4e966975fa3ae1f8c5d12820f0d35244253758c6c4" },
  { version: "m8-raw-input-01", title: "Experimental M8 · m8-raw-input-01 · RAW INPUT sidechain", digest: "840774b73061d8b1a4f44d51798fe5eaea76e7d1f49d1e592e9cc785e8b833a7" },
  { version: "m8-llfx-meta-01", title: "Experimental M8 · m8-llfx-meta-01 · LLFX descriptor metadata and compatible updates", digest: "67609ff838ff946b6d43df03bd6750fd596615a22e6dd6c9a1e0b18c73bce14a" },
  { version: "m8-stimm-auto-01", title: "Experimental M8 · STIMMASCHINE Auto Talk", digest: "62a0d3b8a39102db2363a25cee1b2fbd68933a83479d2c01d5debaaf5ab72173" },
  { version: "m8-context-fx-01", title: "Experimental M8 · m8-context-fx-01 · Context-aware FX shortcuts", digest: "98039d1ca692d349c2efc2f8f5ead792cb7f8fadbc4f63bd072fde085c7445a2" },
  { version: "m8-live-feet-01", title: "Experimental M8 · m8-live-feet-01 · Live footswitch scenes", digest: "5fa6f0d228289e447306eae016d2eb4fdb02bf2328436852d0ef9a6b3e2590b7" },
  { version: "m8-nam-diag-01", title: "Diagnostic M8 · NAM CPU1", digest: "1f86729bb36e8f0da2af786ef7ff47cfba4ece6c1f40e28c82716d7ef0301b64" },
  { version: "m8-pitsch-05", title: "Experimental M8 · PITSCHMASCHINE mode controls", digest: "6d4ae8283b4ce7a328822fd94f60c1762fb98a7637187e9d23f1267c4484b485" },
  { version: "m8-stimm-01", title: "Experimental M8 · STIMMASCHINE input sidechain", digest: "608254fbfd9462002bad961701e089c2672425fd058da79d92a1ad5fc6e82da9" },
  { version: "m8-micro-01", title: "Experimental M8 · LLFX Micro Presets", digest: "abc775c900c8d788668a2f591ba5cdefe83f472c187c7c11c04f0f22474e20ba" },
  { version: "m8-storage-01", title: "Experimental M8 · m8-storage-01 · Installer and storage management", digest: "307409746a00012a01713b487f1d109794e9c1d546ec90db1ce3285de94fa4b0" },
  { version: "m8-about-01", title: "Experimental M8 · m8-about-01 · Settings About", digest: "3821f19906ee0b0f034f4a342443944d0b940c9280badb58e822de2615e68342" },
  { version: "m8-autotap-01", title: "Experimental M8 · Auto Tap Tempo", digest: "daa7b9f47b70f17e6135ea11a7cc081e3a59585bdf20fff8e429ca3851273550" },
  { version: "m8-classic-01", title: "Experimental M8 · PITSCHMASCHINE Classic", digest: "e5c55990ec515cb30e51e41aef849aff128bc51c47299c182976956783d56d70" },
  { version: "m8-pitsch-04", title: "Experimental M8 · m8-pitsch-04 · PITSCHMASCHINE footswitch navigation", digest: "b05825ea2317793c6c3cae789c54385bb680d88d7ee94cc2b0fa3eefbb09850e" },
  { version: "m8-tap-01", title: "Experimental M8 · Single-press Tap Tempo exit", digest: "677fcf66a90f9e70df180d29622e649d02d8b5e43bf77bd39877847caaf42529" },
  { version: "m8-env-01", title: "Experimental M8 · Chain input retrigger", digest: "cc08814fe634f9ac9d354d9f7f783079796dce6a7f65e77adae1077e613aa0bc" },
  { version: "m8-nam-01", title: "Experimental M8 · NAM Layer Split", digest: "5f0fd5888a0b299bd10885a60cf1a0903c6909e2975b30d782f13f000fa4f18e" },
  { version: "m8-pitsch-03", title: "Experimental M8 · m8-pitsch-03 · PARA tempo adjustment", digest: "d5b7135bfcd1225e724c5c00f250b1a951af2c8ce2c1546e4a906a63df397fb2" },
  { version: "m8-pitsch-02", title: "Experimental M8 · m8-pitsch-02 · Tap Tempo and PITSCHMASCHINE", digest: "6a292637c6b55daa8a623877ef63dfa632d49a6973d3adb6ac66e3df45f1ecb5" },
  { version: "m8-sram-01", title: "Experimental M8 · m8-sram-01 · CAB SRAM allocation", digest: "9ced21b9961aff85c3bba16ac0492fd45581b31d024232baa79d8a3dfd3d1d72" },
  { version: "m8-stutter-01", title: "Experimental M8 · STUTTER", digest: "68fb32eaf7cb9109568d7a606aa04684d1cd577405cb5119f539fea6a5178343" },
  { version: "m8-sync-01", title: "Experimental M8 · m8-sync-01 · Native tempo sync and pedal hold", digest: "d895e5722b6dcd84f9a72a561817d1824e1a21262d2b3eccf8ac29204b578186" },
  { version: "m8-cab-02", title: "Experimental M8 · m8-cab-02 · CAB IR v6", digest: "7ab0bf6147564f7d7a27021b2614282a14793994cb2106e29052d21be7e61b14" },
  { version: "m8-usb-01", title: "Experimental M8 · m8-usb-01 · MINIMAL USB duplex", digest: "da8125d45ed478fc49b3b0e8e06c376697db302e29f310b252e6aab9ba65e5c6" },
  { version: "m8-category-01", title: "Experimental M8 · m8-category-01 · Effect categories", digest: "de52bd4a25fb332eb587b612ddf6a47e2c639f24923e4c3db59b35ff0d5fc81a" },
  { version: "m8-asrc-01", title: "Experimental M8 · m8-asrc-01 · Long CAB and USB duplex", digest: "6efd3313d4e86750a512715a3dc918739ef5ba67c14a01f5a91a77b7af320386" },
  { version: "m8-reliable-01", title: "Experimental M8 · m8-reliable-01 · Audio recovery and CAB IR retries", digest: "44e27ad8cd48130a9583911ba4f397487960f741fa68a2c484953124c7d7417b" },
  { version: "m8-keys-01", title: "Experimental M8 · m8-keys-01 · Effect button hold and double tap", digest: "edddec3f4a6f03ad60b84249a36db678560c2345a7a3660b8a10e3ef0f5d08cb" },
  { version: "m8-polyharm-01", title: "Experimental M8 · m8-polyharm-01 · POLYHARM and pitch interval display", digest: "2a82e69a957a61f0c3aade7cf0f79706034360ca25d366c5a55e4e785601cb70" },
  { version: "m8-clock-01", title: "Experimental M8 · m8-clock-01 · Per-preset CPU clock", digest: "c680655469ad1215e7aac7c533ef4968249ce6aa0e4da39310699a28a5d913a2" },
  { version: "m8-tails-01", title: "Experimental M8 · m8-tails-01 · Switchable tails and output volume", digest: "04cf36f2d5de70c17e7bb60c5e65e6f13155c145e7da308a9bdeca0167b2f818" },
  { version: "m8-wet-01", title: "Experimental M8 · m8-wet-01 · Independent Dry and Wet levels", digest: "de367417999824a79d0c4a25a72ac0ee53e9fb1e7edc8684ef91e55c0dde319b" },
  { version: "m8-freeze-01", title: "Experimental M8 · m8-freeze-01 · Freeze footswitch routing", digest: "b141598c517f209dec3b519c0367a79cc363eb1884aa321e2ffc02a3577109aa" },
  { version: "m8-bypass-04", title: "Experimental M8 · m8-bypass-04 · Centered FX titles", digest: "b24990c3007bd5dc507f73e9e87357fb931c3e9f68f962f89d085ce5368dcd67" },
  { version: "m8-bypass-03", title: "Experimental M8 · m8-bypass-03 · Chain selection and FX titles", digest: "305203492ae79f7485977d807a06a0aa2317cb557700f4c49ee474fc500ff270" },
  { version: "m8-bypass-02", title: "Experimental M8 · m8-bypass-02 · Gray bypass tiles", digest: "c4af23f965bc70ff4d4a83dd1ff2538be4239ea7450f7cb967f12dcfe8b3c533" },
  { version: "m8-bypass-01", title: "Experimental M8 · m8-bypass-01 · Effect bypass colors", digest: "e86f26e037ea32c34e5e24a37ecf6cdba01ca5417213d7bd8026437039289054" },
  { version: "m8-copilot-01", title: "Experimental M8 · m8-copilot-01 · USB Copilot", digest: "78beb4444575e9e179a04f450f66ff12974ce0d8e47e3cdb4c44f9a65afcece1" },
  { version: "m8-groups-01", title: "Experimental M8 · m8-groups-01 · Panel effect groups", digest: "d7d85b4bf5f7434b7b1869d9f22fd4c5460e29cf163f3f1b3a6616ec2a078bcb" },
  { version: "m8-ir-01", title: "Experimental M8 · m8-ir-01 · Cabinet impulse management", digest: "ae93ccbf82590627cc81e2b1531dffed4eabb8d15c63d9af648783aa97150379" },
  { version: "m8-stage-01", title: "Experimental M8 · m8-stage-01 · Color signal chain and Live preset preview", digest: "1f0e4399c45401cd9c2ebf1ffd950fde7336da47254c4d2efd7a8be9b3575892" },
  { version: "m8-pitch-01", title: "Experimental M8 · m8-pitch-01 · Pitch profiling and adaptive DMA", digest: "3725885eeebbd4a44c470c1e6ee82bd70060ccdcad6b4565f5e56b92d3541e81" },
  { version: "m8-preset-01", title: "Experimental M8 · m8-preset-01 · New empty preset", digest: "76e7e9c29f0308355afa353a73782a9674025fc46d692f4e8537392142f9c1bd" },
  { version: "m8-move-01", title: "Experimental M8 · m8-move-01 · Move chain blocks and assigned FX bypass", digest: "8277a5937d27a05d40a020fe720b2343a20a0c6f1780ff0f13bc9ec8efa41d4c" },
  { version: "m8-dma-02", title: "Experimental M8 · m8-dma-02 · Adaptive DMA16 trial", digest: "eb860f3a1506c7764f3c63f746851aa9ac262a73ebd6cb81bca383902ba5740d" },
  { version: "m8-load-01", title: "Experimental M8 · m8-load-01 · LLFX load diagnostics", digest: "b868fc462dc54f88d6cb95de24d48f2273448afc869c409990cdb674d01022cd" },
  { version: "m8-live-11", title: "Experimental M8 · m8-live-11 · Preset switching, Gate and Latency first", digest: "bf963cfbbfa5931dc41e8e013fd70c12c1fa4f4a3550a0e715fa12a07f95b9b8" },
  { version: "m8-live-10", title: "Experimental M8 · m8-live-10 · Effect keys, HOME and library colors", digest: "8db8ae08e5b14f5351dc8493ad4360996c052b0d30b6179805293b6ca2f0a2b1" },
  { version: "m8-live-09", title: "Experimental M8 · m8-live-09 · FX on/off in effect view", digest: "cf77dce1eba9381b5a05aa4ccc8ad5b08be947f772e9eb9b76eea52654e4fac1" },
  { version: "m8-live-08", title: "Experimental M8 · m8-live-08 · 300 ms footswitch threshold", digest: "1924c9f8cae363f26cc4fa4db91eb50452dd8a16ab594f6b0d16928e51b4239f" },
  { version: "m8-live-07", title: "Experimental M8 · m8-live-07 · Immediate LLFX footswitch", digest: "15c32c7f88d2aaeaeda2cc01c157d53b23149a6ae0bfa43143e9d3358795036a" },
  { version: "m8-live-06", title: "Experimental M8 · m8-live-06 · Manage FX Back", digest: "215b0a3cc4673bd6c5ac59d8c6dbf13d2cfbd6380ad61aa89f445f02d7f4c41d" },
  { version: "m8-live-05", title: "Experimental M8 · m8-live-05 · One-tap chain bypass", digest: "90e75ace419e24fbfe8a8c9103873076091d5d5be28e80a3574fb267c92daa32" },
  { version: "m8-live-04", title: "Experimental M8 · m8-live-04 · Preset button assignments", digest: "7e6b888d77424aa56cc10f52455ff2121b43070a5342a38e25c8bb62e415be6f" },
  { version: "m8-live-03", title: "Experimental M8 · m8-live-03 · Live scenes / HOME pages / tuner calibration", digest: "74cf047f081bcfaee23c024ad0ccffad37dd39318e9ce9a03c03924a8cb50fa3" },
  { version: "m8-live-02", title: "Experimental M8 · m8-live-02 · Live scene grid / Preset and Global Settings", digest: "6e356d4669ed5c16be957b3063bf38a97428fa230071fd011a9833c97a122252" },
  { version: "m8-tempo-01", title: "Experimental M8 · m8-tempo-01 · Master BPM / MIDI Clock / LLFX footswitches", digest: "35d5030c9ddb1cd5413b7cda4c8e38c848ae25e88e23469ae71e5470b1bea869" },
  { version: "m8-direct-01", title: "Experimental M8 · m8-direct-01 · Direct FX / Chain or Live startup", digest: "06ddf187e49942fe6058cd71e4818ba09b115e02e3c3e2292301ccd305ddba60" },
  { version: "m8-live-01", title: "Experimental M8 · m8-live-01 · Live scenes / HOME navigation", digest: "61f64ca25a8461664f605b8c1c7a7de4f346f662eda34071b010c51bf9bdb07e" },
  { version: "m8-slots-01", title: "Experimental M8 · m8-slots-01 · Add LLFX to selected slot", digest: "1310f71892db01472fed3f6d716f982d824db63ce9bcef91352c3929aa11877b" },
  { version: "m8-panel-03", title: "Experimental M8 · m8-panel-03 · Color DMA indicator", digest: "2e808fcd3936ac5353968c86f2b07711503e1e266009a4d2601dbbd643a79665" },
  { version: "m8-panel-02", title: "Experimental M8 · m8-panel-02 · Silkscreen / startup lights", digest: "9c16321e2dd6444ac0513cbafec7f4e68c596142a79e85384032268194659cb1" },
  { version: "m8-panel-01", title: "Experimental M8 · m8-panel-01 · EttoreBox pedal UI", digest: "15c354a4313f7510db6bc143910a06c66b0310b630eff06ddd5175adf4bceec4" },
  { version: "m8-dma-01", title: "Experimental M8 · DMA8 trial · measured peak limit 98%", digest: "ce7b91e6efe84eaf5642e7f6a659ad4af78c463ecca44d1bf6df866dc5f30427" },
  { version: "m8-llfx-04", title: "Experimental M8 · LLFX 1.4 · Extended controls", digest: "e88ebac137ccbd4a53e0e4790a1f2a3f1ab31eeb4b411704142a6c27057f0099" },
  { version: "m8-ui-03", title: "Experimental M8 · Graphic pedal UI · LLP / LLFX / CAB", digest: "f317cc729e5934defd35391dd648e0eb674a1b5b673fce75bd079741463de898" },
  { version: "m8-ui-02", title: "Experimental M8 · Lower CPU0 overhead and Master redraw", digest: "242d5cce7a459277821f1bd256d62786238c9066f79e6c166828bca014535dcc" },
  { version: "m8-cab-01", title: "Experimental M8 · CAB head / CPU1 tail · shared IR library", digest: "23ab205ade108c64cd6305698b9621876524ee359e08c9d93958b91f16b76e19" },
  { version: "m8-ui-01", title: "Experimental M8 · Pedal and web editor · LLFX library", digest: "f173d1a8dd1a4ae81435c27ae09b4896b12a4d80409fcd4a4594cdcebf9ecfcf" },
  { version: "m7-presets-03", title: "Experimental M7 · Live scene switching · 40 presets", digest: "8e5679d55cc32680caf0126d28c4d4fbc2beaae2c72f5ca2ecb9d6476cd5060e", linkOnly: true },
  { version: "m7-presets-02", title: "Experimental M7 · 40 LLP presets · four scenes", digest: "c846072065ffd1074ae1c17c0460e579f6beb2075d7ab5fd5a0425becb5688bd", linkOnly: true },
  { version: "m7-presets-01", title: "Experimental M7 · 8 preset slots", digest: "cc7b36a819906d4be8f697b02e953242ea01514eeec6a678b8627175d7b99fc0", linkOnly: true },
  { version: "m6-usb-01", title: "Experimental M6 · USB Audio / adaptive DMA · 48 kHz core", digest: "3f871b602cd92d0cec0e20b5243b80f69d629a19bb5b20d5dfccf74385ca7510" },
  { version: "m6-wet-02", title: "Experimental M6 · 90% MINIMAL / manual DMA override", digest: "e6ab3fb6d94876a075e33891c3b01ed99c77e59377bd0df76263b195fa5e4446" },
  { version: "m6-wet-01", title: "Experimental M6 · CPU1 wet delay · 48 kHz", digest: "a3ac2705483d9130f0966f22f220024a13725d4d08a28573575a96e48b69d440" },
  { version: "m6-chain-01", title: "Experimental M6 · Serial chains and Digital Delay", digest: "8b3915665b7b0e7a3e55672177001f35dc2b363ba80af330f8e57eea0882ce5c" },
  { version: "m6-latency-01", title: "Experimental M6 · Latency · DMA8–128", digest: "ea5b2a4671faef7fe95fd47744d6f4f87fb2fcb7f2fb3493606c07cc2d8588a0", linkOnly: true },
  { version: "m6-adaptive-01", title: "Experimental M6 · Adaptive DMA16/32/64 · 48 kHz", digest: "14b3e064179ae397506f4dfecd2a37f873a1c9886172b061be4fe1ebbb81845f", linkOnly: true },
  { version: "m6-store-02", title: "Experimental M6 · 320 KiB effect library · 48 kHz / DMA16", digest: "81363936afc5398f0da63a1be7c85e87a56fe1f7304e210bebdd67459d11591c" },
  { version: "m6-store-01", title: "Experimental M6 · Installed effects · 48 kHz / DMA16", digest: "990e7062c5bc53752a28fcd5d3d4ddf633d18b9bec6fb740f10b3722afbe5229" },
  { version: "m5-dma16-01", title: "Experimental M5 · DMA timing · 48 kHz / DMA16", digest: "615b81c26afe714bdfe935f55b0ebea04081fe01f28ddc80dea552abd7d9b76f" },
  { version: "m5-dma32-01", title: "Experimental M5 · DMA timing · 48 kHz / DMA32", digest: "c2799aea358770d490deee9c5e5637832b8d7381635c9dcd31c3b60e588f3846" },
  { version: "m5-dma64-01", title: "Experimental M5 · DMA timing · 48 kHz / DMA64", digest: "04139d1b05c0740566468bfc41ebc3674cd2a674efdafe7e61d54b91b2e05c34" },
  { version: "m5-kentaur-01", title: "Experimental M5 · KENTAUR · m5-kentaur-01 · 48 kHz / DMA16", digest: "c37ffdad6eb5b034ed40c5b5180b294cc0d33c2a19b8bc05729b174fb7bc4335" },
  { version: "m5-klon-01", title: "Archived M5 · RAM module loader · m5-klon-01 · 48 kHz / DMA16", digest: "4e5df50ffd8c0cdea2c2059e3f4d5c137b3187dfb95b2cc8d3d87da1945ae09b", linkOnly: true },
  { version: "m4-route-02", title: "M4 Parallel Guitar Routing · m4-route-02 · 48 kHz / DMA16", digest: "c75c236776465cad56e23ecc80f3b422c5874eeed718adeea7d1151a234afc0d" },
  { version: "m4-chain-01", title: "M4 Guitar Effect Chain · m4-chain-01 · 48 kHz / DMA16", digest: "e2cd79e51935722f3759f38ce626c3ccb28448d9d2b0631b0afa55b24fc0598a" },
  { version: "m3-core-04", title: "M3 Core Services · Factory BlackBox USB identity · 48 kHz / DMA16", digest: "6dc204d8a4d50654c6efd6f2f7c3a249a9e648cbe37498fac3fee44a9aa97268" },
  { version: "m3-core-03", title: "M3 Core Services · USB Audio discovery · 48 kHz / DMA16", digest: "08bff1f0df18b43b22b75e98b79f6d146203f98d80235558ecefa2d2d0659d5e" },
  { version: "m3-core-02", title: "M3 Core Services · PARA / silent tuner · 48 kHz / DMA16", digest: "22ae1dbbd03e822795bc614ad27fcc428c737b1aae2d7b8f7db68695b50b172a" },
  { version: "m3-core-01", title: "M3 Core Services · m3-core-01 · 48 kHz / DMA16", digest: "17b60ae8f924b4bbc65d4b81fd07eade571503d9d963740f96871238e610ae76" },
  { version: "0.2.2", title: "0.2.2 · DMA startup fix", digest: "962bcbf8383a3e5f46b58fd56e065d1e80a46bb733b541cbbac0aee71646bbed" },
  { version: "0.2.1", title: "0.2.1 · Audio startup diagnostics", digest: "db53c5c760bc34099979be3948eb23eaf2bfc58a6d118fc2772ef1daec54f4ac" },
  { version: "0.2.0", title: "0.2.0 · M2 baseline", digest: "c1482e44391886fac572d18718392d404690af31b214f76b925d5bb7b47e3c9a" },
  { version: "0.1.0", title: "0.1.0 · First bench check", digest: "8d2eb423e5e6026bfda63f5c0872cfd106b86ec5082d8639af42b4fd1583556b" },
  { version: "m3-gate-01", title: "Experimental · Smart Gate · 48 kHz / DMA16", digest: "e9677840fc6997ce83d9b0d0fa3e4edc1cf28f8c1d9dfc429e1c04de341fcc10", linkOnly: true },
  { version: "bench-perf-48000-64", title: "0.2.2 · Bench only · 48 kHz / DMA64", digest: "d16597879891a3efdb9773080879b0b2114ba9ce49a4e122cf54d07d8ba11a00", linkOnly: true },
];

// Promote a specifically approved prerelease; staging another prerelease does
// not change the default. A newer stable release supersedes this promotion.
const stable=builds.find(b=>b.paired && !b.linkOnly && !b.version.split("+")[0].includes("-"));
const promoted=builds.find(b=>b.version==="0.4.0-alpha.2" && b.paired && !b.linkOnly);
const selected=promoted && builds.indexOf(promoted)<builds.indexOf(stable) ? promoted : stable;
const newest=builds.find(b=>b.paired && !b.linkOnly);
const alternative=newest!==selected ? newest : stable!==selected ? stable : builds.find(b=>b!==selected && !b.linkOnly);
export const defaultVersion = selected.version;
export function installerChoices() {
  return [selected, alternative].filter(Boolean).map(build =>
    build.modern ? {...build,title:"Previous experimental build"} : build);
}

async function getBytes(url) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error("Could not load " + url + " — HTTP " + response.status);
  return new Uint8Array(await response.arrayBuffer());
}

export async function loadBuild(version, modern=false) {
  const build = builds.find(entry => entry.version === version);
  if (!build) throw new Error("Unknown COMPUTE build");
  if (modern && build.modern) return {...await loadBuild(build.modern), selection:version};
  const dir = "./firmware/" + version + "/";
  const manifest = await getBytes(dir + "manifest.json");
  if (await sha256hex(manifest) !== build.digest) throw new Error("Manifest SHA-256 mismatch");
  const meta = JSON.parse(new TextDecoder().decode(manifest));
  const { packages, label } = meta;
  const profile = modern ? "Modern" : "Legacy";
  const entry = build.paired ? packages.find(p => p.profile === profile) : packages[0];
  if (build.paired && (meta.product !== "COMPUTE" || meta.version !== version ||
      packages.length !== 2 || entry?.protocolId !== (modern ? "BlackBox_975" : "BlackBox_974")))
    throw Error("Inconsistent firmware profile");
  const pkg = await verifyPackage(await getBytes(dir + entry.file), entry);
  return { ...pkg, label, displayLabel: build.modern || version===archivedModern ? "COMPUTE · Previous experimental build" : build.displayLabel ?? label, sha256: entry.sha256,
    version, selection:version, file:entry.file, profile:entry.profile, build:meta.build };
}
