// SPDX-License-Identifier: GPL-3.0-only
import {isHexAccent} from "./module-ui.js?v=ui-081";

// Only called for an explicit, validated UI 4 definition.
export function editorGrid(h,editor,widgets,palette) {
  const grid=h("div",{className:"ui4"});
  grid.style.setProperty("--columns",editor.columns);
  for(const block of editor.blocks) {
    const fold="fold" in block;
    const box=h(fold?"details":"section",{className:"ui4-block"},
      h(fold?"summary":"h4",{textContent:block.title}));
    if(fold) box.open=!block.fold;
    const {accent}=block;
    if(accent!==undefined) box.style.setProperty("--accent",isHexAccent(accent)?accent:palette[accent]);
    box.style.gridColumn="span "+block.span;
    const table=block.table && h("table",{});
    for(const row of block.table||block.rows) {
      const line=h(table?"tr":"div",{className:table?"":"ui4-row"});
      for(const field of row) {
        const widget=widgets[field];
        if(widget) line.append(table?h("td",{},widget):widget);
      }
      (table||box).append(line);
    }
    if(table) box.append(table);
    grid.append(box);
  }
  return grid;
}

export function editorControl(h,p,style,k,bindSlider,format) {
  const bipolar=style===5, knob=style===4||bipolar;
  const slider=h("input",{type:"range",min:p.min,max:p.max,step:p.step,value:p.value,
    ariaLabel:p.name,disabled:!!p.readOnly});
  const output=h("output",{}), label=h("span",{textContent:p.name});
  const control=h("div",{className:"ui4-control"},label);
  const buttons=[];
  const set=n=>{
    if(p.readOnly) return;
    slider.value=Math.max(p.min,Math.min(p.max,n));
    slider.oninput();
  };
  const submit=n=>{set(n);slider.onchange();};
  let dial;
  function paint() {
    const n=Number(slider.value), progress=(n-p.min)/(p.max-p.min||1);
    output.value=format(n);
    slider.setAttribute("aria-valuetext",output.value);
    if(knob) {
      dial.style.setProperty("--angle",(progress*270-135)+"deg");
      dial.style.setProperty("--start",(bipolar?Math.min(progress,.5)*270:0)+"deg");
      dial.style.setProperty("--end",(bipolar?Math.max(progress,.5):progress)*270+"deg");
    }
    for(const [j,button] of buttons.entries()) {
      if(style===6) {
        button.setAttribute("aria-checked",String(n===p.max));
        button.textContent=format(n);
      } else button.setAttribute("aria-pressed",String(n===p.min+j*p.step));
    }
  }
  if(knob) {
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
  control.confirmValue=n=>{slider.value=n;paint();};
  return control;
}
