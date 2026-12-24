// SPDX-License-Identifier: GPL-3.0-only
import {firmwareVersion} from "./firmware-version.js?v=1";
import {crc32} from "./stock-assets.js?v=native-5";

// Bump when the wire-to-editor projection changes. Bind the checksum to the
// complete key so a misplaced record cannot describe a different package.
const prefix="compute-controls/";
export const controlKey=(id,crc)=>"1/"+id+"/"+crc;
const checksum=(key,schema)=>crc32(new TextEncoder().encode(key+JSON.stringify(schema)));
export function controlRecord(key,slot) {
  const {name,category,features,layout,ir,longIR}=slot;
  const params=slot.params.map(({value,hidden,readOnly,...base})=>base);
  const schema={name,category,features,layout,ir,longIR,params};
  return [checksum(key,schema),schema];
}

function compatible(schema,count,device) {
  if (!device.incremental || !device.metadata || !Array.isArray(schema?.params) ||
      schema.params.length!==count) return false;
  const {features,layout}=schema;
  if ((features&1 && !device.sequence) || (features&2 && !device.split) ||
      (features&4 && !device.namDual)) return false;
  if (!layout) return !(features&8);
  if (!device.moduleUI || layout.fields?.length!==count ||
      (layout.sequence && !device.sequenceUI)) return false;
  if (layout.version===1) return true;
  if (layout.version!==2 && layout.version!==3) return false;
  // Older builds exposed moduleUI before tree menus and inline groups.
  const version=firmwareVersion(device.firmwareInfo?.version);
  if (layout.version===3)
    return device.demo || !!version && (version[0]>0 || version[1]>8 || version[1]===8 && version[2]>=1);
  if (!version || version[0] || version[1]>4) return true;
  const panel=layout.fields.some(f=>f.group===62) || layout.sections.some(g=>g.inline);
  return version[1]===4 && version[2]>=(panel ? 6 : 5);
}
function decode(key,record,count,device) {
  if (!Array.isArray(record)) return;
  const [crc,schema]=record;
  if (crc===checksum(key,schema) && compatible(schema,count,device)) return schema;
}

const limit=64;
function persist(key,record) {
  try {
    const data=JSON.stringify(record);
    if (data.length>24576) return;
    const keys=Object.keys(localStorage).filter(k=>k.startsWith(prefix) && k!==prefix+key);
    while (keys.length>=limit) localStorage.removeItem(keys.pop());
    localStorage.setItem(prefix+key,data);
  } catch { /* Private browsing and quota limits never block the pedal. */ }
}

export function controlCache() {
  const session=new Map();
  let published;
  // Start alongside the library. Never await HTTP inside a pedal transaction.
  async function refresh() {
    try {
      const response=await fetch(new URL("./modules/controls.json",import.meta.url),{cache:"no-cache"});
      if (response.ok) published=await response.json();
    } catch { /* Offline: session, local storage and ED_SLOT still work. */ }
  }
  async function resolve(device,id,sample,readSlot) {
    const key=controlKey(id,sample.crc), count=sample.values.length;
    const cached=session.get(key);
    if (compatible(cached,count,device)) return cached;
    let schema;
    if (!device.demo) {
      try {
        schema=decode(key,JSON.parse(localStorage.getItem(prefix+key)),count,device);
      } catch { /* Invalid or unavailable browser storage is a miss. */ }
    }
    if (!schema) {
      let record=published?.[key];
      schema=decode(key,record,count,device);
      if (!schema) {
        const slot=await readSlot();
        if (slot.params.length!==count) throw Error("Module definition changed");
        record=controlRecord(key,slot);
        schema=record[1];
      }
      if (!device.demo && compatible(schema,count,device)) persist(key,record);
    }
    if (session.size>=limit) session.delete(session.keys().next().value);
    session.set(key,schema);
    return schema;
  }
  return {refresh,resolve};
}
