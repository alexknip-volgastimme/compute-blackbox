// SPDX-License-Identifier: GPL-3.0-only
// Solicited LLFX multirate status over the existing musical SysEx transport.
// A response identifies visible parameter indices, independent of their names.
let sequence=0;
export async function delayReadouts(link,id,slot,scoped=false) {
  const request=[0xf0,0x7d,76,68,1,sequence=(sequence+1)&127];
  for (let n=id>>>0,k=0;k<5;++k,n>>>=7) request.push(n&127);
  link.drain();
  if (!link.send([...request,...(scoped ? [slot] : []),0xf7])) return null;
  const deadline=performance.now()+90;
  while (performance.now()<deadline) {
    const msg=await link.read(Math.max(1,deadline-performance.now()));
    if (!msg) break;
    if (msg.length===23 && msg[4]===3 && msg[22]===247 &&
        request.every((v,k)=>k===4 || msg[k]===v) && msg[11]===slot) {
      const [,note,lo,mid,hi,velocity,confidence,held,channel,ports,frozen]=msg.slice(11,22);
      if (confidence>100 || held>1 || !channel || channel>16 || ports>3 ||
          msg.slice(11,22).some(v=>v>127)) return null;
      const name=n=>["C","C♯","D","D♯","E","F","F♯","G","G♯","A","A♯","B"][n%12]+(Math.floor(n/12)-1);
      const hz=(lo+128*mid+16384*hi)/10;
      return new Map([["status",[
        note ? name(note)+" · "+hz.toFixed(1)+" Hz" : "No note",
        "Velocity "+velocity, "Confidence "+confidence+"%", held ? "HOLD "+name(frozen) : "HOLD off",
        "Ch "+channel, ["No output","USB","BT","USB + BT"][ports]
      ].join(" · ")]]);
    }
    if (msg.length<14 || msg.length>32 || msg.length%2 || msg.at(-1)!==0xf7 ||
        !request.every((v,k)=>msg[k]===(k===4 ? 2 : v))) continue;
    const values=new Map();
    for (let k=11;k<msg.length-1;k+=2) {
      const field=msg[k], code=msg[k+1], rate=code&63;
      if (field>127 || code>127 || ![12,24,48].includes(rate) || values.has(field)) return null;
      values.set(field,rate+"k"+(code&64 ? " · LIMIT" : ""));
    }
    return values;
  }
  return null;
}
