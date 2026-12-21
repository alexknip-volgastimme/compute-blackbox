// SPDX-License-Identifier: GPL-3.0-only
// node tools/catalog-module.mjs web/modules/release/My.llfx category [variant [catalog-name]]
import {readFile,writeFile,rename} from "node:fs/promises";
import {relative,resolve,sep} from "node:path";
import {fileURLToPath} from "node:url";
import {createHash} from "node:crypto";
import {checkModule,panelButton,moduleMemory} from "../web/module-library.js";
const [path,category,variant,catalogName]=process.argv.slice(2);
if (!path || !category) throw new Error("Supply an LLFX file under web/modules and a category.");
const root=fileURLToPath(new URL("../web/modules/",import.meta.url));
const file=relative(root,resolve(path)).split(sep).join("/");
if (!/^[\w./-]+\.llfx$/i.test(file) || file.includes("..")) throw new Error("Invalid catalog path");
const bytes=await readFile(path);
const {id,version}=checkModule(bytes);
const [name,tag]=bytes.toString("ascii",40,60).split("\0");
const sha256=createHash("sha256").update(bytes).digest("hex");
const dest=resolve(root,"catalog.json");
const catalog=JSON.parse(await readFile(dest,"utf8"));
const row={id,version,name:(catalogName || name).toUpperCase(),category,panelButton:panelButton(tag),file,sha256,...moduleMemory(bytes)};
if (variant) row.variant=variant;
if (catalog.modules.some(m=>m.id===id && m.version>version))
  throw new Error("A newer version of this module is already published.");
catalog.modules=catalog.modules.filter(m=>m.id!==id);
catalog.modules.push(row);
catalog.modules.sort((a,b)=>a.category.localeCompare(b.category) || a.name.localeCompare(b.name) || b.version-a.version);
const tmp=dest+"."+process.pid;
await writeFile(tmp,JSON.stringify(catalog,null,2)+"\n");
await rename(tmp,dest);
