// SPDX-License-Identifier: GPL-3.0-only
import {presetColorNames,presetColorWords} from "./preset-colors.js";

const $=id=>document.getElementById(id);
const element=(tag,props)=>Object.assign(document.createElement(tag),props);

// Keep the modal outside any disabled editor fieldset, including during import.
function ask(title,action,message,field) {
  const dialog=element("dialog",{id:"demo-question"});
  dialog.setAttribute("aria-labelledby","demo-question-title");
  const form=element("form",{noValidate:true});
  form.append(element("h2",{id:"demo-question-title",textContent:title}));
  const note=element("p",{id:"demo-question-message",textContent:message});
  note.setAttribute("aria-live","polite");
  let input;
  if (field) {
    input=element("input",{value:field.value,maxLength:field.limit,autocomplete:"off",spellcheck:false,
      enterKeyHint:"done",autofocus:true});
    const label=element("label",{textContent:"Name"});
    label.append(input);
    form.append(label);
    input.setAttribute("aria-describedby",note.id);
    input.oninput=()=>{
      note.classList.remove("error");
      note.textContent=message;
      input.removeAttribute("aria-invalid");
    };
  } else dialog.setAttribute("aria-describedby",note.id);
  const buttons=element("footer",{className:"row"});
  const cancel=element("button",{type:"button",textContent:"Cancel",autofocus:!field});
  buttons.append(cancel,element("button",{type:"submit",textContent:action}));
  form.append(note,buttons);
  dialog.append(form);
  document.body.append(dialog);
  return new Promise(resolve=>{
    let answer=field ? null : false;
    cancel.onclick=()=>dialog.close();
    form.onsubmit=e=>{
      e.preventDefault();
      if (field) {
        const error=field.validate(input.value);
        if (error) {
          note.classList.add("error");
          note.textContent=error;
          input.setAttribute("aria-invalid","true");
          input.focus();
          return;
        }
      }
      answer=field ? input.value : true;
      dialog.close();
    };
    dialog.onclose=()=>{dialog.remove();resolve(answer);};
    dialog.showModal();
    input?.select();
  });
}

export const demoDialogs={
  confirm:(message,title,action)=>ask(title,action,message),
  name:(title,action,value,limit,validate)=>ask(title,action,
    "Use 1–"+limit+" printable ASCII characters.",{value,limit,validate})
};

function rgb(word) {
  return [Math.round((word>>11)*255/31),Math.round((word>>5&63)*255/63),Math.round((word&31)*255/31)];
}
const css=word=>"rgb("+rgb(word).join(",")+")";

export function demoColors() {
  const scenes=$("live-scenes"), save=$("save-as-color");
  const chip=element("button",{type:"button",id:"demo-preset-color",className:"demo-color-chip"});
  const copy=element("button",{type:"button",className:"demo-color-chip"});
  $("live-name").after(chip);
  $("preset-color").hidden=true;
  save.hidden=true;
  save.after(copy);
  function paintChip(button,index) {
    button.style.setProperty("--swatch",css(presetColorWords[index]));
    button.title=button.ariaLabel="Preset color · "+presetColorNames[index];
  }
  // Save As has its own draft. Its color must not change the live sound.
  new MutationObserver(()=>paintChip(copy,+save.value)).observe(save,{childList:true});
  copy.onclick=()=>open(copy,"Save as",presetColorWords[+save.value],i=>{
    save.value=String(i);
    save.dispatchEvent(new Event("change"));
    paintChip(copy,i);
  });
  const popup=element("div",{id:"demo-colors",hidden:true,role:"group"});
  const title=element("span"), swatches=element("div");
  popup.append(title,swatches);
  let owner;
  function close(focus=false) {
    if (!owner) return;
    popup.hidden=true;
    owner.setAttribute("aria-expanded","false");
    if (focus) owner.focus({preventScroll:true});
    owner=null;
  }
  function open(button,label,word,choose) {
    if (owner===button) return close();
    close();
    owner=button;
    button.setAttribute("aria-expanded","true");
    title.textContent=label;
    popup.ariaLabel=label;
    swatches.replaceChildren(...presetColorWords.map((value,i)=>{
      const swatch=element("button",{type:"button",ariaLabel:presetColorNames[i],title:presetColorNames[i],
        onclick:()=>{close(true);if (value!==word) choose(i);}});
      swatch.setAttribute("aria-pressed",String(value===word));
      swatch.style.setProperty("--swatch",css(value));
      return swatch;
    }));
    (button.closest("dialog")||document.body).append(popup);
    popup.hidden=false;
    const rect=button.getBoundingClientRect();
    const left=button===chip ? rect.right-popup.offsetWidth : rect.left;
    popup.style.left=Math.max(6,Math.min(left,innerWidth-popup.offsetWidth-6))+"px";
    popup.style.top=Math.max(6,rect.bottom+popup.offsetHeight+12<=innerHeight ?
      rect.bottom+6 : rect.top-popup.offsetHeight-6)+"px";
    (swatches.querySelector('[aria-pressed="true"]')||swatches.firstChild).focus({preventScroll:true});
  }
  function dismiss(e) {
    if (owner && !popup.contains(e.target) && e.target!==owner) close();
  }
  document.addEventListener("pointerdown",dismiss,true);
  document.addEventListener("focusin",dismiss);
  document.addEventListener("keydown",e=>{
    if (owner && e.key==="Escape") {e.preventDefault();e.stopPropagation();close(true);}
  },true);
  window.addEventListener("resize",()=>close());
  document.addEventListener("scroll",()=>close(),true);
  $("save-as-dialog").addEventListener("close",()=>close());
  return (state,change)=>{
    close();
    paintChip(chip,state.color);
    chip.onclick=()=>open(chip,"Color",presetColorWords[state.color],i=>$("preset-swatches").children[i].click());
    for (const [i,button] of [...scenes.children].entries()) {
      const word=state.sceneColors[i];
      const [r,g,b]=rgb(word);
      button.style.setProperty("--scene",css(word));
      button.style.setProperty("--scene-text",r*299+g*587+b*114<115000 ? "white" : "var(--bg)");
      button.title="Select scene "+button.textContent+" · Press again to edit color";
      button.onclick=()=>{
        if (scenes.hasAttribute("aria-busy")) return;
        if (button.getAttribute("aria-pressed")!=="true") return change(i);
        open(button,"Scene "+button.textContent+" · Color",word,k=>change(i,presetColorWords[k]));
      };
    }
  };
}
