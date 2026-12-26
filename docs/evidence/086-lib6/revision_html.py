# SPDX-License-Identifier: GPL-3.0-only
"""Render the follow-up measurements above the original LIB6 survey."""


def render(read, table):
    memory = read("revision")
    audio = read("revision-audio")
    timing = read("revision-dma16")
    changes = [
        r
        for r in read("revision-delta")
        if r["from"] == "main" and r["passed"] == "False"
    ]
    assert len(changes) == 6 and len(audio) == 46
    pairs = read("revision-heavy-pcm")
    assert len(pairs) == 10 and all(r["matched_A"] == r["D"] for r in pairs)

    def num(value, digits=3):
        return f"{float(value):.{digits}f}".replace(".", ",")

    def label(r):
        return r["stage"] + " · " + r["profile"]

    def profile(r):
        return "Modern" if r["case"].startswith("modern") else "Legacy"

    def stack(r):
        return " / ".join(
            r[k] for k in ("cpu0_irq", "cpu0_user", "cpu1_irq", "cpu1_user")
        )

    out = [
        """<section id="revision"><h2>Первый тест Legacy</h2>
<p class="note"><strong>Начните с двух независимых снимков и проверки на компьютере.</strong>
Запись на единственную педаль пока рискованна. Публичная установка закрыта. На физической педали эта сборка не испытывалась.</p>
<p>Приложение одинаково в обоих пакетах. Штатный переход использует родной SPL и Up6. Независимый вход в ROM нужен при потере штатных путей. После обрыва в момент публикации заголовка настоящий SPL должен запустить сохранённый RAM-сервис. Это пока проверено только на модели его алгоритма.</p>
<p>Для первого перехода нужна проверка холодного продолжения на эквивалентном стенде или испытанный независимый путь восстановления. В комплекте есть матрица десяти маршрутов в <code>docs/LIB6-LEGACY.md</code> и проверка без записи <code>node tools/lib6_preflight.mjs Legacy first.compute-device second.compute-device</code>.</p>
<h3>Что изменилось в восстановлении</h3>""",
        table(
            ["Маршрут", "Модель", "Проверка"],
            [
                ["LIB5 ↔ LIB6", "C + JS", "11 930 обрывов команд Up6 и Down6"],
                ["LIB6 → LIB6", "C + JS", "23 + 52 обрыва на профиль, B → D"],
                ["Восстановление WL82", "Python", "4 × 22 отказа, одна команда 512 Б"],
                ["PRESET BANK", "C", "868 обрывов, 42 на импорте, 17 на сбросе"],
                ["LLFX, NAM и IR", "C", "2 080 обрывов при изменении объектов"],
                ["V20 и V23", "PI32 + C", "Через LIB5, возврат и 7 576 обрывов Stock6"],
            ],
        ),
        """<p>Аварийный клиент проверяет образ с пустыми первыми 512 Б и публикует их одной командой. Потеря ответа требует нового чтения. В UFS7/8 первая страница записывается последней. В Up6 и Down6 остаются две операции на непересекающихся байтах одной страницы. Гарантия при падении питания зависит от конкретной NOR.</p>
</section><section id="resources"><h2>Память после переноса каталога</h2>
<p>main — контрольная пересборка 0.8.3-fix. A — 0.8.5-lib6-proxy, B — исходная LIB6, C — перенос каталога, D — текущий результат. Размеры в байтах.</p>""",
        table(
            [
                "Сборка",
                "Build ID",
                "Приложение",
                "Слот",
                "Свободно физически",
                "Для линковки",
                "OTA",
                "FWSC",
            ],
            [
                [
                    label(r),
                    r["build"],
                    *[
                        int(r[k])
                        for k in (
                            "appBytes",
                            "slotBytes",
                            "paddingBytes",
                            "linkerFreeBytes",
                            "otaBytes",
                            "packageBytes",
                        )
                    ],
                ]
                for r in memory
            ],
        ),
        table(
            [
                "Оба профиля",
                "RAM своб.",
                "BLE своб.",
                "NOINIT своб.",
                "RAMTEXT",
                "Состояния",
                "Банки LLFX",
                "DSP",
            ],
            [
                [
                    r["stage"],
                    *[
                        int(r[k])
                        for k in (
                            "ram",
                            "ble",
                            "noinit",
                            "ramtext",
                            "states",
                            "llfxBanksBytes",
                            "dsp",
                        )
                    ],
                ]
                for r in memory
                if r["profile"] == "Legacy"
            ],
        ),
        """<p>Из B в D непрерывный резерв RAM вырос на 3 248 Б, BLE на 128 Б. Каталог занимает 3 384 Б NOINIT и очищается при старте. В сумме три свободных диапазона сократились на 8 Б с учётом выравнивания. Память DSP и банков LLFX сохранена.</p>
<h3>Шесть превышений в CI относительно main</h3>
<p>Из роста FWSC на 49 343 Б на слот приходится 49 152 Б, на OTA ещё 191 Б. Размер обёртки остался 1 044 Б. Код и данные приложения выросли внутри слота. Лимиты остались нулевыми.</p>""",
        table(
            ["Профиль", "Метрика", "main", "D", "Прирост", "Допуск"],
            [
                [
                    r["profile"],
                    r["metric"],
                    *[
                        num(r[k], 7) if "percent" in r["metric"] else int(r[k])
                        for k in ("base", "head", "increase")
                    ],
                    0,
                ]
                for r in changes
            ],
        ),
        """</section><section id="timing"><h2>Строгий повтор в COMPUMULATOR</h2>
<p>360 МГц, DMA16, 750 IRQ, 12 000 кадров, прогрев 1 500 мс. PCM совпал во всех десяти прогонах. CPU1 отражает время планирования. Стек указан в байтах по выборкам IRQ и user для CPU0, затем CPU1. Это нижняя оценка максимума.</p>""",
        table(
            [
                "Сборка",
                "CPU0 IRQ, %",
                "CPU1, %",
                "Пик, мкс",
                "Запас, мкс",
                "Стек 0 / 1",
            ],
            [
                [
                    label(r),
                    num(r["cpu0_irq_percent"], 7),
                    num(r["cpu1_scheduled_percent"], 6),
                    num(r["irq_peak_us"]),
                    num(r["minimum_slack_us"]),
                    stack(r),
                ]
                for r in timing
            ],
        ),
        """<h3>Пик IRQ при PROBLEMATIK → QUADRAMASCHINE</h3>
<p>Отдельный счётчик интерпретатора измеряет ожидание XIP внутри IRQ на Legacy. Суммарная задержка чтения за весь тест и её вклад в максимальный IRQ различаются. Остаток включает исполнение и прочие задержки модели.</p>""",
        table(
            ["Сборка", "Кадр", "Пик, мкс", "XIP в пике, мкс", "Остаток, мкс"],
            [
                [
                    r["stage"],
                    r["peak_frame"],
                    num(r["irq_us"]),
                    num(r["xip_us"]),
                    num(r["residual_us"]),
                ]
                for r in read("revision-xip")
                if r["case"] == "pq"
            ],
        ),
        """<h3>Звук, переключение и USB Audio</h3>
<p>Сигнал измерен от команды до первого отсчёта выше −60 дБ после снятия маски. На Legacy из A в D паузы сократились со 120,375 до 109,375 мс и со 100,208 до 92,750 мс. В сравнении с B оба перехода стали длиннее примерно на 0,83 мс.</p>
<div class="toolbar">
<label>Профиль <select id="timing-profile"><option>Legacy</option><option>Modern</option></select></label>
<label>Режим <select id="timing-case"><option value="pq">P → Q</option><option value="qp">Q → P</option><option value="p">PROBLEMATIK</option><option value="q">QUADRAMASCHINE</option><option value="read">Диагностика</option><option value="f8">FIXED8</option><option value="usb">USB Audio</option></select></label></div>
<div id="timing-data">""",
        table(
            [
                "Сборка",
                "Режим",
                "Сигнал, мс",
                "Пик, мкс",
                "Запас, мкс",
                "CPU0 IRQ, %",
                "CPU1, %",
                "Пропуски срока",
                "Маска, мс",
                "USB OUT / IN",
                "Стек 0 / 1",
            ],
            [
                [
                    r["stage"] + " · " + profile(r),
                    r["case"].split("-")[1],
                    r["request_to_signal_ms"].replace(".", ",") or "—",
                    num(r["irq_us"]),
                    num(r["min_slack_us"]),
                    num(r["cpu0_irq_pct"]),
                    num(r["cpu1_sched_pct"]),
                    r["misses"],
                    num(r["masked_ms"]),
                    r["usb_out_lost"] + " / " + r["usb_underruns"],
                    stack(r),
                ]
                for r in audio
            ],
        ),
        """</div><p class="small">P означает PROBLEMATIK, Q означает QUADRAMASCHINE. Для C измерены только переходы. Маска при смене графа и потери USB при одновременной смене звука остаются открытыми результатами strict. Цифры не предсказывают поведение реального контроллера.</p>
<details><summary>Тяжёлые цепи Legacy и дополнительные сценарии Modern</summary>""",
        table(
            [
                "Сборка",
                "Сценарий",
                "DMA",
                "Пик, мкс",
                "Запас, мкс",
                "Пропуски срока",
                "Стек 0 / 1",
                "Диагностика",
            ],
            [
                [
                    label(r),
                    r["case"],
                    r["last_dma_frames"],
                    num(r["irq_peak_us"]),
                    num(r["minimum_slack_us"]),
                    r["misses"],
                    stack(r),
                    r["diagnostics"],
                ]
                for r in read("revision-stress")
            ],
        ),
        """</details>
<p>Во всех десяти парах тяжёлых цепей A и D при одинаковом числе обработанных кадров PCM совпал побайтно. При одинаковом времени прогрева восемь пар различались. В D максимальный пик в серии Legacy составил 115,793 мкс. Для Optical Vibe с FIXED8 он вырос на 12,051 мкс. Для сцен Modern получено до 130,464 мкс.</p>
<h3>Редактор и принудительная перегрузка</h3>
<p>Во время игры на каждом профиле получены 133 ответа редактора, все без пропусков срока. В двух других сценариях специальный модуль намеренно превышает срок DMA8. При кратковременной перегрузке автоматика возвращается к DMA8, при постоянной остаётся на DMA16. В B и D по 92 пропуска на каждый такой тест, без новых ошибок DMA16.</p>""",
        table(
            [
                "Сборка",
                "Сценарий",
                "DMA в конце",
                "Ответы",
                "Поздние",
                "Перезаписаны",
                "Пропуски срока",
                "Ошибки DMA8 / 16",
                "Пик, мкс",
            ],
            [
                [
                    label(r),
                    r["case"],
                    r["dma"],
                    r["replies"],
                    r["late"],
                    r["overwritten"],
                    r["misses"],
                    r["faults8"] + " / " + r["faults16"],
                    num(r["irq_peak_us"]),
                ]
                for r in read("revision-live")
            ],
        ),
        """</section>
<script>
function filterTiming(){
  const profile=document.getElementById("timing-profile").value;
  const mode=document.getElementById("timing-case").value;
  for(const row of document.querySelectorAll("#timing-data tbody tr"))
    row.hidden=!row.cells[0].textContent.endsWith(profile)||row.cells[1].textContent!==mode;
}
for(const key of ["timing-profile","timing-case"])document.getElementById(key).onchange=filterTiming;
filterTiming();
</script>
<section id="archive"><h2>Архив первого этапа · 4b63ff3348ca</h2>
<p>Далее приведено исходное исследование LIB6. Обозначения A–E, бюджеты и результаты CI в разделах ниже относятся к первому циклу измерений. Его сборка E соответствует B в повторной проверке. <a href="#revision">Вернуться к текущей сборке</a></p></section>""",
    ]
    return "\n".join(out)
