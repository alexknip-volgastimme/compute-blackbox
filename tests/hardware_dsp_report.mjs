// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {hardwareDspDiagnostic} from "../web/llfx.js";
import {formatHardwareDsp} from "../web/hardware-dsp-report.js";
import {pack7,unpack7} from "../web/pxota.js";

function encode(words) {
  const bytes=new Uint8Array(words.length*4);
  const view=new DataView(bytes.buffer);
  words.forEach((value,i)=>view.setUint32(i*4,value,true));
  return [...bytes];
}

function pedal(supported=true) {
  let reply, count=0, token;
  const pages=[];
  return {
    pages,
    send(frame) {
      const request=unpack7(frame.slice(1,-1));
      const header=request.slice(6,13);
      const page=header[5]+256*header[6];
      assert.equal(header[0],65);
      token ??= header.slice(1,5);
      assert.deepEqual(header.slice(1,5),token);
      pages.push(page);
      let body=[...header,supported ? 0 : 5];
      if (page===0) assert.deepEqual(request.slice(13,-1),[1,0]);
      if (page===1) {
        ++count;
        body=body.concat(encode([1,count===1 ? 3 : 4,count===1 ? 0 : 1,0,8,48000,360,0,37840,0,360]));
      }
      if (page===2 || page===3) body=body.concat(encode([24000,300,160,3580,63,2,0,6,0,0,0,0]));
      if (page===16) body=body.concat(encode([1,256,1,0,54,300,244,3601,1,0,-12,1032,140,160]));
      reply=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((a,b)=>a+b,0)&255]),0xf7];
      return true;
    },
    async read() { return reply; }
  };
}

const progress=[], link=pedal();
const result=await hardwareDspDiagnostic(link,1,false,count=>progress.push(count));
assert.deepEqual(progress,[0,1]);
assert.deepEqual(link.pages,[0,1,1,2,3,16,4]);
assert.equal(result.rows[0][10],-12);
const report=formatHardwareDsp(result,{id:{text:"BlackBox_975"},name:"Mock pedal"});
assert.match(report,/CPU1 job time/);
assert.match(report,/FFT\/IFFT real 256.*overflow DC -12/);
await assert.rejects(hardwareDspDiagnostic(pedal(false),1,false),/Install the Hardware DSP experimental firmware/);
console.log("PASS Hardware DSP USB MIDI framing, polling, result decoding and release");
