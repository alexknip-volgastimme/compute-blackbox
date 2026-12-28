// SPDX-License-Identifier: GPL-3.0-only
// parameter and service references are one-based in the LMD1 wire format.
export function decodeModuleUI(bytes,count) {
  const extended=!!(bytes[0]&128), tree=!!(bytes[0]&64), groups=bytes[0]&63, rules=bytes[1];
  const first=extended ? 9 : 6, n=extended ? bytes[7] : 16, header=first+n;
  if (groups>32 || n<2 || n>32 || bytes.length<header+2*count+17*groups+8*rules)
    throw Error("Invalid LLFX UI size");
  const roles=Array.from(bytes.slice(2,extended ? 7 : 6));
  const refs=Array.from(bytes.slice(first,header));
  const present=extended || !!roles[0];
  const used=roles.filter(Boolean).concat(refs);
  if (used.some(r=>r>count) || (!roles[0] && roles.slice(1,4).some(Boolean)) ||
      (present ? refs.includes(0) || new Set(refs).size!==n : refs.some(Boolean)) ||
      (extended && (new Set(used).size!==used.length || ((bytes[8]&127)>>1)>16 || (roles[0] && n!==16))))
    throw Error("Invalid LLFX sequence bindings");
  const sequence=present ? {pattern:roles[0]-1,length:(roles[4]||0)-1,
    steps:refs.map(r=>r-1)} : null;
  // COMPUTE 0.8.9 adds hints 4–7. Preserve them while the editor uses
  // the existing range and choice controls.
  const fields=[];
  for (let i=0;i<count;++i) {
    const group=bytes[header+2*i], widget=bytes[header+1+2*i];
    if ((group>groups && !(tree && (group===62 || group===63))) || widget>7) throw Error("Invalid LLFX widget");
    fields.push({group,widget});
  }
  const sections=[];
  let at=header+2*count, alias=at+17*groups+8*rules;
  function title(start) {
    const label=bytes.slice(start,start+16), end=label.indexOf(0);
    if (end<1 || label.slice(0,end).some(c=>c<32 || c>126))
      throw Error("Invalid LLFX section");
    return new TextDecoder().decode(label.slice(0,end));
  }
  for (let i=0;i<groups;++i,at+=17) {
    const flags=bytes[at], panel=title(at+1);
    const parent=flags&31;
    if (tree ? parent>i || (parent && ((flags&32) || sections[parent-1].inline)) : flags>2)
      throw Error("Invalid LLFX menu parent");
    const editor=flags&128 ? title(alias) : panel==="MORE" ? "ADVANCED" : panel;
    if (flags&128) alias+=16;
    sections.push({kind:tree ? (flags>>6)&1 : flags,title:editor,
      ...(tree ? {parent,inline:!!(flags&32),panel} : {})});
  }
  if (extended && bytes[8]>>1) {
    if (bytes[8]&128) {
      const mode=bytes[alias++];
      if (!mode || mode>count || refs.includes(mode)) throw Error("Invalid graph label selector");
      sequence.alternate=mode-1;
    }
    const length=(bytes[8]&127)>>1;
    const label=bytes.subarray(alias,alias+length);
    if (length<2 || label[length-1]!==0 || label.slice(0,-1).some(c=>c<32 || c>126))
      throw Error("Invalid graph title");
    sequence.title=new TextDecoder().decode(label.slice(0,-1));
    alias+=length;
  }
  if (bytes.length!==alias) throw Error("Invalid LLFX UI size");
  const placements=[], alternate=new Set();
  const menu=g=>sections[g-1]?.inline ? 0 : g;
  for (let i=0;i<rules;++i,at+=8) {
    const field=bytes[at], kind=bytes[at+1], group=bytes[at+2], rank=bytes[at+3];
    if (kind===3) {
      const home=fields[field]?.group;
      if (!tree || i!==placements.length || count+i>=255 || field>=count || group>groups ||
          rank>count || rank<placements.at(-1)?.rank || bytes.subarray(at+4,at+8).some(Boolean) ||
          home>=62 || menu(home)===menu(group) || used.includes(field+1) ||
          placements.some(p=>p.field===field && menu(p.group)===menu(group)))
        throw Error("Invalid LLFX UI reference");
      placements.push({field,group,rank});
    } else if (kind===5) {
      if (!sequence?.title || !sequence.steps.includes(field) || fields[field].zero!==undefined ||
          bytes.subarray(at+2,at+6).some(Boolean)) throw Error("Invalid graph zero");
      fields[field].zero=bytes[at+6]+256*bytes[at+7];
    } else if (kind===4) {
      if (!tree || field>=count || alternate.has(field) || fields[field].widget===3 || used.includes(field+1) ||
          !group || group>count || field===group-1 || rank ||
          bytes[at+4]!==1 || bytes.subarray(at+5,at+8).some(Boolean)) throw Error("Invalid alternate choices");
      alternate.add(field);
      fields[field].alternate=group-1;
    } else if (field>=count || kind>2 || group>count || rank>1 ||
               (kind===2 && placements.some(p=>p.field===field)))
      throw Error("Invalid LLFX UI rule");
  }
  // A single widget per canonical field even when multiple panel menus are open.
  return {sequence,fields,sections,...(placements.length || alternate.size ? {placements,version:3} : {version:tree ? 2 : 1})};
}

export const isHexAccent=value=>typeof value==="string" && /^#[0-9a-fA-F]{6}$/.test(value);

// The JSON footer immediately precedes the compact panel layout. The pedal
// validates its length only. All references are zero-based descriptor indices.
export function editorLayout(b,end,meta,count) {
  if(b[6]!==6 || end<meta+16 || b[end-4]!==85 || b[end-3]!==73 || b[end-2]!==52 || b[end-1]) return null;
  const length=b[end-6]+256*b[end-5];
  const check=ok=>{if(!ok) throw Error("Invalid LLFX editor layout");};
  const keys=(o,list)=>check(o && typeof o==="object" && !Array.isArray(o) && Object.keys(o).every(k=>list.includes(k)));
  const integer=(n,max,min=1)=>check(Number.isInteger(n) && n>=min && n<=max);
  integer(length,8192);
  check(end-length-6>=meta+10+14*count);
  const json=new TextDecoder("utf-8",{fatal:true}).decode(b.subarray(end-length-6,end-6));
  const editor=JSON.parse(json), seen=new Set();
  keys(editor,["columns","blocks"]);
  integer(editor.columns,8);
  check(Array.isArray(editor.blocks));
  integer(editor.blocks.length,64);
  for(const block of editor.blocks) {
    keys(block,["title","span","fold","rows","table","accent"]);
    check(typeof block.title==="string" && /^[^<>\x00-\x1f]{1,48}$/u.test(block.title));
    integer(block.span,editor.columns);
    if("fold" in block) check(typeof block.fold==="boolean");
    if("accent" in block && !isHexAccent(block.accent)) integer(block.accent,7,0);
    check(("table" in block)!==("rows" in block));
    const rows=block.table??block.rows;
    check(Array.isArray(rows) && rows.length);
    for(const row of rows) {
      check(Array.isArray(row) && (!block.table || row.length===rows[0].length));
      integer(row.length,16);
      for(const field of row) {
        integer(field,count-1,0);
        check(!seen.has(field) && b[meta+18+14*field]!==1);
        seen.add(field);
      }
    }
  }
  for(let i=0;i<count;i++) check(b[meta+18+14*i]!==2 || seen.has(i));
  return {editor,size:length+6};
}
