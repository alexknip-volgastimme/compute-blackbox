// SPDX-License-Identifier: GPL-3.0-only
// COMPUTE Editor GATT. The value carries raw editor bodies, outside MIDI.
import {identityFromText} from "./pxota.js?v=unified-3";
import {decodeEditorEvent} from "./editor-events.js?v=events-1";

const service="77cc0001-b177-4cb0-9e45-e681bd6a9c01";
const characteristic="77cc0002-b177-4cb0-9e45-e681bd6a9c01";
export const bluetoothHelp="Web Bluetooth requires HTTPS and Chrome or Edge on Windows, or Chrome on Android.";
const message="Disconnected — Reconnect";
const library=new Set([1,2,4,6,7,11,14,60]);
const allowed=new Set([5,9,12,35,36,37,38,39,40,41,42,50,59,66]);
const reads=new Set([5,9,12,35,36,37,39,40,41,66]);

class BluetoothTimeout extends Error {}

function within(promise,ms,reason,signal) {
  let timer, abort;
  return new Promise((resolve,reject)=>{
    promise.then(resolve,reject);
    abort=()=>reject(signal.reason);
    if (signal.aborted) {abort();return;}
    signal.addEventListener("abort",abort,{once:true});
    timer=setTimeout(()=>reject(new BluetoothTimeout(reason)),ms);
  }).finally(()=>{
    clearTimeout(timer);
    signal.removeEventListener("abort",abort);
  });
}

const connections=new WeakMap();
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));

function describe(phase,error) {
  const name=error.name && error.name!=="Error" ? error.name+" · " : "";
  return new Error(phase+" — "+name+error.message,{cause:error});
}

export async function connectBluetooth(disconnected,stage=()=>{},previous=null,initialize=()=>{}) {
  if (!navigator.bluetooth) throw new Error(bluetoothHelp);
  let pedal=previous;
  if (!pedal) {
    stage("Selecting pedal");
    try {
      pedal=await navigator.bluetooth.requestDevice({
        filters:[{namePrefix:"COMPUTE-"},{name:"COMPUTE"}],optionalServices:[service]
      });
    } catch (error) {throw describe("Selecting pedal",error);}
  }
  for (let attempt=0;;attempt++) {
    try {return await openEditor(pedal,disconnected,stage,initialize);}
    catch (error) {
      if (attempt || !error.retrySetup) throw error;
      stage("Reconnecting");
      await delay(350);
    }
  }
}

async function openEditor(pedal,disconnected,stage,initialize) {
  let phase;
  function show(label) {phase=label;stage(label);}
  let shared=connections.get(pedal);
  if (!shared) {shared={owner:null};connections.set(pedal,shared);}
  const owner={};
  shared.owner=owner;
  let io,serial=0,pending=null,closed=false,ready=false,chunk=14,modern=false,writing=null;
  let eventListener;
  const session=new AbortController();
  function whileConnected(operation,ms,reason) {
    return within(operation,ms,reason,session.signal);
  }
  function lost() {
    if (closed) return;
    closed=true;
    session.abort(new Error(message));
    io?.removeEventListener("characteristicvaluechanged",receive);
    eventListener=null;
    pedal.removeEventListener("gattserverdisconnected",onDisconnect);
    if (ready) disconnected(pedal);
  }
  function onDisconnect() {
    if (!pedal.gatt.connected && shared.owner===owner) lost();
  }
  function disconnect() {
    lost();
    if (shared.owner!==owner) return;
    shared.owner=null;
    pedal.gatt.disconnect();
  }
  function receive({target:{value}}) {
    if (value.byteLength===17 && value.getUint32(0,true)===0 &&
        value.getUint8(4)===0 && value.getUint8(5)===11) {
      const event=decodeEditorEvent(new Uint8Array(value.buffer,value.byteOffset+6,11));
      if (event) eventListener?.(event);
      return;
    }
    if (!pending || value.byteLength<=6 || value.getUint32(0,true)!==serial) return;
    const offset=value.getUint8(4), total=value.getUint8(5), end=offset+value.byteLength-6;
    if (!offset) pending.received=0;
    if (!total || total>140 || end>total || offset!==pending.received ||
        (offset && total!==pending.total)) return;
    pending.total=total;
    pending.bytes.set(new Uint8Array(value.buffer,value.byteOffset+6,value.byteLength-6),offset);
    pending.received=end;
    if (end===total) pending.resolve(pending.bytes.slice(0,total));
  }
  function checkConnection() {
    if (closed || shared.owner!==owner || !pedal.gatt.connected) throw new Error(message);
  }
  async function request(body,timeout,readOnly=false) {
    checkConnection();
    if (pending) throw new Error("Bluetooth editor busy");
    if (body.length>80) throw new Error("Editor request exceeds Bluetooth limit");
    if (++serial>0xffffffff) {disconnect();throw new Error(message);}
    const response=new Promise(resolve=>{
      pending={resolve,bytes:new Uint8Array(140),received:0};
    });
    try {
      for (let attempt=0;;++attempt) {
        for (let pos=0;pos<body.length;pos+=chunk) {
          const fragment=new Uint8Array(6+Math.min(chunk,body.length-pos));
          new DataView(fragment.buffer).setUint32(0,serial,true);
          fragment[4]=pos;fragment[5]=body.length;
          fragment.set(body.subarray(pos,pos+chunk),6);
          // A JS deadline cannot cancel an outstanding platform GATT operation.
          if (writing) await whileConnected(writing,1500,"Bluetooth is still finishing the previous write");
          checkConnection();
          writing=io.writeValueWithResponse(fragment).finally(()=>{writing=null;});
          await whileConnected(writing,5000,"Bluetooth write timed out");
        }
        try {return await whileConnected(response,timeout,"Bluetooth reply timed out");}
        catch(error) {if (attempt || !ready || !readOnly || closed || !(error instanceof BluetoothTimeout)) throw error;}
      }
    } catch(error) {
      if (!pedal.gatt.connected) {
        lost();
        if (error.message!==message) throw new Error(message,{cause:error});
      }
      throw error;
    }
    finally {pending=null;}
  }
  try {
    show("Connecting");
    pedal.addEventListener("gattserverdisconnected",onDisconnect);
    const connecting=pedal.gatt.connect().then(server=>{
      // If the platform completes a timed-out connect late, leave a newer
      // session alone and close only a connection nobody owns.
      if (!shared.owner && server.connected) server.disconnect();
      return server;
    });
    const server=await whileConnected(connecting,20000,"Bluetooth connection timed out");
    show("Discovering services");
    const gatt=await whileConnected(server.getPrimaryService(service),10000,"Editor service discovery timed out");
    show("Discovering characteristic");
    io=await whileConnected(gatt.getCharacteristic(characteristic),10000,"Editor characteristic discovery timed out");
    const readable=!!io.properties?.read;
    function parseStatus(v) {
      if (v.byteLength!==6 || v.getUint8(0)!==2 || v.getUint8(1)>2) throw new Error("Invalid editor link status");
      const decision=v.getUint8(1);
      if (decision===2) throw new Error("Editor access denied on pedal");
      return {decision,serial:v.getUint32(2,true)};
    }
    async function readStatus() {
      const v=new DataView((await request(Uint8Array.of(1),2000)).buffer);
      if (v.byteLength===1) return null; // original m9-ble-editor-01
      return parseStatus(v);
    }
    // A protected read lets Windows complete pairing before it writes the CCCD.
    if (readable) {
      show("Pairing and reading editor status");
      const v=await whileConnected(io.readValue(),30000,"Encrypted status read timed out");
      serial=parseStatus(v).serial;
    }
    show("Subscribing to notifications");
    io.addEventListener("characteristicvaluechanged",receive);
    await whileConnected(io.startNotifications(),30000,"Notification subscription timed out");
    show("Identifying pedal");
    const identity=await request(Uint8Array.of(0),2000);
    const id=identityFromText(new TextDecoder().decode(identity.subarray(2)));
    if (identity[0] || !id || !["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(id.text)) throw new Error("Unexpected COMPUTE editor identity");
    chunk=Math.max(14,Math.min(80,identity[1]-6));
    show("Checking editor access");
    let status=await readStatus();
    modern=!!status;
    if (modern) {
      if (!status.decision) show("Confirm on pedal");
      const until=Date.now()+90000;
      while (!status.decision && Date.now()<until) {
        await new Promise(resolve=>setTimeout(resolve,300));
        if (closed) throw new Error(message);
        status=await readStatus();
      }
      if (status.decision!==1) throw new Error("Confirmation timed out");
    }
    show("Synchronizing");
    const link={
      get lost(){return closed;},close(){}, // Per-command lease, owned by this connection.
      // Fit the logical WRITE into full ATT payloads when that avoids an extra fragment.
      get uploadChunk() {return Math.max(chunk,Math.floor(80/chunk)*chunk)-7;},
      async exchange(header,data,timeout) {
        if (!allowed.has(header[0]) && !(link.wirelessLibrary && library.has(header[0]))) throw new Error("This operation requires USB.");
        const compact=modern && header[0]===38 && (header[6]&128);
        const gesture=modern && header[0]===42 && header[5]!==1; // preset loads may access Flash
        const reply=await request(Uint8Array.from([...header,...data]),compact || gesture ? 900 : timeout,
          reads.has(header[0]) || (header[0]===59 && header[5]===1 && !header[6]));
        if (!compact && (reply.length<8 || !header.every((b,i)=>reply[i]===b)))
          throw new Error("Invalid Bluetooth editor reply");
        const result=compact ? reply : reply.subarray(7);
        if (modern && result[0]===18) {
          if (ready) disconnect();
          throw new Error("Editor access revoked — Reconnect");
        }
        return result;
      }
    };
    const connection={pedal,device:{id,name:pedal.name,transport:"Bluetooth",inputId:pedal.id,outputId:pedal.id},link,disconnect,
      watchEvents(listener) {
        eventListener=listener;
        return ()=>{if (eventListener===listener) eventListener=null;};
      }};
    await initialize(connection);
    checkConnection();
    ready=true;
    return connection;
  } catch(error) {
    disconnect();
    const failure=describe(phase,error);
    failure.retrySetup=error.name==="NetworkError" || error.message===message || error instanceof BluetoothTimeout;
    throw failure;
  }
}
