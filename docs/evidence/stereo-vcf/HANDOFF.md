# STEREO VCF · передача разработки

Продолжайте в `handoff/stereo-vcf-20261228`. Зафиксированная реализация v1 и исходная точка для сравнения — коммит [`f1202415ac153c9197f6cff5b8a55127d5aea696`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/f1202415ac153c9197f6cff5b8a55127d5aea696), выпущенный в [PR #48](https://github.com/alexknip-volgastimme/compute-blackbox/pull/48). Ветку передачи используйте для продолжения экспериментов. [Активная библиотека MOD](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Выпущенный LLFX](https://alexknip-volgastimme.github.io/compute-blackbox/modules/pedal-effects-v1/stereo-vcf.llfx)

Точный коммит рабочего снимка для продолжения — [`b9a25f9994f10141536b0a4af78cd6ecf3bda775`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/b9a25f9994f10141536b0a4af78cd6ecf3bda775). Он содержит исходники, стенды и архивы. Коммит поверх него фиксирует эту ссылку в HANDOFF.

## Актуальное ТЗ

Универсальный музыкальный stereo-to-stereo VCF в MOD с выраженным управляемым резонансом, независимыми ENV и LFO, минимальным CPU и без алгоритмической задержки. Основные регуляторы и MORE идут в заданном порядке.

| Страница | Регулятор | Контракт |
|---|---|---|
| Основная | CUTOFF | 20 Гц–20 кГц, логарифмически |
| Основная | RES | 0–100 |
| Основная | ENV | −100…+100, по умолчанию 0. Повышение входного уровня открывает фильтр при положительном ENV и закрывает при отрицательном |
| Основная | TYPE | LP24, LP12, BP, HP в этом порядке |
| MORE | LFO DEPTH | 0–100, по умолчанию 0 |
| MORE | LFO RATE | Свободная частота или деление темпа COMPUTE |
| MORE | LFO TYPE | TRI, восходящий SAW, нисходящий INV SAW, S&H со ступенями и RANDOM с плавной интерполяцией. Все пять форм поддерживают оба режима частоты |
| MORE | WIDTH | 0–100 соответствует 0–180°. При нуле модуляция L/R одинакова, включая случайные формы |
| MORE | DRY MIX | 0–200, по умолчанию 0 |
| MORE | FILTER LEVEL | 0–200, по умолчанию 100 |

DRY MIX и FILTER LEVEL задают независимые линейные множители. 0 глушит свой тракт, 100 даёт unity, 200 даёт удвоение амплитуды (+6,02 дБ до насыщения графа). Формула `OUT = DRY * (DRY MIX / 100) + FILTERED * (FILTER LEVEL / 100)`. Дополнительные регуляторы не требуются. Порядок и представление хранятся в JSON. SYNC использует штатный SETUP. В MORE в одной позиции виден либо свободный LFO RATE, либо деление. Оба значения сохраняются независимо.

Обрабатывать 48 кГц на CPU0. Использовать устойчивый TPT SVF или эквивалент. LP24 считает два каскада. LP12, BP и HP считают один. Нужны мягкая нелинейность резонансного сигнала и плавные изменения параметров. ENV и LFO независимо суммируются в логарифмической частоте. ENV использует общую огибающую только от RAW INPUT, независимо от позиции в цепи. При нулевых ENV или LFO DEPTH соответствующая модуляция перестаёт влиять на звук. Для S&H и RANDOM WIDTH сдвигает общую случайную последовательность по фазе. FFT, большие буферы и CPU1 не используются.

Приёмка покрывает АЧХ всех типов при разных RES, крайние значения, RAW INPUT, все формы и темп, стереоразнос, независимость уровней, CPU, SRAM, размер, задержку, MINIMAL DMA8 и FIXED8 при 360 МГц. Итоговый проверенный пакет публикуется через штатный процесс COMPUTE. Незавершённые эксперименты остаются в отдельной ветке.

## Реализация v1

- [DSP](../../../modules/pedal-effects/stereo-vcf.c) использует два отдельных стереоканала TPT с общей огибающей. Коэффициенты обновляются с частотой 3 кГц и интерполируются каждые 16 кадров независимо от размера DMA. В LP24 резонанс распределяется по двум каскадам. При максимальном RES предел Q составляет 10 у одиночной секции и √10 на секцию у LP24. Мягкое колено резонансного выхода начинается при −6,02 dBFS. Смена TYPE плавно гасит и возвращает фильтрованный тракт.
- Оба канала RAW PCM24 перед цепью дают общий максимум по модулю. Attack 5 мс, release 110 мс. Максимальная глубина ENV составляет ±6 октав до преобразования уровня и ограничения диапазона. Без указателя RAW огибающая получает тишину.
- Свободный LFO 0,02–20 Гц, по умолчанию около 0,63 Гц. SYNC берёт BPM от хоста и деление 1–18 из SDK, включая триоли и пунктир. По умолчанию SYNC выключен и сохранено 1/4. Это синхронизация частоты. Фаза продолжает идти при смене BPM. S&H и RANDOM используют общие предыдущий, текущий и следующий узлы. Правый канал отстаёт до половины цикла.
- Заводские CUTOFF ≈1262 Гц, RES 30, TYPE LP24, форма TRI, WIDTH 0. После окончания перехода при нулевых ENV и LFO DEPTH управление выполняет только необходимую работу, сохраняя ход фазы.
- [Манифест](../../../modules/pedal-effects/stereo-vcf.json) фиксирует ID `0x53564346`, версию 1, ABI 1.6, стабильные координаты, графовый headroom и нулевую объявленную задержку. [UI4 JSON](../../../modules/pedal-effects/stereo-vcf.ui.json) фиксирует порядок и видимость. Дескриптор ограничен 11 символами, поэтому на педали и в редакторе видно `FILTER LVL`. Минимальная версия COMPUTE для пакета 0.9.0. Стенд использует опубликованную 0.9.6. STEREO VCF распространяется отдельно из активной библиотеки.

## История и материалы

| Ревизия | Что сохранено |
|---|---|
| [`9ca1d3c`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/9ca1d3ceeb62feaf1ef4787af67025e3c14ffb09) | Первая реализация TPT, логарифмической ENV и стерео LFO. Начальный пакет и шесть strict-отчётов в [pi32-initial.zip](pi32-initial.zip), 5092 байта LLFX. [CI](https://github.com/alexknip-volgastimme/compute-blackbox/actions/runs/52299977431) |
| [`402b08b`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/402b08b4d7d69f2cb1f44d36a8266ca159366b57) | Выпущенный DSP из `1efc277`, быстрый путь без модуляции, десятые доли герца внизу шкалы, точная RAW PCM-проверка и захват при открытом фильтре с DRY=0. Пакет и восемь strict-отчётов в [pi32-v1.zip](pi32-v1.zip). [CI](https://github.com/alexknip-volgastimme/compute-blackbox/actions/runs/52300640423) |
| [`5de2b8d`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/5de2b8d28bda9f305c3f08d7ee47ccce80cfed3d) | Пакет и каталог до squash merge. [Engineering checks](https://github.com/alexknip-volgastimme/compute-blackbox/actions/runs/52301103502) |

Git-история раннего DSP включена в ветку передачи. Сверка локальных рабочих копий не обнаружила незакоммиченных или неотслеживаемых изменений в исходниках и других самостоятельных вариантов DSP. Локальный сценарий проверки редактора перенесён в [тест Playwright](../../../tests/stereo_vcf_editor.py). Обе локальные копии релизного LLFX побайтно совпали с [пакетом в каталоге](../../../web/modules/pedal-effects-v1/stereo-vcf.llfx). Локальные DLL, PDB, импортная библиотека Zig, кэши и виртуальные окружения остаются на диске. Хостовый тест компилирует тот же C в Linux из чистого checkout.

## Результаты и открытые вопросы

- 60 точек АЧХ для RES 0, 50, 100 и четырёх типов. При CUTOFF ≈1262 Гц и RES 100 усиление около частоты настройки составило +20 дБ при малом сигнале. [Исторический CSV](v1-response.csv) содержит значения с округлением из журнала CI.
- [Аудиотест](../../../tests/stereo_vcf.py) проверяет совпадение host и PI32 PCM с RAW на DMA8/16. Покрыты полярность и сумма ENV/LFO, RAW из обоих каналов, отсутствие зависимости ENV от локального PCM, все формы и 18 делений, сохранение стерео, линейная сумма уровней, сброс и хвост при крайних настройках. В серии с модуляцией PI32 потребовал в среднем 1816 инструкций на DMA8 у LP24 и 1469–1499 у остальных режимов. Пики 2157 и 1815–1833 соответственно.
- [Strict-тест](../../../tests/stereo_vcf_strict.py) фиксирует 360 МГц, Legacy 0.9.6, 12 000 кадров, 1500 мс прогрева и стандартный импульс с затухающим сигналом, генерируемый [стендом](../../../tools/compumulator/pcm.py). MINIMAL выбрал 8, FIXED8 удержал 8. Без пропусков, опозданий, перезаписей. CPU0 IRQ 3,33% у пустой цепи, 7,78–7,80% на заводском пресете, 8,47% c активной модуляцией. Пик IRQ 18,97 мкс или ниже, минимальный запас 147,69 мкс.
- Пакет v1 и его загруженный образ занимают 5340 байт. Состояние одного экземпляра по заголовку — 212 байт. В отчётах выпущенной прошивки без ELF нет замера живого состояния. Размер файла, резидентный образ и состояние приведены отдельно.
- Первый отсчёт wet при открытом фильтре получен в том же кадре, что у пустой цепи. В strict порог импульса сработал на кадре 16 в обоих случаях. При заводском LP24 порог сработал на кадре 19 из-за формы импульсного отклика. Буферная задержка 0 кадров.
- Физическая педаль и прослушивание ещё не проверены. Измерения 360 МГц относятся к эмуляции Legacy с одиночным модулем. Modern и цепи с другими нагруженными модулями можно проверить при следующей задаче. Если меняете DSP, сохраните сравнение с v1 на том же входе и прошивке. Если меняете UI, перепроверьте свободную частоту, SYNC, порядок и сохранение пресетов. Новую версию в библиотеку публикуйте только по отдельному согласованию.

SHA-256 пакета v1 `ab3e143bfd6b34e755f6f4324b585cac56716408b531874d80e584f4b512a54b`. Пакет и описание контролов v1 подтверждены на GitHub Pages. [Публикация](https://github.com/alexknip-volgastimme/compute-blackbox/actions/runs/52301605667)

## Чистый Linux checkout

Работайте из корня репозитория в Linux x86_64. Используйте Git, Python 3.12 с venv, GNU Make, Clang, curl, xz, Node 22.24.0, Cargo/Rust 1.97.1 и rustup. Первый запуск требует доступа к GitHub, серверу JieLi, crates.io и при проверке редактора к PyPI и CDN Playwright. [Скрипт SDK](../../../tools/setup-toolchain.sh) скачивает JieLi `20260730.1` с проверкой SHA-256 `a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd`. COMPUMULATOR собирает [fm1-emu по закреплённому SHA](../../../tools/compumulator/build.py) и [Cargo.lock](../../../tools/compumulator/Cargo.lock). Исходный CI v1 использовал образ Ubuntu 26.04, а workflow передачи фиксирует Ubuntu 24.04 и записывает фактические версии.

```sh
git clone --branch handoff/stereo-vcf-20261228 https://github.com/alexknip-volgastimme/compute-blackbox.git
cd compute-blackbox
git rev-parse HEAD

export CC=clang
export RUSTUP_TOOLCHAIN=1.97.1
rustup toolchain install "$RUSTUP_TOOLCHAIN" --profile minimal
JIELI_DEST="$PWD/build/jieli" sh tools/setup-toolchain.sh
export JIELI_TOOLCHAIN="$PWD/build/jieli/toolchain"
fx=build/modules/pedal-effects/stereo-vcf.llfx
fw=web/firmware/0.9.6/COMPUTE-0.9.6-Legacy-BlackBox.fwsc
make "$fx"
sha256sum "$fx" "$fw"
python3 tests/stereo_vcf.py "$fx" --response-csv build/stereo-vcf/response.csv
python3 docs/evidence/stereo-vcf/plot_response.py build/stereo-vcf/response.csv build/stereo-vcf/response.svg
python3 tests/stereo_vcf_strict.py "$fw" "$fx" --out build/stereo-vcf/v1
```

[Workflow передачи](../../../.github/workflows/stereo-vcf-check.yml) также запускает штатный `agent_checks.py` на путях модуля, сверку с опубликованным LLFX при неизменных исходниках, проверку каталога и браузерный тест. Для отдельного запуска редактора:

```sh
python3 -m venv build/stereo-vcf-venv
build/stereo-vcf-venv/bin/python -m pip install playwright==1.62.0
build/stereo-vcf-venv/bin/python -m playwright install --with-deps chromium
build/stereo-vcf-venv/bin/python tests/stereo_vcf_editor.py
```

Для сравнения эксперимента сохраните вывод под другим `--out`, например `build/stereo-vcf/candidate`. При необходимости выгрузите АЧХ в отдельный CSV. Сравнивайте одинаковые режим и пресет. Для проверки границ графа используйте исходные WAV из свежих прогонов. Архивы исходного CI содержат пакет и полные `report.json`. Они не содержат WAV, но детерминированный вход и выход воспроизводятся стендом.

```sh
python3 tests/stereo_vcf_strict.py "$fw" "$fx" --out build/stereo-vcf/candidate
tools/compumulator.sh compare \
  build/stereo-vcf/v1/minimal-mod/report.json \
  build/stereo-vcf/candidate/minimal-mod/report.json
tools/compumulator.sh compare \
  build/stereo-vcf/v1/8-mod/report.json \
  build/stereo-vcf/candidate/8-mod/report.json
```

При переносе стенда параметры сценария сохранились. Путь пакета передаётся через `--module`, поэтому JSON сценария и его SHA-256 теперь не зависят от абсолютного пути checkout. Исторический SHA-256 сценария в ZIP учитывает путь старого runner.
