// SPDX-License-Identifier: GPL-3.0-only
import {isHexAccent} from "./module-ui.js?v=ui-081";

// Only called for an explicit, validated UI 4 definition.
// Repeated selector pairs with a bipolar amount form a routing matrix.
// Require matching captions so sharing column headings never drops a label.
export function matrixFields(layout,params) {
  const fields=new Map();
  for(const {table} of layout?.editor?.blocks||[]) {
    if(!table || table.length<2 || table[0].length!==3) continue;
    if(table.every(row=>row.every((k,c)=>layout.fields[k].widget===(c===2?5:2) &&
        params[k].name===params[table[0][c]].name))) {
      table.forEach((row,i)=>row.forEach(k=>fields.set(k,{row:i+1,caption:params[k].name})));
    }
  }
  return fields;
}

export function editorGrid(h,editor,widgets,palette,matrix) {
  const grid=h("div",{className:"ui4"});
  grid.style.setProperty("--columns",editor.columns);
  for(const block of editor.blocks) {
    const fold="fold" in block;
    const box=h(fold?"details":"section",{className:"ui4-block"},
      h(fold?"summary":"h4",{textContent:block.title}));
    if(fold) box.open=!block.fold;
    const {accent}=block;
    if(accent!==undefined) box.style.setProperty("--accent",isHexAccent(accent)?accent:palette[accent]);
    if(isHexAccent(accent)) box.style.setProperty("--ink",accent);
    box.style.gridColumn="span "+block.span;
    const table=block.table && h("table",{});
    const compact=table && matrix.has(block.table[0][0]);
    if(compact) {
      table.className="ui4-matrix";
      const head=h("tr",{},h("th",{scope:"col",textContent:"#"}));
      for(const field of block.table[0]) head.append(h("th",{scope:"col",
        textContent:matrix.get(field).caption}));
      table.append(h("thead",{},head));
    }
    const body=compact ? h("tbody",{}) : table||box;
    for(const row of block.table||block.rows) {
      const line=h(table?"tr":"div",{className:table?"":"ui4-row"});
      if(compact) line.append(h("th",{scope:"row",textContent:matrix.get(row[0]).row}));
      for(const field of row) {
        const widget=widgets[field];
        if(widget) line.append(table?h("td",{},widget):widget);
      }
      body.append(line);
    }
    if(compact) table.append(body);
    if(table) box.append(table);
    grid.append(box);
  }
  return grid;
}

// Select a field locally before asking the pedal to listen for a CC.
// Intercept the whole control, including its reset label and native select.
export function gridLearn(h,grid,targets,slot,demo,read,send) {
  const hint=h("span",{role:"status"});
  const button=h("button",{type:"button",className:"midi-learn",disabled:!!demo,
    title:demo ? "Connect a pedal to learn" : "Choose a control, then move a MIDI controller"});
  const bar=h("div",{className:"grid-learn"},hint,button);
  let choosing=false;
  function choose(on) {
    choosing=on;
    for(const {widget,field,kind,name} of targets) {
      widget.querySelector(".learn-target")?.remove();
      for(const child of widget.children) child.inert=on;
      if(on) widget.append(h("button",{type:"button",className:"learn-target",ariaLabel:"Assign "+name,
        onclick:e=>{
          e.preventDefault();
          choose(false);
          button.focus({preventScroll:true});
          send([kind,slot,field]);
        }}));
    }
    button.refresh();
  }
  button.refresh=()=>{
    const midi=read();
    const armed=targets.find(t=>midi.slot===slot && midi.learn===t.kind && midi.field===t.field);
    for(const {widget,field} of targets) {
      const map=midi.maps.find(m=>m?.slot===slot && m.field===field);
      if(map) widget.dataset.cc="CC "+map.cc;
      else delete widget.dataset.cc;
      widget.classList.toggle("learn-armed",widget===armed?.widget);
    }
    const active=!!armed || choosing;
    hint.textContent=armed ? armed.name+" · Move a MIDI controller" : choosing ? "Choose a control" : "";
    button.textContent=active ? "Cancel" : "MIDI Learn";
    button.setAttribute("aria-pressed",active);
    button.onclick=()=>armed ? send([0,0,0]) : choose(!choosing);
  };
  grid.onkeydown=bar.onkeydown=e=>{
    if(e.key==="Escape" && button.getAttribute("aria-pressed")==="true") {
      e.preventDefault();
      button.click();
      button.focus();
    }
  };
  button.refresh();
  return bar;
}

export function editorControl(h,p,style,k,bindSlider,format,linear=false) {
  const bipolar=style===5, knob=style===4||bipolar;
  const slider=h("input",{type:"range",min:p.min,max:p.max,step:p.step,value:p.value,
    ariaLabel:p.name,disabled:!!p.readOnly});
  const output=h("output",{}), label=h("span",{textContent:p.name});
  const control=h("div",{className:"ui4-control"},label);
  const buttons=[];
  const set=n=>{
    if(p.readOnly) return;
    const next=Math.max(p.min,Math.min(p.max,n));
    if (slider.valueAsNumber===next) return;
    slider.value=next;
    slider.oninput();
  };
  const submit=n=>{set(n);slider.onchange();};
  let dial;
  function paint() {
    const n=Number(slider.value), progress=(n-p.min)/(p.max-p.min||1);
    const text=String(format(n));
    if (output.value!==text) {
      output.value=text;
      slider.setAttribute("aria-valuetext",text);
    }
    if(linear) {
      slider.style.setProperty("--position",progress*100+"%");
    } else if(knob) {
      dial.style.setProperty("--angle",(progress*270-135)+"deg");
      dial.style.setProperty("--start",(bipolar?Math.min(progress,.5)*270:0)+"deg");
      dial.style.setProperty("--end",(bipolar?Math.max(progress,.5):progress)*270+"deg");
    }
    for(const [j,button] of buttons.entries()) {
      if(style===6) {
        button.setAttribute("aria-checked",String(n===p.max));
        if (button.textContent!==text) button.textContent=text;
      } else button.setAttribute("aria-pressed",String(n===p.min+j*p.step));
    }
  }
  if(linear) {
    control.classList.add("ui4-fader");
    control.append(slider,output);
  } else if(knob) {
    dial=h("div",{className:"ui4-dial"+(bipolar?" bipolar":""),title:"Drag vertically, Shift for fine adjustment"},slider);
    control.append(dial,output);
    // Keep the native range for keyboard navigation and assistive technology.
    let origin;
    dial.onpointerdown=e=>{
      if(e.button || p.readOnly || origin) return;
      e.preventDefault();
      slider.focus({preventScroll:true});
      slider.onpointerdown();
      dial.setPointerCapture(e.pointerId);
      origin={id:e.pointerId,y:e.clientY,value:+slider.value};
    };
    dial.onpointermove=e=>{
      if(origin?.id!==e.pointerId) return;
      const scale=e.shiftKey ? p.step/6 : Math.max(p.step/8,(p.max-p.min)/145);
      set(origin.value+Math.round((origin.y-e.clientY)*scale/p.step)*p.step);
    };
    dial.onlostpointercapture=e=>{
      if(origin?.id===e.pointerId) {origin=null;slider.onchange();}
    };
  } else {
    slider.hidden=true;
    const strip=h("div",{className:"ui4-strip"});
    for(let i=0;i<(style===6?1:p.choices.length);i++) {
      const value=p.min+i*p.step;
      const button=h("button",{type:"button",textContent:format(value),disabled:!!p.readOnly,
        onclick:()=>submit(style===6 && +slider.value===p.min?p.max:value)});
      if(style===6) {button.setAttribute("role","switch");button.setAttribute("aria-label",p.name);}
      buttons.push(button);
      strip.append(button);
    }
    control.append(strip,slider);
  }
  bindSlider(slider,k,()=>+slider.value,paint);
  control.refreshScale=()=>{
    if(style===7) buttons.forEach((b,j)=>{b.textContent=format(p.min+j*p.step);});
    paint();
  };
  control.confirmValue=n=>{
    if (slider.valueAsNumber===n) return;
    slider.value=n;
    paint();
  };
  return control;
}
