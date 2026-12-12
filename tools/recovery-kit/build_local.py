# SPDX-License-Identifier: GPL-3.0-only
"""Run after tools/build-recovery.sh, from repository root with esbuild on PATH."""
import base64
import hashlib
import json
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

root=Path("build/web-recovery")
kit=root/"kit"
kit.mkdir(exist_ok=True)
web=Path("web")


def encoded(path):
    return base64.b64encode(path.read_bytes()).decode()


def installer():
    js=subprocess.check_output(["esbuild","web/installer.js","--bundle","--format=iife","--define:import.meta.url=location.href","--minify"], text=True)
    files={"./recovery/"+name+".ufw":encoded(root/(name+".ufw")) for name in ("CAPTURE","RESTORE")}
    if "--unified" in sys.argv:
        files["./recovery/UNIFIED.fwsc"]=encoded(root/"UNIFIED.fwsc")
    script='''const files='''+json.dumps(files)+''';
    window.fetch=async url=>{
      if(!Object.hasOwn(files,url)) throw Error("Offline recovery only");
      return new Response(Uint8Array.from(atob(files[url]),c=>c.charCodeAt(0)));
    };
    '''
    css=(web/"compute.css").read_text()+(web/"installer.css").read_text()
    css=css.replace("./fonts/VT323-Regular.ttf","data:font/ttf;base64,"+encoded(web/"fonts/VT323-Regular.ttf"))
    css=css.replace("./fonts/Silkscreen-Regular.ttf","data:font/ttf;base64,"+encoded(web/"fonts/Silkscreen-Regular.ttf"))
    html=(web/"index.html").read_text()
    html=re.sub('<link rel="stylesheet".*?>','',html)
    html=html.replace('</head>','<meta http-equiv="Content-Security-Policy" content="default-src \'none\'; script-src \'unsafe-inline\'; style-src \'unsafe-inline\'; font-src data:"><style>'+css+'''
    #installCard,section[aria-labelledby="storage-title"],nav,footer,.wrap>p,.wrap>aside.release-warning {display:none!important}
    summary{cursor:pointer} .msg{overflow-wrap:anywhere}
    </style></head>''')
    html=html.replace('<section class="card" aria-label="Device recovery">\n    <details>', '<section class="card" aria-label="Device recovery"><details open>')
    html=re.sub('<a href="https://github.com/[^"]+/docs/RECOVERY.md".*?</a>','See START.txt in the Windows kit.',html)
    html=html.replace('COMPUTE — Modular Firmware for Black Box','COMPUTE • Offline Recovery')
    html=re.sub('<script type="module".*?</script>',lambda _: '<script>'+script+js+'</script>',html)
    if "--unified" in sys.argv:
        html=html.replace("See START.txt in the Windows kit.","Keep your original backup for rollback.")
    else:
        html=html.replace('id="device-migrate"', 'id="device-migrate" hidden')
    (kit/"Recovery.html").write_text(html,encoding="utf-8")
    for path in ["LICENSE","NOTICE.md","web/fonts/OFL.txt","web/fonts/Silkscreen-OFL.txt","docs/RECOVERY.md"]:
        shutil.copy(path,kit)
    shutil.copy(Path(__file__).with_name("START.txt"),kit)


def windows(python,wheel):
    dst=kit/"Emergency"
    dst.mkdir(exist_ok=True)
    assert hashlib.sha256(python.read_bytes()).hexdigest()=="4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3"
    assert hashlib.sha256(wheel.read_bytes()).hexdigest()=="b7dcc1f324a895af6aac708bc5513a17373f97349cc2ab8a277519c788bd18ca"
    with zipfile.ZipFile(python) as runtime:
        runtime.extractall(dst)
    with zipfile.ZipFile(wheel) as package:
        for path in package.namelist():
            if path.endswith(("libusb-1.0.dll","COPYING.LESSER","COPYING")):
                (dst/Path(path).name).write_bytes(package.read(path))
    for f in ["device_recovery.py","recovery_usb.py","pxpkg.py","recovery-kit/rom_test.py","recovery-kit/open_web.py"]:
        shutil.copy(Path("tools")/f,dst)
    (kit/"0-OPEN-WEB.cmd").write_text('@echo off\ncd /d "%~dp0Emergency" || exit /b 1\npython.exe -X utf8 open_web.py\npause\n',encoding="ascii",newline="\r\n")
    for name,mode in [("1-ROM-READ","read"),("2-ROM-TEST","test")]:
        (kit/(name+".cmd")).write_text('''@echo off
chcp 65001 >nul
cd /d "%~dp0Emergency" || exit /b 1
if not exist wl82loader.bin (
  echo Downloading pinned RAM loader from upstream...
  curl.exe --fail --location --proto "=https" --proto-redir "=https" --max-time 60 -o loader.part https://raw.githubusercontent.com/kagaimiq/jl-uboot-tool/c32b28e7a04f873f526ba929cb1bae9f05442fe9/data/loaderblobs/usb/wl82loader.bin || goto failed
  move /Y loader.part wl82loader.bin >nul
)
python.exe -X utf8 rom_test.py '''+mode+''' || goto failed
pause
exit /b 0
:failed
echo STOP. See START.txt. Keep your backups.
pause
exit /b 1
''',encoding="ascii",newline="\r\n")


def editor():
    # Keep the test build independent of GitHub Pages and the public catalog.
    js=subprocess.check_output(["esbuild","web/editor-page.js","--bundle","--format=iife",
                                "--define:import.meta.url=location.href","--minify"], text=True)
    css=(web/"compute.css").read_text()+(web/"editor.css").read_text()+(web/"copilot.css").read_text()
    css=re.sub(r'@import [^;]*;',lambda _: '@layer installer {'+(web/"installer.css").read_text()+'}',css)
    for font in (web/"fonts").iterdir():
        if font.suffix in (".woff2",".ttf"):
            css=css.replace("./fonts/"+font.name,"data:font/"+font.suffix[1:]+";base64,"+encoded(font))
    files={p.relative_to(web).as_posix():encoded(p) for p in (web/"modules").rglob("*")
           if p.suffix in (".llfx",".llir") or p.name=="catalog.json"}
    script="const modules="+json.dumps(files)+""";
    window.fetch=async url=>{
      const key=decodeURIComponent(new URL(url,location.href).pathname).split("/modules/").pop();
      const file=modules["modules/"+key];
      if (!file) throw Error("External services unavailable in the offline test kit");
      return new Response(Uint8Array.from(atob(file),c=>c.charCodeAt(0)));
    };
    """
    html=re.sub('<link rel="stylesheet".*?>','',(web/"editor.html").read_text())
    html=html.replace('src="tone3000.svg"','src="data:image/svg+xml;base64,'+encoded(web/"tone3000.svg")+'"')
    html=html.replace('</head>','<style>'+css+'</style></head>')
    html=re.sub('<script type="module".*?</script>',lambda _: '<script>'+script+js+'</script>',html)
    (kit/"Editor.html").write_text(html,encoding="utf-8")
    shutil.copy(web/"fonts/Iosevka-OFL.txt",kit)


installer()
if "--unified" in sys.argv:
    editor()
if len(sys.argv)==3:
    windows(*map(Path,sys.argv[1:]))
