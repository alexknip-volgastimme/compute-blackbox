// SPDX-License-Identifier: GPL-3.0-only
// COMPUTE Editor GATT. The value carries raw editor bodies, outside MIDI.
import {identityFromText} from "./pxota.js?v=unified-3";
import {decodeEditorEvent} from "./editor-events.js?v=events-1";

const service="77cc0001-b177-4cb0-9e45-e681bd6a9c01";
const characteristic="77cc0002-b177-4cb0-9e45-e681bd6a9c01";
export const bluetoothHelp="Web Bluetooth requires HTTPS. Try Chrome on Android or Chrome / Edge on Windows or macOS. iPhone and iPad: Bluefy or Safari with beacio are experimental.";
const message="Disconnected — Reconnect";
const library=new Set([1,2,4,6,7,11,14,60]);
const allowed=new Set([5,9,12,35,36,37,38,39,40,41,42,50,59,66]);
const reads=new Set([5,9,12,35,36,37,39,40,41,66]);

class BluetoothTimeout extends Error {}
class DiscoveryDisconnected extends Error {}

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

// A JS timeout cannot cancel native GATT. Only a read-only discovery
// result can be abandoned, and only after a confirmed disconnect.
const connections=new Map();
let number=0;

const detail=error=>error?.message ?? String(error);
function describe(phase,error) {
  const name=error?.name && error.name!=="Error" ? error.name+" · " : "";
  return new Error(phase+" — "+name+detail(error),{cause:error});
}

export async function connectBluetooth(disconnected,stage=()=>{},previous=null,initialize=()=>{},record=()=>{}) {
  const attempt=++number, start=performance.now();
  const log=line=>record("#"+attempt+" +"+Math.round(performance.now()-start)+" ms · "+line);
  let phase, since;
  function show(label) {
    if (phase) log(phase+" · "+Math.round(performance.now()-since)+" ms");
    phase=label;
    since=performance.now();
    if (label) {log(label);stage(label);}
  }
  log(new Date().toISOString()+" · Editor 0.7.15-ble · "+(navigator.userAgentData?.platform || navigator.platform)+" · "+navigator.userAgent);
  let pedal=previous;
  try {
    show(previous ? "Reconnecting to selected pedal" : "Selecting pedal");
    if (!navigator.bluetooth?.requestDevice) throw new Error(bluetoothHelp);
    if (!pedal) pedal=await navigator.bluetooth.requestDevice({
      filters:[{namePrefix:"COMPUTE-"},{name:"COMPUTE"}],optionalServices:[service]
    });
    const key=pedal.id || pedal;
    const prior=connections.get(key);
    if (prior) {
      show("Finishing previous Bluetooth session");
      await within(prior,5000,"Previous GATT operation or disconnect still pending. Wait or reload the editor.",new AbortController().signal);
    }
    let result;
    try {
      result=await openEditor(pedal,key,disconnected,show,initialize,log);
    } catch (error) {
      // Windows sometimes drops the first reconnect during discovery.
      // No protected read, notification registration or command has run.
      if (!previous || !(error instanceof DiscoveryDisconnected) || connections.has(key)) throw error;
      log("Discovery disconnected · retrying selected pedal once");
      result=await openEditor(pedal,key,disconnected,show,initialize,log);
    }
    show(null);
    log("Connected");
    return result;
  } catch (error) {
    const failure=describe(phase,error);
    log(failure.message+" · "+Math.round(performance.now()-since)+" ms");
    throw failure;
  }
}

async function openEditor(pedal,key,disconnected,show,initialize,log) {
  let io,serial=0,pending=null,closed=false,ready=false,chunk=14,modern=false,writing=null;
  let eventListener,active,release,connected=false,ended=false;
  const session=new AbortController();
  if (connections.has(key)) throw new Error("Bluetooth editor busy");
  const lease=new Promise(resolve=>{release=resolve;});
  connections.set(key,lease);
  let discovery=null;
  function whileConnected(operation,ms,reason) {
    return within(operation,ms,reason,session.signal);
  }
  function finish() {
    if (!closed || connections.get(key)!==lease || (connected && !ended)) return;
    if (active) {
      if (active!==discovery || !ended || pedal.gatt.connected) return;
      log("Ignoring late discovery result on disconnected link");
    }
    pedal.removeEventListener("gattserverdisconnected",onDisconnect);
    connections.delete(key);
    release();
  }
  function track(operation) {
    active=operation;
    const settled=()=>{active=null;finish();};
    operation.then(settled,error=>{
      try {log("GATT · "+(error?.name || "Error")+" · "+detail(error));}
      finally {settled();}
    });
    return operation;
  }
  function lost(reason) {
    if (closed) return;
    closed=true;
    log("Disconnect · "+reason);
    session.abort(new Error(message));
    io?.removeEventListener("characteristicvaluechanged",receive);
    eventListener=null;
    if (ready) disconnected(pedal);
    finish();
  }
  function onDisconnect() {
    ended=true;
    log("gattserverdisconnected · platform supplied no reason");
    if (!closed) lost("remote or OS");
    else finish();
  }
  function disconnect(reason="requested by editor") {
    if (closed) return;
    lost(reason);
    if (pedal.gatt.connected) pedal.gatt.disconnect();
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
    if (closed || !pedal.gatt.connected) throw new Error(message);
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
          const write=io.writeValueWithResponse || io.writeValue;
          if (!write) throw new Error("Bluetooth writes with response are unavailable");
          writing=track(write.call(io,fragment)).finally(()=>{writing=null;});
          await whileConnected(writing,5000,"Bluetooth write timed out");
        }
        try {return await whileConnected(response,timeout,"Bluetooth reply timed out");}
        catch(error) {
          if (attempt || !readOnly || closed || !(error instanceof BluetoothTimeout)) throw error;
          log("Reply timeout · replay op "+body[0]+" serial "+serial+" on same connection");
        }
      }
    } catch(error) {
      if (!pedal.gatt.connected) {
        lost("GATT disconnected during request");
        if (detail(error)!==message) throw new Error(message,{cause:error});
      }
      throw error;
    }
    finally {pending=null;}
  }
  try {
    show("Connecting");
    pedal.addEventListener("gattserverdisconnected",onDisconnect);
    const connecting=track(pedal.gatt.connect().then(server=>{
      connected=true;
      if (closed && server.connected) {
        // An earlier disconnect may have aborted the pending connect.
        // This late connection needs its own disconnect event.
        ended=false;
        server.disconnect();
      }
      return server;
    }));
    const server=await whileConnected(connecting,20000,"Bluetooth connection timed out");
    async function discover(operation,reason) {
      for (let retry=0;;retry++) {
        if (ended && !pedal.gatt.connected) throw new DiscoveryDisconnected(message);
        checkConnection();
        try {
          discovery=track(operation());
          return await whileConnected(discovery,10000,reason);
        }
        catch(error) {
          if (ended && !pedal.gatt.connected && error===session.signal.reason)
            throw new DiscoveryDisconnected(message,{cause:error});
          if (retry || error?.name!=="NetworkError" || !pedal.gatt.connected ||
              /auth|pair|bond|deni|reject|cancel|permission|refus/i.test(detail(error))) throw error;
          log("Retry discovery on same connection");
        }
      }
    }
    show("Discovering services");
    const gatt=await discover(()=>server.getPrimaryService(service),"Editor service discovery timed out");
    show("Discovering characteristic");
    io=await discover(()=>gatt.getCharacteristic(characteristic),"Editor characteristic discovery timed out");
    const readable=io.properties?.read ?? typeof io.readValue==="function";
    function parseStatus(v) {
      if (v.byteLength!==6 || v.getUint8(0)!==2 || v.getUint8(1)>2) throw new Error("Invalid editor link status");
      const decision=v.getUint8(1);
      if (decision===2) throw new Error("Editor access denied on pedal");
      return {decision,serial:v.getUint32(2,true)};
    }
    async function readStatus() {
      const v=new DataView((await request(Uint8Array.of(1),2000,true)).buffer);
      if (v.byteLength===1) return null; // original m9-ble-editor-01
      return parseStatus(v);
    }
    // A protected read lets Windows complete pairing before it writes the CCCD.
    if (readable) {
      show("Pairing and reading editor status");
      log("Protected read · readValue");
      checkConnection();
      const v=await whileConnected(track(io.readValue()),30000,"Encrypted status read timed out");
      serial=parseStatus(v).serial;
    } else log("Protected read unavailable · legacy link");
    checkConnection();
    show("Subscribing to notifications");
    io.addEventListener("characteristicvaluechanged",receive);
    await whileConnected(track(io.startNotifications()),30000,"Notification subscription timed out");
    show("Identifying pedal");
    const identity=await request(Uint8Array.of(0),2000,true);
    const id=identityFromText(new TextDecoder().decode(identity.subarray(2)));
    if (identity[0] || !id || !["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(id.text)) throw new Error("Unexpected COMPUTE editor identity");
    chunk=Math.max(14,Math.min(80,identity[1]-6));
    log("Identity · "+id.text);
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
    log("Authorization · "+(modern ? "allowed" : "legacy status"));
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
          if (ready) disconnect("editor access revoked");
          throw new Error("Editor access revoked — Reconnect");
        }
        return result;
      }
    };
    const connection={pedal,log,device:{id,name:pedal.name,transport:"Bluetooth",inputId:pedal.id,outputId:pedal.id},link,disconnect,
      watchEvents(listener) {
        eventListener=listener;
        return ()=>{if (eventListener===listener) eventListener=null;};
      }};
    await initialize(connection);
    checkConnection();
    ready=true;
    return connection;
  } catch(error) {
    disconnect("setup failed · "+detail(error));
    throw error;
  }
}
