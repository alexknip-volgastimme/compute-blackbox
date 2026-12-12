# SPDX-License-Identifier: GPL-3.0-only
"""Build the separate SCSI-only Windows bench archive from an approved Python runtime."""
import ast
import hashlib
import sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

tools = Path(__file__).resolve().parents[1]
kit = tools/"recovery-kit"


def subset(name, skip):
    # Keep the shared checks, omit all restore/erase commands and the general CLI.
    source = (tools/name).read_text()
    module = ast.parse(source)
    for node in module.body:
        if isinstance(node, ast.ClassDef) and node.name == 'Uboot':
            node.body = [stmt for stmt in node.body if getattr(stmt,'name','') not in skip]
    module.body = [stmt for stmt in module.body if not isinstance(stmt,ast.If)
                   and getattr(stmt,'name','') not in skip]
    header = source[:source.index('"""')]
    return header + ast.unparse(module) + '\n'


def build(runtime, output):
    if hashlib.sha256(runtime.read_bytes()).hexdigest() != "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3":
        raise ValueError("Expected python-3.12.10-embed-amd64.zip")
    with ZipFile(output,'w',ZIP_DEFLATED) as z, ZipFile(runtime) as py:
        for name in py.namelist():
            z.writestr('Emergency/'+name,py.read(name))
        z.write(kit/'READ.txt','START.txt')
        z.write(tools.parent/'LICENSE','LICENSE')
        z.write(tools.parent/'NOTICE.md','NOTICE.md')
        for name in ('pxpkg.py','recovery_win.py','recovery-kit/rom_read.py'):
            z.write(tools/name,'Emergency/'+Path(name).name)
        z.writestr('Emergency/recovery_usb.py',subset('recovery_usb.py',
            {'flash_write','erase_sector','write_sector','Libusb','LibusbMsc'}))
        z.writestr('Emergency/device_recovery.py',subset('device_recovery.py',
            {'main','plan','Plan','apply','factory_image','factory_bank'}))
        z.writestr('1-ROM-READ.cmd','''@echo off
chcp 65001 >nul
cd /d "%~dp0Emergency" || exit /b 1
if not exist wl82loader.bin (
  echo Downloading RAM loader...
  "%SystemRoot%\\System32\\curl.exe" --fail --location --proto "=https" --proto-redir "=https" --max-time 60 -o loader.part https://raw.githubusercontent.com/kagaimiq/jl-uboot-tool/c32b28e7a04f873f526ba929cb1bae9f05442fe9/data/loaderblobs/usb/wl82loader.bin || goto failed
  move /Y loader.part wl82loader.bin >nul || goto failed
)
python.exe -X utf8 rom_read.py || goto failed
pause
exit /b 0
:failed
echo STOP. See START.txt. Keep your backups private.
pause
exit /b 1
'''.replace('\n','\r\n'))


if __name__ == "__main__":
    build(*map(Path,sys.argv[1:]))
