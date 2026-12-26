#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read-only inventory, no interface to a device. Optionally inventory a local NOR image."""

import argparse
import csv
import struct
from binascii import crc_hqx
from pathlib import Path

HERE = Path(__file__).resolve().parent
RESTRICTED = {0xDF, 0xE6, 0xEE, 0xEF}
PAGES = [
    *range(0xBF, 0xC7),
    *range(0x48, 0x90),
    *range(0xC7, 0xDF),
    *range(0xE7, 0xEE),
    *range(0xF6, 0xFB),
    0xE5,
    *range(0xF0, 0xF6),
    0xFB,
    0xFC,
    0xA4,
    *range(0xA6, 0xBA),
]
assert len(set(PAGES)) == len(PAGES) == 146
assert not set(PAGES) & RESTRICTED


def stock(i, modern):
    if i < (6 if modern else 4):
        return "SPL / isd_config"
    if i < (0x9F if modern else 0xA5):
        return "JLFS V23" if modern else "JLFS V20"
    if i < 0xBE:
        return "VM"
    if i == 0xBE:
        return "BTIF"
    if i < 0xE7:
        return f"AMP {(i - 0xBF) // 2 + 1}, половина {(i - 0xBF) % 2 + 1}"
    if i < 0xFB:
        return f"CAB {i - 0xE7 + 1}"
    if i < 0xFD:
        return "начало банка 80 patch" if i == 0xFB else "конец банка, PATCHEND, хвост"
    return ("настройки", "служебный резерв", "key_mac")[i - 0xFD]


def owner(i, modern):
    # Active owner, runtime access, OTA, recovery path, reason for isolation.
    if i < (6 if modern else 4):
        return "SPL + config", "ROM / SPL R", "загрузка", "смена профиля / ROM", "корень загрузки"
    if i < 0x48:
        return "JLFS приложения", "SPL / XIP R", "loader RW", "приложение / ROM", "включает JLFS, cfg и слот"
    if i in PAGES:
        j = PAGES.index(i)
        return (
            ("каталог AB" if j < 2 else "данные LIB5") + f" #{j}",
            "store RW",
            "сохранить",
            "архив / восстановление",
            "только store, −256 Б, проверка RF в VM и E7/E8",
        )
    if i < 0x9A:
        return (
            f"LLP {1 + (i - 0x90) // 2}{'AB'[i % 2]}",
            "пресеты RW",
            "сохранить",
            "архив",
            "снимки 8 позиций",
        )
    if i == 0x9A:
        return "настройки", "prefs RW", "сохранить", "архив", "настройки пользователя"
    if i < 0xA1:
        return "расширение LLP", "пресеты RW", "сохранить", "архив", "5 групп + резерв"
    if i < 0xA3:
        return "рабочий LLP", "журнал RW", "сохранить", "архив", "две копии"
    if i in (0xA3, 0xA5) or 0xBA <= i <= 0xBD:
        return (
            "VM / RF",
            "R по профилю",
            "сохранить",
            "staging BA–BC / RF BD" if i >= 0xBA else "проверка VM",
            "калибровка, копия или резерв сервиса",
        )
    if i == 0xBE:
        return "BTIF", "радио R", "сохранить", "проверка устройства", "привязка BTIF"
    if i in RESTRICTED:
        return (
            "исключён",
            "нет записи",
            "сохранить",
            "заводской банк RW",
            "нет допуска LIB5, ROM/SPL и варианты RF не исчерпаны",
        )
    if 0xE0 <= i <= 0xE4:
        return (
            "OTA" + (" + план" if i == 0xE3 else " + запись SPL" if i == 0xE4 else ""),
            "загрузчик RW",
            "staging",
            "сервис / Resume",
            "E3D00, E4E00, E4F00 по маршруту",
        )
    assert 0xFD <= i <= 0xFF
    return (
        ("настройки", "резерв", "key_mac")[i - 0xFD],
        "системное R",
        "сохранить",
        "проверка устройства",
        "заводские данные / неизвестное назначение",
    )


def rows(modern, raw=None):
    for i in range(256):
        a = i * 4096
        use, rw, ota, restore, reason = owner(i, modern)
        feature = "пул" if i in PAGES else "только миграция" if 0x90 <= i < 0xA1 and i != 0x9A else "нет"
        evidence = (
            "не допущен"
            if i in RESTRICTED
            else "резерв / зависит от образца"
            if i in (0xA3, 0xA5, 0xBA, 0xBB, 0xBC, 0xFE)
            else "подтверждено картой"
        )
        row = [
            f"{a:05X}",
            f"{a + 4095:05X}",
            use,
            evidence,
            rw,
            ota,
            restore,
            stock(i, modern),
            ("SPL −256 как допущение / ROM не исчерпан" if modern else "SPL −256 / ROM не исчерпан")
            if i
            else "ROM",
            feature,
            reason,
        ]
        if raw is not None:
            data = raw[a : a + 4096]
            page = data[3840:3920]
            row.extend(
                [
                    4096 - data.count(255),
                    256 - data[3840:].count(255),
                    int(struct.unpack_from("<H", page, 6)[0] == 0x5441),
                    crc_hqx(page[2:80], 0) == int.from_bytes(page[:2], "little"),
                ]
            )
        yield row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=HERE)
    for name in ("Legacy", "Modern"):
        parser.add_argument("--" + name.lower(), type=Path)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    for name, path in (("Legacy", args.legacy), ("Modern", args.modern)):
        data = path.read_bytes() if path else None
        if data is not None and len(data) != 1 << 20:
            parser.error("Expected a raw 1 MiB image")
        header = [
            "Начало",
            "Конец вкл.",
            "Владелец",
            "Основание",
            "Чтение и запись",
            "OTA",
            "Восстановление",
            "Сток",
            "Загрузка",
            "В пул",
            "Причина ограничения",
        ]
        if path:
            header += ["байт не FF", "в хвосте", "5441 при +6", "CRC16-0 по байтам 2…79"]
        with (args.out / ("nor-" + name + ".csv")).open("w", encoding="utf-8-sig", newline="") as fp:
            writer = csv.writer(fp, lineterminator="\n")
            writer.writerow(header)
            writer.writerows(rows(name == "Modern", data))


if __name__ == "__main__":
    main()
