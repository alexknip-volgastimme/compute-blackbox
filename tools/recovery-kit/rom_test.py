# SPDX-License-Identifier: GPL-3.0-only
"""Windows bench only. No generic write option in the test launcher."""
import os
import sys
import ctypes
from binascii import crc32
from pathlib import Path
import device_recovery as r
from recovery_usb import Libusb, Uboot, attach, wait_for_pedal, LOADER_SHA256, LOADER_SIZE

HERE = Path(__file__).resolve().parent
PREFS = 0x9A000
copies = HERE.parent / "Private backups"


def test_plan(original, live):
    operation = r.plan(live, backup=original)
    r.check(operation.sectors == (PREFS,) and operation.target == original,
            "Expected exactly one settings sector. No write allowed.")
    # prefs_save_config upgrades legacy markers to the tagged form with A4=440.
    old = int.from_bytes(original[PREFS:PREFS+4], "little")
    logos = {0xffffffff:1, 0x46464f4c:0, 0x4c495601:3, 0x4c495600:2}
    if old in logos:
        old = 0x43540000 | ((440-415)<<2) | logos[old]
    r.check(old & 0xfffe0000 == 0x43540000 and
            live[PREFS:PREFS+4] == (old ^ 1).to_bytes(4, "little"),
            "Expected only a Startup Logo toggle.")
    # prefs_rewrite compacts the Bluetooth journal to its last valid entry.
    tail = original[PREFS+4:PREFS+4096]
    last = b""
    for off in range(0, 4096-4-256-39, 40):
        entry = tail[off:off+40]
        if entry == b"\xff"*40:
            break
        r.check(entry[:4] == b"BET9" and crc32(entry[:36]) == int.from_bytes(entry[36:], "little"),
                "Unrecognized Bluetooth record.")
        last = entry
    r.check(live[PREFS+4:PREFS+4096] == last.ljust(4092,b"\xff"),
            "Unexpected change to Bluetooth settings.")
    return operation


def baseline():
    name, sha = (copies / "baseline.txt").read_text("ascii").splitlines()
    original, saved_id = r.unpack((copies / Path(name).name).read_bytes())
    r.check(r.digest(original).hex()==sha, "Baseline mismatch")
    return name, original, saved_id


def confirmed():
    name, original, saved_id = baseline()
    check = copies / "confirmed.txt"
    r.check(check.is_file(), "Repeat 1-ROM-READ first.")
    second = Path(check.read_text("ascii")).name
    r.check(name!=second and r.unpack((copies / second).read_bytes())==(original,saved_id),
            "Need two matching backups from separate ROM sessions.")
    return original, saved_id


def main():
    mode, = sys.argv[1:]
    r.check(mode in ("read", "test"), "Select read or test")
    os.environ["LIBUSB_PATH"] = str(HERE / "libusb-1.0.dll")
    loader = (HERE / "wl82loader.bin").read_bytes()
    r.check(len(loader)==LOADER_SIZE and r.digest(loader).hex()==LOADER_SHA256, "Unexpected RAM loader")
    record = copies / "baseline.txt"
    if mode == "test":
        original, saved_id = confirmed()
    else:
        (copies / "confirmed.txt").unlink(missing_ok=True)
    print("Откройте Recovery.html → Connect → Emergency USB ROM only → Enter USB ROM recovery.", flush=True)
    bus = Libusb()
    msc = wait_for_pedal(bus, print)
    try:
        dev = Uboot(msc)
        chip = attach(dev, loader, print)
        print("Два прохода чтения 1 МиБ…", flush=True)
        live = r.capture(dev, chip)
        path = r.save_verified(copies, live, chip.flash_id)
        print("SHA-256:", r.digest(live).hex(), flush=True)
        if mode == "read":
            r.require_migration_backup(path,live,chip.flash_id)
            r.check("BlackBox_972".encode() in r.application(live)[0], "Requires COMPUTE 972")
            if not record.exists():
                with record.open("x", encoding="ascii") as out:
                    print(path.name, r.digest(live).hex(), sep="\n", file=out)
                print("Первая копия сохранена. Запись NOR не выполнялась.")
            else:
                _, original, saved_id = baseline()
                if saved_id == chip.flash_id and original == live:
                    (copies / "confirmed.txt").write_text(path.name, encoding="ascii")
                    print("Совпадает с первой копией. Проверка чтения пройдена.")
                else:
                    print("STOP. Есть различия с первой копией. Запись запрещена.")
            dev.run_app()
            return
        r.check(saved_id==chip.flash_id, "Different NOR")
        try:
            op = test_plan(original,live)
        except ValueError:
            if not r.active_update(live) and r.describe(live)[1]:
                dev.run_app()
            raise
        if ctypes.windll.user32.MessageBoxW(None,
            "Восстановить один сектор настроек 0x9A000 из первой копии?\n"
            "Включая настройки Bluetooth. Не отключайте питание.", "COMPUTE ROM test", 0x134)!=6:
            dev.run_app()
            print("Отменено.")
            return
        dev.keepalive()
        r.apply(dev,chip,op)
        print("Содержимое 1 МиБ совпадает с исходной копией.")
        dev.run_app()
    finally:
        msc.close()


if __name__=="__main__":
    try:
        main()
    except Exception as error:
        sys.exit(f"STOP: {error}")
