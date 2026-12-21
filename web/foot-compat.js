// SPDX-License-Identifier: GPL-3.0-only
// Existing firmware cannot interpret the FOOT roles after TAILS.
// Retain the last LOCAL-only binaries for older connected pedals and DMA3.
const localOnly = {
  "1347703629": {
    "version": 13,
    "sha256": "1ab78f27f33b149f402e308a19ba65da1a4143eea91f97d253c69d0a1941617e",
    "packageBytes": 10542,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "pitschmaschine.llfx"
  },
  "1431716401": {
    "version": 2,
    "sha256": "8dafe581a6b659cb3c34a8a2d569b503b7aa13d3abac7f583c270548596b5d19",
    "packageBytes": 7292,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "optical-vibe.llfx"
  },
  "1380930637": {
    "version": 7,
    "sha256": "44363f6a83e3a21d8958a95382f77a4f2f15d40703de4d5f7db8115d1457cef3",
    "packageBytes": 3798,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "rotormaschine.llfx"
  },
  "1313161804": {
    "version": 15,
    "sha256": "e84052a587d692fe034567fcf681de623dce4f66a2de47eb40f070f0efc3b020",
    "packageBytes": 11940,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "nebelmaschine.llfx"
  },
  "1296647252": {
    "version": 4,
    "sha256": "10521cbfe965a15fbfcf5d406af33b309476bf5d7bbbd2d8639370ac7a7aa7fd",
    "packageBytes": 6026,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "midimaschine.llfx"
  },
  "1161956107": {
    "version": 2,
    "sha256": "445da1e2240cd36d6de832d434d4bd3b08f0991165effd16b6c4556f774c5fc1",
    "packageBytes": 6540,
    "uiVersion": null,
    "minFirmware": null,
    "file": "pad.llfx"
  },
  "1196181844": {
    "version": 9,
    "sha256": "58e0f694a43124fa179bd9b7daaa3bbf29c97ff385bebbbac4b43fec409c2011",
    "packageBytes": 8400,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "glitschmaschine.llfx"
  },
  "1380274260": {
    "version": 2,
    "sha256": "c6257e50043d2fbaa2aabae507aa88804798c14ced06b1e4d44c528c71d57350",
    "packageBytes": 14430,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "repeat.llfx"
  },
  "1398035019": {
    "version": 12,
    "sha256": "ecf10027db44550d62871df9d9afce94d888af4c8ddb13894852fa183b286211",
    "packageBytes": 15474,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "STRECKWERK.llfx"
  },
  "1179405635": {
    "version": 1,
    "sha256": "842e3559ec733f69a04eab3187e1fd330fe57952588e26a7221b1cdaf1fb8abb",
    "packageBytes": 13616,
    "uiVersion": 2,
    "minFirmware": "0.4.6",
    "file": "fluerescent-micro.llfx"
  },
  "1397769547": {
    "version": 16,
    "sha256": "d6b678fcf0310490b1521b9a03685068cee88e338ff225d60c9b8c6e810c01a9",
    "packageBytes": 8084,
    "uiVersion": 2,
    "minFirmware": "0.5.0-alpha-fft",
    "file": "spektralmaschine.llfx"
  }
};

export function compatibleModule(row,version) {
  const prior=localOnly[row.id];
  if (!prior || !version || !/^0\.[0-6]\./.test(version)) return row;
  return {...row,...prior,url:new URL("./compat/foot-local/"+prior.file,import.meta.url).href};
}
