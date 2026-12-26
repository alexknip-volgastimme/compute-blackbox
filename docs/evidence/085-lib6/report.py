#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Refresh the Markdown tables from checked-in data and render a self-contained HTML report."""

import csv
import html
import json
import re
import subprocess
from pathlib import Path
from urllib.parse import urljoin

here = Path(__file__).resolve().parent


def read(name):
    return (here / name).read_text(encoding="utf-8-sig")


def rows(name):
    return list(csv.DictReader(read(name + ".csv").splitlines()))


def num(v):
    if isinstance(v, int):
        return f"{v:,}".replace(",", " ")
    return str(v) if str(v) else "—"


def table(head, data):
    def row(values):
        return "| " + " | ".join(map(num, values)) + " |"

    return "\n".join(
        [row(head), row(["---"] + ["---:"] * (len(head) - 1)), *(row(cells) for cells in data)]
    )


md = read("README.md")


def inject(key, body):
    global md
    matches = rf"(<!-- BEGIN {key} -->).*?(<!-- END {key} -->)"
    md, n = re.subn(matches, lambda m: m[1] + "\n\n" + body + "\n\n" + m[2], md, flags=re.DOTALL)
    assert n == 1, key


mem = json.loads(read("memory.json"))
profiles = ["Legacy", "Modern"]
audio = rows("runs")
audioindex = {(s["stage"], s["case"]): s for s in audio}
extra = rows("additional")


def metric(label, field):
    return [label] + [mem[s + "-Legacy"][field] for s in "ABCD"]


def both(stage, field):
    return " / ".join(num(mem[stage + "-" + p][field]) for p in profiles)


def control(stage, profile, field):
    keys = ["q", "p", "pq", "qp", "read", "usb"] + (["f8"] if profile == "unified" else [])
    return [
        audioindex[stage, profile + "-" + case][field]
        for case in keys
        if (stage, profile + "-" + case) in audioindex
    ]


def result(stage, profile, case, field):
    return audioindex.get((stage, profile + "-" + case), {}).get(field, "—")


mrows = [["Build ID"] + ["`" + mem[s + "-Legacy"]["build"] + "`" for s in "ABCD"]]
for field, label in (("app", "Приложение L / M"), ("free", "Свободно Flash L / M")):
    mrows.append([label] + [both(s, field) for s in "ABCD"])
for field in mem["A-Legacy"]["sections"]:
    values = []
    for s in "ABCD":
        vals = [mem[s + "-" + p]["sections"][field] for p in profiles]
        values.append(" / ".join(map(num, vals)) if vals[0] != vals[1] else vals[0])
    mrows.append(["`" + field + "`", *values])
mrows.extend(
    [
        metric(label, field)
        for field, label in [
            ("ram_free", "Свободно RAM"),
            ("ble_free", "Свободно BLERAM"),
            ("noinit_free", "Свободно NOINIT"),
            ("banks", "Банки LLFX"),
        ]
    ]
)
for name, n in [
    ("Кеш восьми пресетов", 5908),
    ("Каталог без имён", 3044),
    ("Имена каталога", 2880),
    ("Кольцо DMA", 992),
    ("Страница 35", 136),
]:
    mrows.append([name, *([n] * 4)])
mrows.extend(
    [
        ["Проекция истории USB", 992, 128, 128, 128],
        ["Диагностика, SRAM по DWARF"]
        + [mem[s + "-Modern"]["owners"]["diagnostics"]["sram"] for s in "ABCD"],
    ]
)
for p, label in [("unified", "L"), ("modern", "M")]:
    mrows.append(
        ["Пик IRQ " + label + ", мкс¹"]
        + [max(map(float, control(s, p, "irq_us")), default=0) for s in "ABCD"]
    )
    for case, field, k in [
        ("q", "cpu0_irq_pct", "Q CPU0 IRQ, %"),
        ("q", "cpu1_sched_pct", "Q CPU1, %"),
        ("pq", "request_to_irq_ms", "P→Q до IRQ, мс"),
        ("qp", "request_to_irq_ms", "Q→P до IRQ, мс"),
    ]:
        mrows.append([label + " · " + k] + [result(s, p, case, field) for s in "ABCD"])
    mrows.append(
        ["Итоговый DMA " + label + "¹"] + [",".join(sorted(set(control(s, p, "dma_end")))) for s in "ABCD"]
    )
inject(
    "builds",
    table(["Метрика", "A · 084", "B · журнал", "C · Flash", "D · 085"], mrows)
    + "\n\n¹ Сопоставимые случаи 360 МГц на каждом этапе — Q, P, P→Q, Q→P, чтение истории и USB, также Legacy FIXED8. L означает Legacy, M означает Modern. Остальные строки без уточнения общие для двух профилей. Для B и C дополнительно прогнан Modern FIXED8.",
)
owners = []
for key in mem["A-Legacy"]["owners"]:
    a, d, am, dm = [mem[k]["owners"][key] for k in ("A-Legacy", "D-Legacy", "A-Modern", "D-Modern")]
    owners.append(
        [
            key,
            a["flash"],
            d["flash"],
            am["flash"],
            dm["flash"],
            dm["flash"] - am["flash"],
            am["sram"],
            dm["sram"],
            dm["sram"] - am["sram"],
        ]
    )
inject(
    "owners", table(["Подсистема", "L A", "L D", "M A", "M D", "Δ M", "SRAM A", "SRAM D", "Δ SRAM"], owners)
)


def large(s, kind):
    return {
        name: n for n, sec, name in mem[s + "-Modern"]["largest"] if (sec in (".text", ".ram_text")) == kind
    }


symbols = []
for kind in [True, False]:
    a, d = [large(stage, kind) for stage in "AD"]
    for name in list(d)[:12]:
        symbols.append(["Flash" if kind else "SRAM", "`" + name + "`", a.get(name, "—"), d[name]])
inject("symbols", table(["Modern", "Крупные символы", "A", "D"], symbols))
drows = []
for s, off in [("A", "X"), ("D", "Y")]:
    for p in profiles:
        if off + "-" + p not in mem:
            continue
        x, y = [mem[label + "-" + p] for label in (s, off)]
        b, c = [x["sections"][k] - y["sections"][k] for k in (".bss", ".ble")]
        drows.append([s + " " + p, x["app"], y["app"], x["app"] - y["app"], b, c, b + c])
inject(
    "diag",
    "Стоимость включённой DMA_EVIDENCE по независимым сборкам с одним изменённым define. К BSS и BLE применена разность секций с их фактическим выравниванием. Контрольные образы без свидетельств не поставляются.\n\n"
    + table(["Образ", "С ней", "Без неё", "Δ Flash", "Δ BSS", "Δ BLE", "Δ статических данных"], drows),
)
stack = ["cpu0_user", "cpu0_irq", "cpu1_user", "cpu1_irq"]
inject(
    "stacks",
    table(
        ["Максимальные выборки, Б", "CPU0 user", "CPU0 IRQ", "CPU1 user", "CPU1 exception"],
        [[s, *[max(int(r[k]) for r in audio if r["stage"] == s) for k in stack]] for s in "ABCD"]
        + [["Дополнительные прогоны", *[max(int(r[k]) for r in extra) for k in stack]]],
    ),
)
layouts = []
for r in rows("layouts"):
    if int(r["bank_pages"]) != (8 if r["layout"] == "LIB6" else 0):
        continue
    layouts.append(
        [
            r["layout"] + " · " + hex(0x48000 + 1024 * int(r["extra_KiB"])),
            int(r["legacy_B"]),
            int(r["modern_B"]),
            r["pages"],
            int(r["directory_B"]),
            int(r["gross_B"]) / 1024,
            int(r["net_B"]) / 1024,
            int(r["after_basic_B"]) / 1024,
        ]
    )
inject(
    "layouts",
    table(
        [
            "Схема и граница",
            "Flash L, Б",
            "Flash M, Б",
            "Секторы",
            "Каталог, Б",
            "КиБ до вычетов",
            "После 40 и резерва",
            "После Basic",
        ],
        layouts,
    ),
)


def ad(case, field):
    return " / ".join(result(stage, "unified", case, field) for stage in "AD")


if "<!-- BEGIN audio -->" in md:
    keys = ["q", "p", "pq", "qp", "read", "usb", "f8", "scq", "scp", "spill", "long"]
    items = [
        [
            k,
            *[
                ad(k, col)
                for col in [
                    "cpu0_irq_pct",
                    "cpu1_sched_pct",
                    "irq_us",
                    "tail_p99_us",
                    "min_slack_us",
                    "masked_ms",
                ]
            ],
        ]
        for k in keys
    ]
    inject(
        "audio",
        table(
            ["Legacy A / D", "CPU0 IRQ, %", "CPU1, %", "Пик, мкс", "p99, мкс", "Запас, мкс", "Маска, мс"],
            items,
        ),
    )
    items = []
    for p in ["unified", "modern"]:
        for k in ["pq", "qp", "usb"]:
            for s in "AD":
                if (s, p + "-" + k) not in audioindex:
                    continue
                items.append(
                    [p + " " + k + " " + s]
                    + [
                        result(s, p, k, col)
                        for col in (
                            "image_ms",
                            "crc_sample_us",
                            "request_to_irq_ms",
                            "request_to_signal_ms",
                            "usb_underruns",
                            "usb_out_lost",
                        )
                    ]
                )
    inject(
        "pause",
        table(["Переход", "Образ, мс", "CRC, мкс", "IRQ, мс", "Сигнал, мс", "USB IN", "OUT"], items),
    )
    items = []
    for r in extra:
        if not r["name"].startswith("D-"):
            continue
        key = r["name"][2:]
        a = next((x for x in extra if x["name"] == "A-" + key), {})
        items.append(
            [
                key,
                a.get("peak", "—"),
                r["peak"],
                r["slack"],
                r["cpu0"],
                r["cpu1"],
                r["cpu1_work"],
                r["dma"],
                r["late"],
                r["overwritten"],
            ]
        )
    inject(
        "heavy",
        table(
            [
                "Legacy",
                "Пик A",
                "Пик D",
                "Запас D",
                "CPU0 D",
                "CPU1 D",
                "Работа CPU1",
                "DMA",
                "Поздно",
                "Замены",
            ],
            items,
        ),
    )
(here / "README.md").write_text(md)


def sector_kind(row):
    i = int(row["Начало"], 16) >> 12
    if i in (0xDF, 0xE6, 0xEE, 0xEF):
        return "risk"
    if row["Владелец"].startswith("SPL"):
        return "boot"
    if i < 0x48:
        return "app"
    if 0xE0 <= i <= 0xE4:
        return "ota"
    if 0x90 <= i <= 0xA2:
        return "presets"
    if row["Владелец"].startswith("каталог"):
        return "directory"
    if row["В пул"] == "пул":
        return "pool"
    return "fixed"


def maps():
    categories = {
        "boot": "SPL",
        "app": "Приложение",
        "pool": "LIB5",
        "directory": "Каталог",
        "presets": "LLP и настройки",
        "ota": "OTA",
        "risk": "Исключены",
        "fixed": "Система / резерв",
    }
    h = '<article class="maps"><p>Нажмите сектор или перемещайтесь клавишей Tab. Число внутри — старшие две цифры адреса.</p><div class="legend">'
    h += (
        "".join(f'<span class="{k}">{v}</span>' for k, v in categories.items()) + '</div><div class="pair">'
    )
    for p in profiles:
        h += f'<section><h3>{p}</h3><div class="sectors">'
        for r in rows("nor-" + p):
            title = " · ".join(f"{k} — {v}" for k, v in r.items())
            h += f'<button class="{sector_kind(r)}" title="{html.escape(title)}">{r["Начало"][:2]}</button>'
        h += '</div><output aria-live="polite"></output></section>'
    return h + "</div></article>"


root = "https://github.com/alexknip-volgastimme/compute-blackbox/blob/codex/085-lib6-proxy/docs/evidence/085-lib6/"
source = re.sub(r"\]\(([^)#]+)\)", lambda m: "](" + urljoin(root, m[1]) + ")", md)
body = subprocess.run(
    ["pandoc", "-f", "gfm+raw_html", "-t", "html5", "--wrap=none"],
    input=source,
    text=True,
    capture_output=True,
    check=True,
).stdout
assert "<!-- MAPS -->" in body
body = body.replace("<!-- MAPS -->", maps())
toc = "".join(
    f'<a href="#{key}">{text}</a>' for key, text in re.findall(r'<h2 id="([^"]+)">(.+?)</h2>', body)
)


def chart():
    h = '<article class="pair">'
    for title, key in [("Свободная Flash Modern, Б", "free"), ("Запас RAM, Б", "ram_free")]:
        values = [mem[stage + "-Modern"][key] for stage in "ABCD"]
        h += "<section><h3>" + title + "</h3>"
        for stage, n in zip("ABCD", values):
            h += f'<div class="bar"><b>{stage}</b><meter min="0" max="{max(values)}" value="{n}"></meter><span>{num(n)}</span></div>'
        h += "</section>"
    return h + "</article>"


body = body.replace("<!-- BEGIN builds -->", chart())
body = body.replace("<table", '<div class="scroll"><table').replace("</table>", "</table></div>")
page = read("template.html").replace("@@TOC@@", toc).replace("@@BODY@@", body)
assert page.count("<button ") == 512 and len(toc) > 120
(here / "report.html").write_text(page)
