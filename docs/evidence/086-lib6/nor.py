# SPDX-License-Identifier: GPL-3.0-only
"""Retain the stock annotations of the first-stage survey by physical sector."""

import csv
from pathlib import Path

here = Path(__file__).resolve().parent
pages = [
    191,
    192,
    *range(84, 154),
    *range(155, 161),
    164,
    *range(166, 186),
    *range(193, 223),
    229,
    *range(231, 238),
    *range(240, 253),
]
assert len(pages) == len(set(pages)) == 150
for profile, start in (("Legacy", 4), ("Modern", 6)):
    name = "nor-" + profile + ".csv"
    with (here.parent / "085-lib6" / name).open(encoding="utf-8-sig") as src:
        head, *rows = csv.reader(src)
    assert len(rows) == 256
    for s, row in enumerate(rows):
        assert int(row[0], 16) == 4096 * s
        old = row[2]
        row[6] = "только чтение при переходе"
        if start <= s < 84:
            row[2:7] = ["Приложение", "JLFS", "XIP", "штатная OTA", "RAM-сервис"]
            row[9:] = ["нет", "граница 0x54000, служебные 2240 Б включены"]
        elif s in pages:
            i = pages.index(s)
            row[2:7] = [
                ("Каталог " if i < 2 else "Пул ") + str(i),
                "LIB6",
                "COW",
                "сохранить",
                "RAM-сервис",
            ]
            row[9:] = ["данные" if i >= 2 else "метаданные", "последние 256 Б FF"]
            if 0xA3 <= s < 0xBE or s in (231, 232):
                row[10] += ", запрет сигнатуры RF"
        elif s in (161, 162):
            row[2:7] = [
                "Журнал и рабочий пресет",
                "LIB6",
                "A/B",
                "сохранить",
                "RAM-сервис",
            ]
            row[10] = "последние 256 Б FF"
        elif 224 <= s <= 228:
            row[6] = "временный RAM-сервис, привязка и перезапуск"
        row.append(old)
    with (here / name).open("w", newline="", encoding="utf-8-sig") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow([*head, "До миграции"])
        writer.writerows(rows)
