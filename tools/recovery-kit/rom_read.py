# SPDX-License-Identifier: GPL-3.0-only
"""First Windows hardware trial. NOR read only."""
import sys
import time
from pathlib import Path

import device_recovery as r
import recovery_usb as usb
from recovery_win import WindowsScsi

HERE = Path(__file__).resolve().parent


def main():
    loader = (HERE/"wl82loader.bin").read_bytes()
    r.check(len(loader)==usb.LOADER_SIZE and r.digest(loader).hex()==usb.LOADER_SHA256,
            "Invalid wl82loader.bin. Do not enter ROM.")
    bus = WindowsScsi()
    print("Windows SCSI DIRECT. Ожидаю 4C4A:8057. Теперь переведите педаль в USB ROM.", flush=True)
    end = time.monotonic()+120
    while True:
        disk = bus.open_pedal()
        if disk:
            break
        if time.monotonic() >= end:
            raise TimeoutError("No matching Windows disk. Check USB Mass Storage. Do not change drivers.")
        time.sleep(.1)
    try:
        dev = usb.Uboot(disk)
        chip = usb.attach(dev, loader, print)
        print("NOR 1 MiB, два чтения…",flush=True)
        raw = r.capture(dev, chip)
        folder = HERE.parent/"Private backups"
        path = r.save_verified(folder,raw,chip.flash_id)
        r.require_migration_backup(path,raw,chip.flash_id)
        r.check(b"BlackBox_972" in r.application(raw)[0], "Expected COMPUTE 972")
        dev.run_app()
        print("PASS. Обе копии и сохранённый файл совпадают. Проверьте запуск COMPUTE.")
    finally:
        disk.close()


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        sys.exit(f"STOP: {error}")
