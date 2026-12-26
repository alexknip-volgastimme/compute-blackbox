# SPDX-License-Identifier: GPL-3.0-only
"""Render a self-contained offline report from the measured data."""

import csv
import json
from html import escape
from pathlib import Path

from revision_html import render

here = Path(__file__).resolve().parent


def read(name):
    with (here / (name + ".csv")).open(encoding="utf-8-sig") as src:
        return list(csv.DictReader(src))


def cell(v):
    return escape(f"{v:,}".replace(",", " ") if isinstance(v, int) else str(v))


def table(headers, rows):
    return (
        '<div class="scroll"><table><thead><tr>'
        + "".join("<th>" + cell(x) + "</th>" for x in headers)
        + "</tr></thead><tbody>"
        + "".join(
            "<tr>" + "".join("<td>" + cell(x) + "</td>" for x in r) + "</tr>"
            for r in rows
        )
        + "</tbody></table></div>"
    )


def integers(v):
    return "+" + cell(v) if v > 0 else cell(v)


mem = json.loads((here / "memory.json").read_bytes())
timings = read("runs")
maps = {k: read("nor-" + k) for k in ("Legacy", "Modern")}
assert all(len(a) == 256 for a in maps.values())
wear = {int(r["sector_hex"], 16): int(r["erases"]) for r in read("wear")}
assert len(wear) == 150 and sum(wear.values()) == 10156
mixed = {int(r["sector_hex"], 16): int(r["erases"]) for r in read("mixed")}
assert (
    len(mixed) == 256 and sum(mixed.values()) == 10632 and max(mixed.values()) == 1528
)
out = [
    """<!doctype html><html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>COMPUTE 0.8.6 · LIB6 и PRESET BANK</title>
<style>
*{box-sizing:border-box}html{scroll-behavior:smooth;scroll-padding-top:68px}
body{margin:0;background:#f2f4f3;color:#0f2526;font:16px/1.53 system-ui,sans-serif}
main,header>div,nav>div{max-width:1180px;margin:auto;padding:0 24px}
header{background:#102e31;color:white;padding:44px 0 34px;border-top:5px solid #90e5c4}
header p,header small{color:#c3dfda}h1{font-size:clamp(32px,5vw,63px);line-height:1.04;margin:22px 0;letter-spacing:-.045em}
h2{font-size:clamp(22px,3vw,34px);line-height:1.14;margin:0 0 20px;letter-spacing:-.025em}
h3{margin:27px 0 7px;font-size:19px}p,li{max-width:94ch}p{margin:10px 0}li{margin:6px 0}
nav{position:sticky;top:0;background:white;z-index:3;box-shadow:0 1px 5px #0e272516}
nav>div{display:flex;gap:22px;overflow:auto}a{color:#11665a;text-underline-offset:3px}
nav a{white-space:nowrap;font-size:14px;font-weight:600;text-decoration:none;padding:15px 0}
nav a:hover,a:focus{color:#b3440b}section{margin:22px 0;background:white;border:1px solid #dfe7e5;border-radius:12px;padding:26px}
small,.small{font-size:14px}.small{color:#516867}.stat{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin-top:27px}
.stat div{border-top:1px solid #497273;padding-top:12px}.stat b{display:block;color:#a6f1d5;font:600 clamp(21px,3vw,30px) system-ui}
.label{font-size:12px;letter-spacing:.13em;font-weight:700;color:#94dfc8}
.note{background:#fff3dd;border-left:4px solid #d48328;padding:13px 16px;margin:17px 0;max-width:none;color:#633908}
.scroll{overflow:auto;max-height:70vh;margin:17px 0}table{border-collapse:separate;border-spacing:0;font:14px/1.42 system-ui,sans-serif;font-variant-numeric:tabular-nums;width:100%}
td,th{white-space:nowrap;text-align:right;padding:8px 11px;border-bottom:1px solid #e4edeb}
th{background:#e4eeea;color:#264947;position:sticky;top:0;z-index:2}
td:first-child,th:first-child{text-align:left;position:sticky;left:0;z-index:1;background:#eef5f2}
th:first-child{z-index:3;background:#d9ebe5}tbody tr:hover td{background:#e1f8ee}
label,button,select{font:inherit}button,select{color:inherit;border:1px solid #c9d8d5;border-radius:6px;background:white;padding:6px 10px}
button{cursor:pointer}select{max-width:100%}.toolbar,.legend{display:flex;gap:14px;align-items:center;flex-wrap:wrap;margin:15px 0}
.legend span{font-size:13px}.legend i{display:inline-block;width:11px;height:11px;border-radius:2px;margin-right:5px}
.map{display:grid;grid-template-columns:minmax(0,1.4fr) minmax(255px,1fr);gap:24px}
#grid{display:grid;gap:3px;grid-template-columns:repeat(16,minmax(0,1fr));align-content:start}
#grid button{font:600 clamp(9px,1.2vw,13px) ui-monospace,monospace;aspect-ratio:1.19;padding:0;line-height:1;border:0;border-radius:3px}
#grid button:hover,#grid button[aria-pressed=true]{outline:2px solid #142c2f;outline-offset:1px;z-index:1}
#detail{background:#f3f7f6;border-radius:8px;padding:17px}#detail h3{margin-top:0;font-family:monospace}
#detail p{font-size:14px;margin:7px 0}#detail b{display:block;font-size:12px;color:#52706a}
.calc{background:#eaf6ef;padding:18px;border-radius:8px;margin:16px 0}.calc label{display:flex;align-items:center;gap:10px;flex-wrap:wrap}input{accent-color:#057263}
#amount{font-size:20px;display:block;margin-top:12px;font-weight:650}summary{cursor:pointer;font-weight:600}
code{font:14px ui-monospace,monospace;overflow-wrap:anywhere}footer{margin:32px 0 60px}
@media(max-width:740px){main,header>div,nav>div{padding:0 12px}section{padding:16px;margin:14px 0}.map{grid-template-columns:1fr;gap:13px}#grid{gap:2px}#grid button{aspect-ratio:.86}.stat{grid-template-columns:1fr 1fr}.legend{gap:8px}td,th{padding:7px 8px}header{padding:27px 0}.stat small{font-size:12px}}
@media print{nav,.toolbar{display:none}.scroll{overflow:visible;max-height:none}section{break-inside:avoid}*{print-color-adjust:exact}td,th{white-space:normal;position:static;font-size:9px;padding:3px}body{font-size:12px}}
</style></head>
<body><header><div><div class="label">COMPUTE / ИНЖЕНЕРНЫЙ ОТЧЁТ · ПОВТОРНАЯ ПРОВЕРКА</div>
<h1>0.8.6-lib6<br>Память, восстановление и звук</h1>
<p>Build 007054af9318 · Legacy и Modern · ABI LLFX 1.4 · экспериментальная ветка</p>
<div class="stat"><div><b>0x54000</b><small>граница приложения</small></div><div><b>49 088 Б</b><small>общий запас Flash</small></div>
<div><b>4 768 Б</b><small>свободно в основной RAM</small></div><div><b>8 × 40</b><small>позиций при наличии места</small></div></div></div></header>
<nav><div><a href="#revision">Первый тест</a><a href="#resources">Память и CI</a><a href="#timing">Измерения</a><a href="#archive">Архив</a><a href="#nor">Карта NOR</a><a href="#elf">Сборки</a><a href="#space">Ёмкость</a><a href="#pack">Упаковка</a><a href="#wear">Износ</a><a href="#migration">Переходы</a><a href="#audio">Аудио</a><a href="#limits">Ограничения</a></div></nav>
<main><section id="summary"><h2>Что удалось подтвердить</h2>
<p class="note"><strong>Публикация для установки отложена.</strong> Приведены результаты программных моделей. На физической педали сборка ещё не проверена. Открытые проверки восстановления перечислены в конце отчёта.</p>
<p>Два пакета сохраняют оригинальные загрузчики. Бинарник приложения в них совпадает побайтно. В Modern свободно на 6192 Б больше прогноза. Упаковка на компьютере вернула пять страниц на наборе из 124 объектов и одну на Basic Pack.</p>
<p>В строгом режиме PI32 при одинаковых модулях переход PROBLEMATIK → QUADRAMASCHINE сократился со 120,375 до 108,542 мс. В обратную сторону время упало со 100,208 до 91,917 мс. При смене графа остаётся пауза. В USB Audio ещё теряются пакеты.</p>
<p class="small">Все размеры в байтах, если единицы не указаны. 1 КиБ = 1024 Б. Показатели времени относятся к модели на 360 МГц при 48 кГц.</p></section>
<section id="nor"><h2>01 · Все 256 секторов NOR</h2>
<p>Каждая ячейка соответствует 4096 Б. Выберите профиль и сектор, чтобы увидеть владельца, назначение в LIB5 и условия записи. Режим износа показывает число стираний в тесте горячей позиции.</p>
<div class="toolbar"><label>Профиль <select id="profile"><option>Legacy</option><option>Modern</option></select></label>
<label>Слой <select id="layer"><option>Назначение</option><option>10 000 сохранений</option><option>10 000 смешанных операций</option></select></label>
<label>Сектор <select id="pick"></select></label></div><div class="legend" id="legend"></div>
<div class="map"><div id="grid"></div><aside id="detail" aria-live="polite"></aside></div>
<p class="small">Отдельные CSV в каталоге отчёта содержат обе полные карты. Обозначение «только чтение при переходе» относится к смене LIB5 ↔ LIB6. Возврат на заводской образ имеет другую карту.</p></section>
<section id="elf"><h2>02 · Линковка A–E</h2>
<p>A — опубликованная 0.8.5-lib6-proxy. B — общее приложение на LIB5. C — новый каталог и граница. D — страницы банков и журнал. E — управление с педали, протокол редактора, исправления отказов и ускоренный CRC32. Промежуточные образы использовались на стенде. У C временный читатель старых пресетов, с заполненной библиотекой возможны пересечения.</p>"""
]
add = out.append
keys = list("ABCDE")
builds = [mem[k + "-Legacy"] for k in keys]
modern = [mem[k + "-Modern"] for k in keys]
matrix = []


def row(title, values):
    matrix.append([title] + list(values))


row("Build ID", (m["build"] for m in builds))
for k, lab in [
    ("app", "Приложение"),
    ("slot", "Полный слот"),
    ("free", "Остаток Flash"),
]:
    row(lab + " · Legacy", (m[k] for m in builds))
    row(lab + " · Modern", (m[k] for m in modern))
for section in (
    ".text",
    ".data",
    ".bss",
    ".ble",
    ".noinit",
    ".ram_text",
    ".fx_states",
    ".fx_pool",
):
    row(section, (m["sections"][section] for m in builds))
for k, lab in (
    ("ram_free", "Остаток RAM"),
    ("ble_free", "Остаток BLERAM"),
    ("noinit_free", "Остаток NOINIT"),
    ("banks", "Банки кода LLFX"),
):
    row(lab, (m[k] for m in builds))
for k, lab in (("presets", "Пресеты"), ("library", "Хранилище")):
    for s in ("flash", "sram"):
        row(lab + " · " + s.upper(), (m["owners"][k][s] for m in builds))
row("Пул с каталогами · секторы", [146, 146, 150, 150, 150])
row("Физический объём · КиБ", [584, 584, 600, 600, 600])
row("Страницы данных · КиБ", [540, 540, 555, 555, 555])
row("После резерва · КиБ", ["536,25", "536,25", "стенд", "551,25", "551,25"])
row("С 40 пресетами · КиБ", ["536,25", "536,25", "стенд", "521,25", "521,25"])
for key, label in (
    ("irq_us", "Пик IRQ · мкс"),
    ("cpu0_irq_pct", "CPU0 IRQ · %"),
    ("cpu1_sched_pct", "CPU1 · %"),
    ("dma_end", "DMA · кадров"),
    ("request_to_signal_ms", "P → Q · мс"),
):
    row(
        label,
        (
            next(
                (
                    r[key]
                    for r in timings
                    if r["stage"] == k and r["case"] == "unified-pq"
                ),
                "—",
            )
            for k in keys
        ),
    )
add(table(["Показатель", *keys], matrix))
add("""<p>Для SRAM и аудио в общей таблице взят Legacy. Для временных показателей выбран одинаковый переход P → Q. Физический пул LIB5 не включает отдельные места старых пресетов. Для C измерен только ограниченный стенд без пересечений.</p>
<h3>Почему получилось больше запаса</h3>
<p>Новая граница добавила 49 152 Б. При прогнозе 10 240 Б кода планировалось свободных 51 340 Б и 43 188 Б. Фактический прирост приложения от A до E составил 4008 Б и 4048 Б. Вместо отдельного аллокатора использованы прежние владельцы и хвосты, преобразование выполняет компьютер, буфер импорта совмещён с передачей файлов.</p>
<p>Для Legacy унификация B добавила 412 Б, переход B → C добавил 468 Б, включая 424 Б в категории хранения. Изменение C → D составило −104 Б из-за удаления старых путей. Полный шаг C → E добавил 3128 Б. Внутри категории пресетов добавилось 3466 Б Flash и освободилось 5192 Б SRAM. Это разности связанных образов с оптимизацией компоновщика, а не размеры отдельных исходников.</p>
<p>Жёсткая граница общего образа определяется Modern. Запас свыше целевых 32 КиБ равен 16 612 Б. Области SRAM имеют разные назначения. Использовать их остатки как один буфер нельзя.</p><h3>Разбивка по подсистемам</h3>""")
for profile in ("Legacy", "Modern"):
    owner = [mem[k + "-" + profile]["owners"] for k in keys]
    add(
        "<details"
        + (" open" if profile == "Legacy" else "")
        + "><summary>"
        + profile
        + " · Flash и SRAM</summary>"
    )
    for metric in ("flash", "sram"):
        values = [
            [key]
            + [m[key][metric] for m in owner]
            + [integers(owner[-1][key][metric] - owner[0][key][metric])]
            for key in owner[0]
        ]
        add(table([metric.upper(), *keys, "Δ E−A"], values))
    add("</details>")
add("""<p class="small">Статические секции получены из ELF. RAMTEXT имеет 90 112 Б для резидентного кода, состояний и кода LLFX. DSP pool остаётся 253 952 Б. Разметка стека CPU0 оставляет 24 320 Б для задач и 7936 Б для IRQ, отдельные защитные участки по 256 Б.</p></section>
<section id="space"><h2>03 · Ёмкость и банки</h2>
<p>148 страниц по 3840 Б дают ровно 555 КиБ. Общий резерв сохраняет возможность заменить существующую страницу при исчерпании свободного места. Пустой банк занимает только один из восьми встроенных дескрипторов. Пять записей по 736 Б с заголовком 160 Б занимают страницу целиком.</p>
<div class="calc"><label>Полностью заполненных дополнительных банков <input type="range" min="0" max="7" value="0" id="more"><output id="nm"></output></label>
<label>Сохранено в DEFAULT <input id="presets" type="range" min="0" max="40" value="40"><output id="np"></output></label>
<label><input id="basic" type="checkbox" checked> Basic Pack · 48 LLFX</label><output id="amount"></output>
<span class="small">Расчёт для плотно уложенных страниц. После удалений фактическое число страниц может быть больше.</span></div>""")
add(
    table(
        ["Банков", "Пресетов", "Страниц", "Модулям · КиБ", "С Basic Pack · КиБ"],
        [
            [
                b,
                n,
                p,
                round((147 - p) * 3.75, 2),
                round((49 - p) * 3.75, 2)
                if p <= 49
                else "дефицит " + str((p - 49) * 3.75),
            ]
            for b, n, p in [
                (1, 0, 0),
                (1, 1, 1),
                (1, 5, 1),
                (1, 10, 2),
                (1, 20, 4),
                (1, 40, 8),
                (2, 80, 16),
                (4, 160, 32),
                (8, 320, 64),
            ]
        ],
    )
)
add("""<p>Восемь банков позволяют сохранить до 320 звуков и 1280 сцен, если хватает места. Восемь полных банков вместе с Basic Pack превысят доступную память на 15 страниц. Переход на 12 банков увеличил бы снимок журнала со 180 до 260 Б с пересечением границы блока. При 16 полных банках осталось бы всего 19 страниц для модулей.</p></section>
<section id="pack"><h2>04 · Упаковка LLFX, NAM и IR</h2>
<p>Модель первого этапа воспроизводит потерю 26 192 Б на 124 объектах. Компьютер выбирает порядок, проверяя результат штатного алгоритма заполнения хвостов. На исходном наборе потери сократились до 6992 Б. Выигрыш составил ровно 19 200 Б. В текущем каталоге выигрыш тот же, поменялись размеры объектов.</p>
<p>Данные реальной педали описывают суммарно 453,23 КиБ объектов, 63,75 КиБ доступного места, 3,75 КиБ резерва и примерно 19,27 КиБ пустот. Без индивидуальных длин точную экономию на этой педали определить нельзя.</p>""")
samples = {"basic": "Basic Pack", "small": "124 объекта", "mixed": "LLFX + NAM + IR"}
modes = {
    "current": "Лучшее заполнение",
    "first": "Первое подходящее",
    "editor": "Порядок редактора",
    "merge": "Слияние двух хвостовых страниц",
    "2x1920": "Кластеры по 1920 Б",
}
add(
    table(
        [
            "Каталог",
            "Набор",
            "Стратегия",
            "Секторы",
            "Пустоты · Б",
            "Выравн. · Б",
            "Стирания",
            "Программирования",
        ],
        [
            [
                "0.8." + r["sample"][2],
                samples[r["sample"][3:]],
                modes[r["mode"]],
                r["sectors"],
                int(r["holes"]),
                int(r["slack_incl_padding"]) - int(r["holes"]),
                r["erase"],
                r["program"],
            ]
            for r in read("packing")
        ],
    )
)
add("""<p>Стирания и программирования оценены для последовательной установки с обновлением каталога на каждый объект. Они не описывают поблочную миграцию. Кластеры показаны оптимистической оценкой без атомарной замены половины сектора. Лучшая оценка на смешанном наборе даёт лишь одну страницу сверх порядка редактора, на 124 объектах она хуже на одну страницу.</p>
<p>В первом подходящем секторе хвосты укладываются хуже. Простое слияние двух общих страниц не вернуло места. Более сложная перепаковка потребовала бы дополнительных записей NOR и временного места. Для выбранной сортировки добавочный код на педали, постоянная SRAM и метаданные равны нулю. Чтение сохраняет прежнюю адресацию и объём данных. Отдельная длительность каждого альтернативного варианта на физическом NOR не измерялась.</p>
<h3>Стоимость вариантов</h3>
<p>Во всех вариантах с хвостами по 3840 Б остаётся 20 Б на запись, один байт владельца на страницу и шаг выравнивания 16 Б. Фактическая потеря меньше 16 Б на хвост. При переупорядочивании метаданные, код прошивки и её SRAM не растут. Выбор порядка не добавляет этапов при загрузке пресета. Время чтения зависит от размера модуля и размещения. Отдельная прошивка для каждой стратегии не собиралась.</p>
<p>Первый подходящий хвост меняет только поиск при записи. У двухстраничного слияния в проверенных наборах нет подходящей пары. Реальный перенос потребовал бы резервной страницы и публикации каталога. Кластеры по 1920 Б дали на смешанном наборе одну страницу сверх результата сортировки. При двух независимых владельцах на сектор простая карта выросла бы со 150 до 300 Б. Половина сектора не стирается отдельно. Эту схему не реализовывали, замеров её Flash, SRAM и времени нет.</p>
<p>Basic Pack занимает 98 страниц вместо 99 в прогнозе. При 40 пресетах свободны 41 целая страница вместо 40. Бинарники не сжимаются, фоновая дефрагментация отсутствует.</p></section>""")
add("""<section id="wear"><h2>05 · Транзакции и износ</h2>
<p>Каталог вырос с 3044 до 3384 Б, лимит 144 объектов не изменился. Одна из двух копий публикуется после записи данных. Для обычной перезаписи пресета меняется поколение страницы BNK6. Актуальность определяется UID, маской групп и поколением. Журнал A1/A2 хранит рабочее состояние и выбор сцены. Импорт сначала проверяет все записи, затем публикует новый UID целиком.</p>
<p>10 000 замен одной позиции в заполненной пятёрке дали 10 156 стираний и 152 184 программирования. Задействованы все 150 секторов, максимум 128 стираний на один сектор. Каталоги получили по 78. При чередовании только двух страниц расчётная нагрузка составила бы примерно по 5000 стираний.</p>
<p>При наличии места каждые 64 изменения дают возможность сменить пару страниц. В заполненном пуле дополнительный выбор ограничен. После исчерпания свободного места проверены ещё 128 перезаписей существующего пресета. Отдельно проверены 1000 изменений курсора без повышения ревизии каталога. Это модель счётчиков команд, а не прогноз ресурса конкретной микросхемы.</p>""")
bins = [(1, 63), (64, 64), (65, 95), (96, 127), (128, 128)]
add(
    table(
        ["Стирания", "Секторов", "Сумма"],
        [
            [
                str(l) if l == h else f"{l}–{h}",
                sum(l <= n <= h for n in wear.values()),
                sum(n for n in wear.values() if l <= n <= h),
            ]
            for l, h in bins
        ],
    )
)
add("""<p>При 10 000 смешанных операциях с восемью банками и 32 идентификаторами LLFX выполнены 2375 изменений объектов, 85 удалений с повторным созданием банка, 1759 выборов с перезапуском. После каждых 50 операций сверялись все 320 позиций и объекты. Получены 10 632 стирания, 137 763 программирования. BF и C0 приняли на себя 1528 и 1527 стираний из-за частых изменений каталога. Максимум в остальных секторах составил 212. В этом сценарии каталог ограничивает ресурс раньше страниц пресетов. Карта показывает оба теста раздельно.</p>
<p>Проверки восстановления после разрывов включают 868 обрывов операций страниц пресетов, 42 при импорте, 17 при сбросе, 2080 при добавлении, замене и удалении LLFX, NAM и IR. Проверено повторное открытие 144 объектов, повреждение CRC и отказ чтения. Восемь пакетов NAM по 64 200 Б с семью моделями на синтетических весах и полный DEFAULT оставили три страницы. Девятый пакет не поместился, что выяснилось до записи. Проверены коллизии UID, предельные счётчики, повреждение одного каталога и одной записи отдельного банка.</p>
<p>На предыдущей сборке c8107d31666f при последовательной работе с двумя банками терялась позиция курсора первого банка после перезапуска. В 4b63ff3348ca исправлено сравнение меток времени. Цена составила 16 Б Flash и 32 Б временного массива на стеке при монтировании. Выбор активного банка и последней позиции каждого банка проверен независимо в C и JavaScript на одном снимке.</p></section>
<section id="migration"><h2>06 · Миграция и восстановление</h2>
<p>До первой команды изменения NOR создаются прямая копия устройства, логическая копия и переносимые файлы банков. Закрытые файлы повторно открываются. Привязка учитывает снимок, точную цель, профиль, направление и сервис. Загрузочная запись сохраняется до проверки переноса. При прерывании повтор восстанавливает выбранную цель из исходной папки.</p>
<p>Для LIB5 проверен перенос всех позиций в DEFAULT, рабочей записи, сцен и настроек, модулей Basic Pack, пользовательского NAM и IR в сценариях протокола и преобразования. В обратную сторону разрешён один выбранный банк. Остальные остаются в резервной копии. Внешний файл LLB хранит ссылки и параметры без бинарных данных.</p>""")
add(
    table(
        ["Маршрут", "Legacy", "Modern", "Проверка"],
        [
            ["0.8.5 → 0.8.6", 3087, 3070, "Обрыв каждой команды записи и стирания"],
            ["0.8.6 → 0.8.3-fix", 2895, 2878, "Обрыв каждой команды записи и стирания"],
            ["0.8.6 → 0.8.4 / 0.8.5", 2895, 2878, "Выборочные обрывы и полный возврат"],
            ["Временная загрузка", 29, 29, "Обрыв каждой команды"],
            ["Очистка после запуска", 5, 5, "Обрыв каждого стирания"],
            [
                "Restore Stock · V20 / V23",
                3848,
                3728,
                "Команды модели C, проверены оригинальные пакеты",
            ],
            [
                "Аварийный ROM · секторы",
                237,
                235,
                "15 обрывов на профиль и направление",
            ],
        ],
    )
)
add("""<p>11 930 команд в четырёх основных прогонах подвергались отдельному отключению питания на модели C. Дополнительно моделировались потеря пакетов, отказ чужого профиля, несоответствие резервной копии, четыре допустимых JEDEC и отказ неизвестному типу. При команде программирования модель останавливает изменение примерно посередине, при стирании затрагивает 2031 Б. Это не все возможные аналоговые состояния ячеек.</p>
<p>В проверке ROM отдельная модель WL82 принимает прямой снимок того же устройства с совпадающими защищёнными областями. Заголовок приложения инвалидируется первым. Данные сверяются перед публикацией CRC. Проверены обрывы после 1, 2, 31, 32, 320 и 511 Б последнего блока. В следующем цикле повторная запись блока исключена. Автономный вход в ROM требует аппаратного подтверждения.</p>
<p>Обновление на ту же LIB6 и восстановление копии той же педали проверены отдельно. Переход на заводскую прошивку использует другую карту и собственный RAM-сервис. Для него подтверждено совпадение образов и заводских банков в C-модели. В COMPUMULATOR запущены исходные V20 и V23, промежуточное приложение LIB5, службы перехода и возврата. В проверке использованы заводские образы и M-EFCS с контролем хешей. Это не проверка работы заводского SPL на плате.</p></section>
<section id="audio"><h2>07 · Аудио и переключения</h2>
<p>P — PROBLEMATIK с PITSCHMASCHINE. Q — QUADRAMASCHINE. В этой таблице все прямые измерения сделаны заново на одном составе модулей. Контрольные 120,208 и 98,458 мс первого этапа были получены с прежней версией CABINET. Изменение каталога уже присутствовало в main.</p>
<p>IRQ — пиковое время обработчика. p99 относится к установившейся части. Запас — минимальное время до дедлайна. CPU0 учитывает IRQ, CPU1 — запланированную работу. Интервал маскировки DMA и появление сигнала после запроса — разные измерения. Для сигнала используется первый отсчёт выше −60 дБFS после возобновления. Время акустической тишины зависит и от входа.</p>""")
names = {
    "pq": "P → Q",
    "qp": "Q → P",
    "p": "P",
    "q": "Q",
    "read": "P → Q + диагностика",
    "usb": "P → Q + USB",
    "f8": "P → Q · FIXED8",
}


def case(r):
    profile, c = r["case"].split("-", 1)
    return (
        r["stage"]
        + " · "
        + ("Legacy" if profile == "unified" else "Modern")
        + " · "
        + names.get(c, c)
    )


add(
    table(
        [
            "Сценарий",
            "DMA",
            "IRQ мкс",
            "p99 мкс",
            "Запас мкс",
            "CPU0 %",
            "CPU1 %",
            "Маска мс",
            "До IRQ мс",
            "До сигнала мс",
            "Late",
            "Пропуск USB IN / OUT",
        ],
        [
            [
                case(r),
                *[
                    r[k] or "—"
                    for k in (
                        "dma_end",
                        "irq_us",
                        "tail_p99_us",
                        "min_slack_us",
                        "cpu0_irq_pct",
                        "cpu1_sched_pct",
                        "masked_ms",
                        "request_to_irq_ms",
                        "request_to_signal_ms",
                        "late",
                    )
                ],
                r["usb_underruns"] + " / " + r["usb_out_lost"],
            ]
            for r in timings
        ],
    )
)
add("<h3>Что меняется при размещении пресетов</h3>")
positions = {
    "unified-pq": "Одна страница · P → Q",
    "unified-cross": "Разные страницы · P → Q",
    "unified-full": "Чередование страниц · P → Q",
    "unified-same": "Та же цепь · Q → Q",
    "unified-panel": "Два банка · P → Q · PARA",
}
add(
    table(
        [
            "Вариант",
            "До маски мс",
            "Пауза DMA мс",
            "До IRQ мс",
            "До сигнала мс",
            "Пик IRQ мкс",
            "Late",
            "Перезапись",
        ],
        [
            [
                positions[r["case"]],
                *[
                    r[k]
                    for k in (
                        "debounce_and_dispatch_ms",
                        "masked_ms",
                        "irq_ms",
                        "signal_ms",
                        "peak_irq_us",
                        "late",
                        "overwritten",
                    )
                ],
            ]
            for r in read("placement")
        ],
    )
)
add("""<p>Для первых четырёх строк отсчёт начинается с MIDI Program Change. В последней строке время отсчитывается от отпускания кнопки PARA, включая обработку её состояния. Модель воспроизводит удержание HOME, выбор GLOBAL SETTINGS, прокрутку до PRESET BANK и подтверждение. До подтверждения активен DEFAULT, после него проверены второй банк, позиция и загруженные LLFX. Время ручной навигации не учитывается.</p>
<p>При чередовании страниц модель разделяет страницы исполняемых модулей синтетическими владельцами каталога, доводит число свободных страниц до нуля и оставляет транзакционный резерв. Заполнители не исполняются. Это проверка адресации и чтения на фрагментированной карте. Наполнение семимодельными NAM проверялось отдельно.</p>
<h3>Откуда выигрыш</h3>
<p>Без ускорения CRC переходы в экспериментальной сборке занимали 120,75 и 100,65 мс. Компактная таблица на 64 Б обрабатывает по четыре бита за шаг. Параметры CRC32, покрытие данных и файловые форматы сохранены. В P → Q оценка времени внутри fx_crc_update сократилась примерно с 14,082 до 2,385 мс.</p>""")
add(
    table(
        ["Профиль", "CRC мкс", "Чтение мкс", "Банк мкс", "Стек IRQ Б", "Стек CPU0 Б"],
        [
            [
                case(r),
                *[
                    r[k]
                    for k in (
                        "crc_sample_us",
                        "read_sample_us",
                        "bank_sample_us",
                        "cpu0_irq",
                        "cpu0_user",
                    )
                ],
            ]
            for r in timings
            if r["case"].endswith(("-pq", "-qp"))
        ],
    )
)
add("""<p class="small">В этой таблице показаны выборки профилировщика за весь прогон. На точность влияют встраивание функций компилятором и ожидание NOR.</p>
<h3>Внутри одного переключения</h3>
<p>Для прошивки E на Legacy интерпретатор PI32 отметил время входа в функции и возврата из них. Время указано в микросекундах. Вложенные вызовы входят в итог родительской строки. Строки нельзя складывать. Повторный запуск с наблюдением дал тот же PCM, число тактов и инструкций, пик IRQ, маскирование DMA и итоговое состояние, что и основной прогон.</p>""")
phases = {(r["case"], r["function"]): r for r in read("phases")}
labels = [
    ("llp_load", "Обработка команды загрузки"),
    ("park_preset_audio", "Остановка звуковой цепи"),
    ("llp_cache", "Пресет целиком"),
    ("llp_cache/self", "Поиск по индексу, границы и выбор сцены"),
    ("llp_cache/ota_fread", "Чтение заголовка и пресета из NOR"),
    ("llp_cache/fx_crc_update", "CRC заголовка и пресета"),
    ("llp_valid", "Проверка полей пресета"),
    ("llp_stage", "Подготовка цепи LLFX"),
    ("llp_stage/ota_fread", "Чтение LLFX из NOR"),
    ("llp_stage/fx_crc_update", "Расчёт CRC модулей"),
    ("fx_stage", "Подготовка экземпляров LLFX"),
    ("llp_restore_controls", "Декодирование и восстановление параметров"),
    ("llp_write_cursor", "Фиксация выбора"),
    ("fx_apply_route", "Применение маршрута"),
    ("plan_graph_for", "Выбор и допуск DMA"),
    ("start_audio", "Запуск аудио"),
]
add(
    table(
        ["Этап", "Функция", "P → Q · мкс", "Q → P · мкс"],
        [
            [
                name,
                key,
                *(phases[(order, key)]["inclusive_us"] for order in ("pq", "qp")),
            ]
            for key, name in labels
        ],
    )
)
add("""<p>Поиск и проверка пресета заняли около 0,15 мс вместе с чтением. На подготовку цепи пришлось 101,82 и 83,89 мс. Банки не объясняют длительную паузу в этом сценарии. Время функции загрузки не включает ожидание команды до вызова и выход на слышимый уровень после возврата. Модель учитывает прерывания внутри вызовов. Она не измеряет электрические сигналы SPI.</p>
<p>В C-модели первый выбор пресета и переходы внутри страницы или между страницами требуют по два обращения, суммарно 992 Б на позицию. Повторный выбор того же звука из кеша не читает NOR. При открытии банка из 40 звуков индекс читает ещё восемь блоков по 256 Б. Время на реальной педали пока не измерено.</p>
<h3>Сравнение PCM</h3><p>Холодные захваты различались числом обработанных кадров тишины до начала входного сигнала. В парном прогоне A получил столько же подготовительных кадров, сколько E. Вход, модули и данные пресета проверены по хешам. Сравнение охватывает все 30 000 стереокадров каждой записи без подгонки амплитуды.</p>""")
add(
    table(
        [
            "Пресет",
            "Кадры тишины A",
            "Кадры тишины E",
            "Холодный PCM",
            "После выравнивания",
        ],
        [
            [
                r["case"],
                r["warmup_A"],
                r["warmup_E"],
                "совпал" if r["cold_a"] == r["cold_e"] else "различается",
                "побитово совпал" if r["identical"] == "True" else "различается",
            ]
            for r in read("pcm")
        ],
    )
)
add("""<h3>Дополнительные контрольные цепи</h3>
<p>E0 обозначает предыдущую сборку интерфейса eaaa01ef на Modern. Её 16 прогонов служат дополнительным свидетельством. A и E в этой таблице относятся к Legacy. Режимы minimal и 8 означают MINIMAL и FIXED8. В строках short, vibe и spl2 использованы NAM с CAB Short, UNI-VIBE с NAM и CAB, а также параллельная цепь с DDLY и SCHWARZLOCH.</p>""")
add(
    table(
        [
            "Прогон",
            "DMA",
            "IRQ мкс",
            "Запас мкс",
            "CPU0 %",
            "CPU1 %",
            "Late",
            "Перезапись",
            "Диагностика",
        ],
        [
            [
                r["stage"] + " · " + r["case"],
                *[
                    r[k]
                    for k in (
                        "dma",
                        "peak",
                        "slack",
                        "cpu0",
                        "cpu1",
                        "late",
                        "overwritten",
                    )
                ],
                r["failure"] or r["diagnostics"] or "—",
            ]
            for r in read("extra")
        ],
    )
)
add("""<h3>Восстановление Adaptive DMA при перегрузке</h3>
<p>В 34 основных прогонах не зарегистрированы отказы старта, опоздания или перезапись блоков. Там DMA оставался на 8 кадрах. Для проверки восстановления на каждом профиле запущены два отдельных семисекундных испытания специальным модулем нагрузки. При первой перегрузке модель зарегистрировала MUTE, остановку DMA и ошибки на 8 кадрах. В сводке сохранена статистика отказов. Счётчик ошибок DMA и число опоздавших блоков описывают разные события.</p>""")
add(
    table(
        [
            "Профиль",
            "Нагрузка",
            "DMA",
            "Конец первых блоков",
            "Ошибки 8 / 16",
            "Late",
            "Перезапись",
        ],
        [
            [
                r["profile"],
                "Постоянная" if r["case"] == "sustained" else "Временная",
                r["dma"],
                r["first_blocks"],
                r["dma8_faults"] + " / " + r["dma16_faults"],
                r["late"],
                r["overwritten"],
            ]
            for r in read("pressure")
        ],
    )
)
add(
    """<p>Нагрузка включена в кадре 5000. Первый блок на 16 кадрах завершился в кадре 6420. При снятии нагрузки в кадре 32 000 первый блок после возврата на 8 завершился в кадре 128 304. При постоянной нагрузке режим 16 сохранился до конца. В каждом блоке после кадра 30 000 проверены размер 16, включённый усилитель, непрерывная последовательность и отсутствие новых ошибок.</p>"""
)
add("""</section><section id="limits"><h2>08 · Что остаётся открытым</h2>
<h3>GitHub Actions · 51946836262</h3>
<p>Прогон для 38d5170e завершился ошибкой. CI сравнивает ветку с main на 8e0d9132 и прошивкой 0.8.3-fix. Для инженерного сравнения A–E выше использована 0.8.5-lib6-proxy. Обе исходные точки приведены отдельно.</p>
<p>Два теста при DMA 16 показали одинаковый PCM и рост доли времени CPU0 в IRQ. Третья команда зафиксировала увеличение размера приложения, пакета и секции BLE. Порог допустимого роста равен нулю. Большую часть роста пакета объясняет расширение физического слота. Секция BLE уже занимала 15 252 Б в A. Числа для CPU даны в процентах, изменение в процентных пунктах. Остальные значения в байтах.</p>""")


def metric(value):
    return str(round(float(value), 6)).replace(".", ",") if "." in value else value


add(
    table(
        ["Профиль", "Показатель", "main", "Ветка", "Прирост", "Порог"],
        [
            [
                "Modern" if r["component"] == "m12-modern" else "Legacy",
                r["metric"],
                *[metric(r[k]) for k in ("base", "head", "increase", "limit")],
            ]
            for r in read("ci")
        ],
    )
)
add("""<h3>Открытые вопросы</h3>
<ul><li>В Legacy на переходе P → Q пик IRQ вырос со 125,531 до 130,255 мкс. Минимальный запас сократился с 41,130 до 36,410 мкс. Нулевой бюджет регрессий проекта превышен. Пороги не менялись.</li>
<li>В режиме USB Audio при смене графа Legacy A потерял 113 исходящих в сторону педали пакетов и получил 114 пустых ответов IN. E потерял 101 и получил 103 соответственно. Меньшее число ошибок не делает этот режим безотказным. Паузы и сообщения strict сохранены.</li>
<li>Открыты проверка повторного входа после повреждения загрузочной записи, поведение заводского SPL при частичной записи и испытание аварийной процедуры на реальном NOR. Модель воспроизводит только явно заданные варианты отказов.</li>
<li>Проверки браузера и модели USB и BLE не заменяют одновременную работу редакторов с педалью, механический PARA и проверку несохранённого звука при сбое аудиографа. Полная матрица аппаратных измерений между банками и на фрагментированной библиотеке остаётся открытой.</li>
<li>При импорте LLB редактор проверяет ID модулей и номера слотов известного CAB IR. Он не может гарантировать совпадение содержимого одноимённых слотов, определить все ссылки внутри сторонних модулей и проверить пользовательские модели NAM по одному ID.</li></ul>
<p class="note">Оригинальные SPL, Basic Pack и старые пакеты не заменялись. 0.8.3-fix остаётся рекомендованной версией. Не используйте пакеты из экспериментальной ветки для прямого OTA поверх LIB5.</p>
</section><footer>COMPUTE · 0.8.6-lib6 · <a href="https://github.com/alexknip-volgastimme/compute-blackbox/pull/33">Draft PR №33</a> · <a href="#revision">К началу</a></footer></main>
<script>""")
add(
    "const maps="
    + json.dumps(maps, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    + ", wear="
    + json.dumps(wear)
    + ", mixed="
    + json.dumps(mixed)
    + ";"
)
add("""const by=id=>document.getElementById(id),hex=n=>n.toString(16).toUpperCase().padStart(2,"0");
const colors={'Загрузка':'#d7e2ee','Приложение':'#b2d8ea','Каталоги':'#f7bd78','Пул':'#a7e2c6','Журнал':'#d4c7f1','OTA':'#ffe99b','Вне пула':'#e3e7e7'};
function color(i,row){
 if(by('layer').selectedIndex===2) return mixed[i]?'hsl(32 85% '+(96-5.3*Math.log1p(mixed[i]))+'%)':'#e9ebec';
 if(by('layer').selectedIndex) return wear[i]?'hsl(32 85% '+(94-0.31*wear[i])+'%)':'#e9ebec';
 const name=row['Владелец'];
 return colors[name.startsWith('Пул ')?'Пул':name.startsWith('Каталог')?'Каталоги':name.startsWith('Журнал')?'Журнал':name.startsWith('SPL')?'Загрузка':name]||colors['Вне пула'];
}
function select(i){
 by('pick').selectedIndex=i;
 const e=by('detail'),row=maps[by('profile').value][i];
 e.replaceChildren();
 const h=document.createElement('h3');h.textContent=hex(i)+' · '+row['Начало']+'…'+row['Конец вкл.'];e.append(h);
 for(const [k,v] of Object.entries(row).slice(2).concat([['Стирания за 10 000 сохранений',wear[i]||0],['Стирания при смешанных операциях',mixed[i]]])){
  const p=document.createElement('p'),b=document.createElement('b');b.textContent=k;p.append(b,String(v));e.append(p)
 }
 [...by('grid').children].forEach((el,n)=>el.setAttribute('aria-pressed',String(n===i)));
}
function draw(){
 const grid=by('grid'),keys=by('legend');grid.replaceChildren();keys.replaceChildren();
 if(by('layer').selectedIndex)keys.textContent='Более тёмный цвет соответствует большему числу стираний. Серые сектора не стирались.'+(by('layer').selectedIndex===2?' Логарифмическая шкала.':'');
 else for(const [name,col] of Object.entries(colors)){
  const label=document.createElement('span'),dot=document.createElement('i');dot.style.background=col;label.append(dot,name);keys.append(label);
 }
 maps[by('profile').value].forEach((r,i)=>{
  const el=document.createElement('button');el.textContent=hex(i);el.title=hex(i)+' · '+r['Владелец']+' · '+(by('layer').selectedIndex===2?mixed[i]:wear[i]||0);el.style.background=color(i,r);el.onclick=()=>select(i);grid.append(el);
 });select(by('pick').selectedIndex);
}
for(let i=0;i<256;i++)by('pick').add(new Option(hex(i)));
by('pick').selectedIndex=84;by('pick').onchange=()=>select(by('pick').selectedIndex);
by('profile').onchange=by('layer').onchange=draw;draw();
function calc(){
 const n=+by('more').value,p=+by('presets').value,r=147-8*n-Math.ceil(p/5)-98*by('basic').checked;
 by('nm').textContent=n;by('np').textContent=p;
 by('amount').textContent=(r<0?'Не хватает ':'Свободно ')+(Math.abs(r)*3.75).toLocaleString('ru')+' КиБ · '+Math.abs(r)+' × 3840 Б';
}
for(const x of ['more','presets','basic'])by(x).oninput=calc;calc();
</script></body></html>""")
html = "\n".join(out).replace("<main>", "<main>" + render(read, table))
(here / "report.html").write_text(html + "\n")
