# Unity VFX Export — текущий прогресс и что осталось сделать

Дата снимка: 2026-12-18  
Ветка: `feature/unity-vfx-export` (только форк `https://github.com/icheremisov/WhiteoutFlakes`, без PR в апстрим `FernandoS27/WhiteoutFlakes`)  
Дизайн-спецификация: [`docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`](specs/2026-12-17-unity-vfx-export-design.md)  
План этапа 1: [`docs/superpowers/plans/2026-12-17-unity-vfx-export-stage1.md`](plans/2026-12-17-unity-vfx-export-stage1.md)  
План этапа 2: [`docs/superpowers/plans/2026-12-17-unity-vfx-export-stage2.md`](plans/2026-12-17-unity-vfx-export-stage2.md)  
План этапа 3: [`docs/superpowers/plans/2026-12-18-unity-vfx-export-stage3.md`](plans/2026-12-18-unity-vfx-export-stage3.md)

---

## 1. Общий статус по этапам

| Этап | Содержание | Статус |
|---|---|---|
| **Этап 1** | Каркас и детерминированная часть: пакет `.wc3fx`, FBX, кости, клипы, слои материалов с гамма-эмуляцией, `Wc3EffectPlayer` и `Release()`, `ScriptedImporter`, тестбед с настройками allstars, C++/Unity тесты и покадровое сравнение (PSNR) | **Завершён** (до коммита `8786a42`) |
| **Этап 2** | Частицы **PE2** на VFX Graph: все режимы смешивания, head/tail/XYQuad, flipbook, squirt, ярусы ёмкости, эталонная симуляция и бюджет, `Wc3EmitterBinder`, пиксельные/траекторные тесты, статистическое сравнение кадров | **Код готов** (`fc72324..` текущий HEAD). Осталось только то, что требует Unity и GPU на Mac: прогон EditMode/PlayMode, съёмка кадров, калибровка порогов `--stats` (раздел 2.1) |
| **Этап 3** | Ленты (Ribbon emitters): экспорт в `.wc3fx` (схема 3), эталон и ярусы, GPU-схема тика на Particle Strip, `Wc3RibbonSource`, импортёр, генератор 24 шаблонов | **Код готов** (`63baa8f..06df550`). Не запускалось в Unity: генерация шаблонов, EditMode/PlayMode, сравнение кадров (раздел 2.4) |
| **Этап 4** | PE1, события (SPN/SPL/UBR/SND как сигналы), пакетный экспорт CLI, прогон реальных эффектов WC3 в тестбеде, калибровка порогов сравнения и бюджета | **Код готов** (`eaf4127..`). Не запускалось в Unity; прогон, реальные эффекты и калибровка бюджета — [`2026-12-18-unity-vfx-export-stage4-handoff.md`](2026-12-18-unity-vfx-export-stage4-handoff.md) |
| **Вне v1 (в репо `allstars`)** | ADR на пакет, подключение, встраивание в `EffectInstance`, LOD, лимиты, якоря, фолбэк без VFX Graph, тюнинг | **Отдельный шаг после v1** |

---

## 2. Детальный прогресс этапа 2 (PE2 на VFX Graph)

### Выполненные задачи

| Задача | Коммиты | Статус и проверки |
|---|---|---|
| План этапа 2 | `fc72324` | Утверждён |
| **Task 1**: Вынос правила фронта squirt (`SquirtEdge`) в чистую функцию без изменения поведения рендерера | `3c5e33b` | **Готово** (ревью чистое). `particle_sim` 29/29, `trace` 10/10 |
| **Task 2**: Экспорт эмиттеров PE2 в `.wc3fx` (schema 2), видимость по часам глобальных последовательностей | `8cd63da`, `8b5d02e` | **Готово** (ревью чистое после 1 раунда правок). `[unity]` 59/59 |
| **Task 3**: Эталонная симуляция PE2 (8 сидов, шаг 1/60), ярусы ёмкости по seed 0, отчёт о бюджете и потерях | `f666c68`, `9fb2c6c` | **Готово** (ревью чистое после 1 раунда правок). `[unity]` 67/67, паритет 11 каталогов локализации |
| **Task 4**: `Wc3Pe2.hlsl` (рождение, движение, время жизни, flipbook, `Wc3ToUnity`) | `c9c9ada`, `650c176` | **Готово** (ревью чистое после 1 раунда правок) |
| **Task 5**: 40 шаблонов `.vfx` и Shader Graph `Wc3Particle` (dev-time генератор), PlayMode/YAML тесты спавна и структуры графов | `d32dd8f`, `e0e767d` | **Готово** (ревью чистое после 1 раунда правок) |
| **Task 6**: Импортёр PE2-эмиттеров как дочерних `VisualEffect`, bump `SupportedSchema` до 2, тесты TRS / JSON / GS-кривых | `69a6e2d`, `a4598f1` | **Готово** (ревью чистое после 1 раунда правок) |
| **Task 7**: `Wc3EmitterBinder` на часах плеера, `Release()` ждёт смерти частиц, сохранение фронта squirt между клипами, отчёт о превышении пула squirt | `4c3ae6f`, `90e5e57` | **Готово** (ревью чистое после 1 раунда правок) |
| **Task 8**: Пиксельные, flipbook и траекторные тесты частиц; фиксы возраста рождения squirt (= 0), целочисленных мс для поз узлов, масштабируемого порога нулевой скорости (`Wc3UnitScale`), прозрачной очереди рендера для не-AlphaKey частиц, очистки игроков при падении ассертов | `4be9ed6`, `532dc24`, `390afab`, `c0c18bd`, `c3e16e2` | **Реализация и тесты готовы** (`PlayMode` 54/54, `EditMode` 35/35, C++ `[unity]` 68/68). Раунд 1 ревью закрыл все 8 замечаний; `c3e16e2` закрыл единственное минорное замечание (утечка player при падении теста) — осталось формально подтвердить `c3e16e2` перед переходом к Task 9 |

---

### 2.1. Облачная сессия 2026-12-18 (без Unity)

Сделано в облачном контейнере Linux: Unity, GPU и данных WC3 там нет, поэтому C# и шаблоны там не запускались.

| Коммит | Что |
|---|---|
| `c72ac86` | Ярусы ёмкости в одном месте (`kCapacityTiers`); бюджет пишет `textures N B (RGBA8, no mips or compression)`; **баг**: при `midTime` вне `[0, 1]` (MDX это допускает) экспорт брал средний ключ цвета/альфы/размера в обрезанной точке, расхождение с рендерером на 959–1000 из 1000 возрастов. Исправлено в `Keys()`, тесты на `midTime = -0.25` и `1.5` |
| `392c4d1` | Тест точной границы фронта squirt `0.02` (минор Task 1) |
| `c4d1f08` | **Task 9**: фикстура `Pe2CompareEffect` (+ C++ тест), `unity_frame_compare.py --stats` (IoU маски покрытия, сетка 4×4, гистограмма яркости 32 корзины, HTML с масками, exit 1), 10 Python-тестов (`ctest -R unity_frame_compare_test`), захват частиц в Play Mode через `Wc3CaptureDriver` (VFX Graph симулирует только в player loop) |
| `7b169c8` | Импортёр: эмиттер с именем, совпадающим с любым дочерним объектом узла (включая узел FBX), получает суффикс `_1` (раньше учитывались только другие эмиттеры). Тесты: цвета всех эмиттеров, ассерт предупреждения о переименовании, коллизия с узлом FBX, `TemplateSpawnTests` чистит эффекты в `UnityTearDown` (миноры Task 5, 6) |
| `8501727` | README пакета: раздел «PE2 particles (Частицы PE2)» |

Проверено в контейнере: C++ `unity_export_test` всё (включая `[unity]`) **71/71**, `particle_sim_test` **30/30**, `particle_trace_test` **10/10**, Python **10/10**, запись фикстур `[.fixtures]` проходит (`Pe2CompareEffect`: пик 42 частицы, ярусы 128 ×2). Синтаксис изменённых `.cs` проверен парсером Roslyn (0 ошибок). **Не проверено**: компиляция C# в Unity, EditMode/PlayMode, `Wc3CaptureDriver`/`Wc3CaptureRunner` в Play Mode, съёмка кадров, калибровка.

Разбор остальных отложенных миноров:
- Task 2, `VisibleCurves` на каждую мс: уже вызывается только если у какого-то эмиттера видимость на часах клипа (`anyOnClip`); поэлементная оценка позы оставлена, она нужна для гейта по костям-предкам. Ветка `Mixed` GS-видимости покрыта тестом `visibility on a global sequence runs on its clock`.
- Task 3: разница `peak` (seed 0 на верхнем уровне, максимум по 8 сидам в последовательностях/эмиттерах) описана в README.
- Task 7: ложноотрицательные случаи `SquirtPeak` и порядок отрисовки частиц (очередь `3000`, AlphaKey `2000`) против прозрачных слоёв FBX (`3000 + rank`) описаны в README в «Known limits».

### 2.2. Что прогнать на Mac (нужны Unity и GPU)

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
cmake --build $WF/build-tests --target unity_export_test particle_sim_test particle_trace_test
$WF/build-tests/tests/unity_export_test "[unity]"          # ожидается 80/80 (с этапом 3)
WC3FX_FIXTURE_DIR=$TB/Assets/Wc3Fixtures $WF/build-tests/tests/unity_export_test "[.fixtures]"
/Users/cheremisov/.unity/bin/unity test $TB --mode EditMode -o /tmp/editmode.xml   # было 35, станет 36
/Users/cheremisov/.unity/bin/unity test $TB --mode PlayMode -o /tmp/playmode.xml   # было 54

# Кадры вьюера (флаги сверить с --help: --export-anim берёт индекс последовательности)
<WhiteoutFlakes exe> $TB/Assets/Wc3Fixtures/Pe2CompareEffect/Pe2CompareEffect.mdx \
  --export-recipe $WF/scripts/unity_frame_compare.ini --export-anim 0 30 /tmp/wc3fx-pe2/viewer
# Кадры Unity: batchmode, но без -nographics и без -quit (раннер сам войдёт в Play Mode и выйдет)
/Applications/Unity/Hub/Editor/<версия>/Unity.app/Contents/MacOS/Unity -batchmode -projectPath $TB \
  -executeMethod Wc3CaptureRunner.Capture -fixture Pe2CompareEffect -seq Stand -fps 30 -out /tmp/wc3fx-pe2/unity
python3 $WF/scripts/unity_frame_compare.py --stats --viewer /tmp/wc3fx-pe2/viewer --unity /tmp/wc3fx-pe2/unity \
  --out /tmp/wc3fx-pe2/report.html
```

(Актуальные команды и интерпретатор Python — в разделе 2.6.) Калибровка: скрипт печатает худшие IoU / цвет / гистограмму и подсказку «худшее × 1.25». Сначала разобрать расхождения по отчёту (маски: белое общее, красное только вьюер, синее только Unity), потом записать пороги в `DEFAULT_MIN_IOU`, `DEFAULT_MAX_COLOR`, `DEFAULT_MAX_HIST` в `scripts/unity_frame_compare.py` с комментарием, на каких данных получены (сейчас там пометка `UNCALIBRATED`). Если есть CASC/MPQ, прогнать 3 реальных эффекта (снаряд, аура, взрыв) тем же путём, ассеты Blizzard не коммитить.

### 2.3. Этап 3 — ленты (облако, 2026-12-18)

| Коммит | Что |
|---|---|
| `63baa8f` | План этапа 3 (R15–R21), уточнения по ходу — в конце плана |
| `53c2575` | `unity_visibility.*`: общая оценка видимости (эмиттеры и ленты) |
| `b30377d` | `unity_ribbons.*`, `unity_ribbon_sim.*`: ленты в `.wc3fx` (схема **3**), эталонная симуляция, ярусы, `ribbonBudget`, строки отчёта; фикстуры и тесты |
| `dc50aec` | `tests/unity_ribbon_eval.h`: C++-зеркало GPU-схемы (CPU-источник + Init/Update) и тесты против `RibbonEmitter`, проверка UV по R17 на всех слотах |
| `407234c` | `Wc3RibbonInit.hlsl`, `Wc3RibbonUpdate.hlsl` (Custom HLSL блоки) |
| `8430cc0` | `Wc3RibbonSource` (тик ≤ 60 Гц, поза, перенос эмиссии, свойства, событие `Wc3Emit`), данные лент, `Wc3EffectPlayer` шагает ленты и ждёт их в `Release()` |
| `1116fc0` | Импортёр: `SupportedSchema = 3`, ленты как дочерние `VisualEffect` (версия импортёра 6); `RibbonImportTests`; фикстура `RibbonEffect` в `[.fixtures]` |
| `06df550` | Генератор `Wc3/Generate Ribbon Templates` (24 шаблона `Ribbon_<mode>_<tier>`), `TemplateTests` для лент |

Проверено в контейнере: C++ `unity_export_test` все **80/80** (3 459 398 проверок), `particle_sim_test` 30/30, `particle_trace_test` 10/10, `[.fixtures]` пишет `RibbonEffect` (ленты `Trail` Add 2×3 и `Wisp` Blend, ярус 128). Синтаксис всех `.cs` пакета и тестбеда — парсер tree-sitter, 0 ошибок. **Не проверено**: компиляция C# и HLSL в Unity, генерация шаблонов, EditMode/PlayMode, кадры.

Что прочитано в исходниках VFX Graph 17.6 и учтено (подробно — в конце плана этапа 3): Initialize полосы раздаёт слоты атомарно, поэтому индекс ребра — `spawnIndexInStrip`; вершина квада полосы строится из `position`, `axisY` и `size`, поэтому блоки пишут центр кромки, ось и высоту; `u` вдоль полосы идёт через `texIndex` в слот `texCoord` (`tilingMode = Custom`).

### 2.4. Что прогнать на Mac для этапа 3

Сначала этап 2 (раздел 2.2): его EditMode/PlayMode ещё ни разу не запускались, и лучше поймать ошибки там до того, как ленты добавят своих.

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
cmake --build $WF/build-tests --target unity_export_test
$WF/build-tests/tests/unity_export_test                       # ожидается 80/80
WC3FX_FIXTURE_DIR=$TB/Assets/Wc3Fixtures $WF/build-tests/tests/unity_export_test "[.fixtures]"   # появится RibbonEffect
# В Unity (тестбед): меню Wc3 > Generate Ribbon Templates -> 24 файла VFX/Ribbon_*.vfx; закоммитить их с .meta
/Users/cheremisov/.unity/bin/unity test $TB --mode EditMode -o /tmp/editmode.xml
/Users/cheremisov/.unity/bin/unity test $TB --mode PlayMode -o /tmp/playmode.xml
```

Новые EditMode-тесты: `RibbonImportTests` (4), в `TemplateTests` — `EveryRibbonTemplateExists`, `RibbonTemplatesExposeTheContract`, `RibbonTemplatesKeepTheirSettings`, `RibbonTemplatesBlendByMode`. PlayMode-тестов лент пока нет (Task 8 плана): их стоит писать после первого живого прогона, по ответам на вопросы ниже.

Открытые вопросы, которые решит только живой прогон:
1. Принимает ли парсер Custom HLSL параметр `int count` и чтение `attributes.spawnIndexInStrip` (если нет: `count` как `float`, индекс — через `spawnIndex − (общее число частиц до события)`).
2. Порождает ли `Simulate(dt, 1)` сразу после `SendEvent` новые рёбра в том же шаге (иначе голова отстаёт на тик).
3. Сжатие полосы, когда мёртвые рёбра стоят в начале (сброс эпохой): Initialize идёт раньше Update, и на один тик в полосе могут оказаться старые и новые рёбра вместе; при нехватке ёмкости — потеря новых.
4. Работает ли `texCoord` при `tilingMode = Custom` и какая кромка получает `uv.y = 1` (если перевёрнута — `swapUV` или знак `axisY` в `Wc3RibbonInit`).
5. Доступен ли `VFXDataParticle.DataType` из сборки генератора (`Unity.VisualEffectGraph.EditorTests` — дружественная, должна видеть internal).

### 2.5. Первая калибровка `--stats` на Mac (2026-12-18) и что исправлено

Прогон на Mac: гейты зелёные (C++ 80/80, `[.fixtures]` 1/1, `particle_sim_test` 30/30, `particle_trace_test` 10/10, EditMode 44/44, PlayMode 54/54), шаблоны лент закоммичены локально (`84882a0`), но `--stats` упал: IoU min 0.000 (#0), цвет max 212.7 (#24), гистограмма max 1.683 (#2), подсказка предлагала невозможные пороги (`--max-color 265.8`, `--max-hist 2.103`, `--min-iou 0.000`).

Причины и исправления:
1. **Сдвиг по времени.** Headless-съёмка вьюера (`CaptureAnimation`, `tools/editor/cli/cli_commands.cpp`) до экспорта тикает документ `kHeadlessWarmupTicks` = 24 раза по 0.016 с: частицы к кадру 0 живут уже 0.384 с. Затем первый кадр экспорта перематывает часы модели на 0 (`ClipDriver::BeginFrame`, `Playlist().Restart(0)`, шаг 0 мс), частицы не трогает; дальше шаг `ClockAtFrame` (33/34 мс при 30 fps). `Wc3CaptureDriver` писал кадр 0 на нулевом времени без частиц. Теперь он повторяет это: 24 `Advance(0.016)` (по одному на Update, каждый — один `Simulate`), затем `Play(seq)` (последовательность снова с 0, частицы остаются), и только потом кадр 0. Параметр раннера `-warmup <тики>` (по умолчанию 24; 0 — старое поведение). Глобальные последовательности при перемотке не сбрасываются (во вьюере сбрасываются); в `Pe2CompareEffect` их нет.
2. **Цвет и гистограмма смешивали покрытие с цветом.** Средний цвет ячейки и гистограмма считались по объединению масок, поэтому там, где частицы есть только с одной стороны, вторая сторона давала фон `0x282828`, и любое расхождение покрытия превращалось в «разницу цвета» 130–210. Теперь каждая сторона усредняется по своим покрытым пикселям: ячейка сравнивается, только если у обеих сторон в ней ≥ 16 пикселей; гистограмма — по своей маске каждой стороны (обе пустые — 0, пустая одна — 2). Покрытие проверяет только IoU.
3. **Подсказка калибровки.** Пороги «худшее × 1.25» теперь обрезаются диапазоном метрики (IoU 0..1, цвет 0..255, гистограмма 0..2), а порог, который пропускает явно разные кадры (min-iou < 0.2, max-color > 128, max-hist > 1.0), не предлагается — вместо него строка «none proposed».
4. **Строка выравнивания.** `--stats` печатает (и пишет в отчёт) сдвиг кадров с лучшим средним IoU: «Unity runs k frame(s) behind/ahead of the viewer». После исправления 1 ожидается «no frame offset» или ±1–2 кадра; если сдвиг больше, время всё ещё расходится, и пороги записывать рано.

Не проверено (нужны Unity и GPU): что `Play(seq)` после прогрева в Play Mode действительно не сбрасывает частицы VFX Graph и что сдвиг ушёл. Остальные возможные источники расхождений после выравнивания: разные случайные частицы (неустранимо, поэтому статистика), эмуляция гаммы при смешивании (отчёт фикстуры: до 73 ступеней у Blend на чёрном фоне), разный размер/альфа частиц.

Вьюер на Mac: в `build-tests/standalone` не оказалось `libvulkan.1.dylib`, бандл не запускался; пришлось пересобрать `WhiteoutFlakesStandalone` и установить свежий бандл в `/tmp/wc3fx-viewer-stage`. Снимать кадры вьюера из этого бандла.

Перезапуск калибровки (после `git pull --rebase`):

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
rm -rf /tmp/wc3fx-pe2/unity /tmp/wc3fx-pe2/report.html /tmp/wc3fx-pe2/report_masks
# Кадры вьюера не меняются, их можно не переснимать (команда та же, что в 2.2, из бандла /tmp/wc3fx-viewer-stage).
/Applications/Unity/Hub/Editor/<версия>/Unity.app/Contents/MacOS/Unity -batchmode -projectPath $TB \
  -executeMethod Wc3CaptureRunner.Capture -fixture Pe2CompareEffect -seq Stand -fps 30 -out /tmp/wc3fx-pe2/unity
python3 $WF/scripts/unity_frame_compare.py --stats --viewer /tmp/wc3fx-pe2/viewer --unity /tmp/wc3fx-pe2/unity \
  --out /tmp/wc3fx-pe2/report.html
```

### 2.6. Второй прогон `--stats` (2026-12-18): время сошлось, цвет по ячейкам — шум выборки

Результат после 2.5: сдвиг кадров 0 (средний IoU 0.779), кадр 0 — 23 739 / 24 295 px, IoU 0.806; IoU min 0.653 (#57). Падали цвет (59/60, max 198.9 на #51) и гистограмма (59/60, max 0.951 на #15); подсказка предложила только `--min-iou 0.566`.

Разбор. Цвет частиц `Pe2CompareEffect` почти целиком задаёт флипбук `Cells` (красный, зелёный, синий, белый), и ячейка выбирается по возрасту: `headInterval {0, 3, 1}` при `time 0.5` проходит 4 ячейки за первую половину жизни, то есть по 0.175 с у Smoke (жизнь 1.4 с) и по 0.125 с у Glow (1.0 с). При 20 + 14 частиц/с в каждой фазе цвета живут 2–4 частицы, а в одной ячейке сетки 4×4 (128×128 px) — одна-три частицы. Какая из них туда попала, решают случайные скорость, широта и разброс, поэтому два разных розыгрыша дают в одной ячейке зелёный против красного (#51) или красный Glow против белого (#15: оранжевый против жёлтого, разница почти вся в G). Порядок ячеек флипбука и цвета по возрасту в Unity проверяет `ParticlePixelTests.FlipbookCellOrder` (PlayMode, проходит), так что сам маппинг не сломан; по таким кадрам ошибку от шума не отличить, и гейт по ячейкам бессмыслен.

Что изменено:
1. **Цвет и гистограмма — на уровне распределения.** Каждая сторона берёт свои покрытые пиксели всего кадра и суммирует их по окну из `2 × --window + 1` кадров (по умолчанию 5 → 11 кадров, 0.37 с при 30 fps); `--max-color` — наибольшая разница каналов средних цветов, `--max-hist` — L1 гистограмм яркости. Покрыто только с одной стороны — 255 / 2. `--window 0` — кадр отдельно. Сетка 4×4 осталась в отчёте как информация. В отчёте и в выводе — средние цвета обеих сторон, по ним видно смещение канала, если оно есть.
2. **Шумовой порог.** `Wc3CaptureRunner -seed N` фиксирует розыгрыш частиц (`resetSeedOnPlay` выключен, `startSeed` от N, `Reinit` перед прогревом). Две съёмки Unity с разными `-seed`, сравнённые между собой, дают разброс, который даёт сам случай; сравнение вьюер–Unity калибруется относительно него.

Калибровка: сначала Unity против Unity (сиды 1 и 2), потом вьюер против Unity (сид 1). Если худшие значения вьюер–Unity не дальше от идеала, чем примерно в 1.5 раза от шумового прогона, это шум: порог = худшее из двух прогонов × 1.25 (для IoU `1 − (1 − худшее) × 1.25`), записать в `DEFAULT_*` с источником. Если заметно хуже шума — это расхождение экспорта, и по средним цветам в отчёте видно, в каком канале. `--min-iou 0.566` по второму прогону уже осмысленный (IoU 0.65–0.88).

Не проверено: `-seed` в Play Mode (что `Reinit` до прогрева ничего не ломает и что два сида дают разные кадры), реальные значения новых метрик.

Python: в системном `python3` на Mac нет numpy и Pillow. Нужен интерпретатор с ними, например отдельное окружение:

```bash
python3 -m venv /tmp/wc3fx-venv && /tmp/wc3fx-venv/bin/pip install numpy pillow
PY=/tmp/wc3fx-venv/bin/python    # или тот Python с numpy, которым уже запускали --stats
```

Перезапуск (после `git pull --rebase`; кадры вьюера прежние):

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
UNITY=/Applications/Unity/Hub/Editor/<версия>/Unity.app/Contents/MacOS/Unity
for s in 1 2; do
  rm -rf /tmp/wc3fx-pe2/unity_s$s
  $UNITY -batchmode -projectPath $TB -executeMethod Wc3CaptureRunner.Capture \
    -fixture Pe2CompareEffect -seq Stand -fps 30 -seed $s -out /tmp/wc3fx-pe2/unity_s$s
done
$PY $WF/scripts/unity_frame_compare.py --stats --viewer /tmp/wc3fx-pe2/unity_s1 --unity /tmp/wc3fx-pe2/unity_s2 \
  --out /tmp/wc3fx-pe2/floor.html                 # шум: Unity против Unity
$PY $WF/scripts/unity_frame_compare.py --stats --viewer /tmp/wc3fx-pe2/viewer --unity /tmp/wc3fx-pe2/unity_s1 \
  --out /tmp/wc3fx-pe2/report.html                # вьюер против Unity
```

## 3. Принятые проектные решения этапа 2 (Rulings R1–R14)

Зафиксированы в ходе реализации, чтобы при продолжении работы не пересматривать принятые контракты:

- **R1**: Ярус ёмкости (`128 / 512 / 2048 / 8192`) выбирается по пиковому числу живых частиц с запасом `1.15`; превышение `8192` попадает в предупреждение отчёта.
- **R2**: `Wc3Sort` не вводится (сортировка VFX output — compile-time). Шаблоны всегда сортируются по дистанции до камеры; для `sortZ=0` + `Blend` экспортёр пишет строку в отчёт о потерях.
- **R3**: `BuildEmitters` принимает `UnityExportOptions`, чтобы набор клипов эмиттеров совпадал с `BakeSequences`.
- **R4**: Схема `.wc3fx` повышена до `2`.
- **R5 / R13**: Строки отчёта о неточной гамма-эмуляции частиц следуют точно тому же правилу, что и слои этапа 1 (те же режимы и оценка `maxAbs8`, §6.9).
- **R6 / R7**: `SimulateReference` учитывает `options` (оставленные клипы), `ReportBudget` принимает `textureBytes`. Экспорт без флага `reference` удаляет устаревший `<stem>.reference.json`.
- **R8**: Ярус ёмкости и `budget.peak` всегда считаются только по `seed 0` (не зависят от флага `reference`); 8 сидов идут только в статистику `reference.json`.
- **R9**: `Wc3Pe2Birth` / `Wc3Pe2Integrate` принимают явный `float dt`.
- **R10**: На стороне Shader Graph перед подключением `Wc3Pe2.hlsl` определяется `WC3_PE2_NO_VFX_ATTRIBUTES`.
- **R11**: `Wc3EmitterBinder` отдаёт полный squirt-залп `(int)rate`. Если пиковое число живых от squirt-залпов превышает размер пула вьюера `(uint)(kPoolHeadroom * rate * lifeSpan)`, экспортёр пишет строку в отчёт о потерях (§6.9).
- **R12**: Фронт squirt **не** сбрасывается при смене последовательности (соответствует поведению рендерера: `pe2State` живёт на актёре между клипами).
- **R14**: Порог «нулевой скорости» для head/tail/XY-quad масштабируется на `unitScale` (`len² < 1e-6 * u²`), передаваемый статическим свойством `Wc3UnitScale` (импортёр v5).

---

## 4. Что осталось сделать

### 4.1. Завершение этапа 2 (PE2)

> **Обновление 2026-12-18 (облако):** пункты 1–3 и README из пункта 4 закрыты кодом (раздел 2.1). Открыто только то, что требует Unity: гейты EditMode/PlayMode, съёмка кадров, калибровка `--stats`, реальные эффекты (раздел 2.2). Список ниже оставлен как история.

1. **Закрыть Task 8**: быстро проверить коммит `c3e16e2` (очистка player в `try/finally` в `ParticleMotionTests.cs` и `ParticlePixelTests.cs`).
2. **Task 9 — Статистическое сравнение кадров (`--stats`)**:
   - Добавить фикстуру `Pe2CompareEffect` в `tests/unity_export_fixtures.h` (камера, эмиттеры Blend + Additive + head/tail с flipbook, движущийся узел).
   - Обновить `unity/Wc3EffectsTestbed/Assets/Editor/Wc3CaptureRunner.cs`: шаг через binder и поддержка `Pe2CompareEffect`.
   - Добавить режим `--stats` в `scripts/unity_frame_compare.py` (IoU масок покрытия относительно фона `0x282828` с порогом `6/255`, средний цвет по сетке 4×4, L1-расстояние гистограмм яркости на 32 корзины, HTML-отчёт с парами кадров и масками, exit code 1 при нарушении порогов). Режим этапа 1 (PSNR) не менять.
   - Снять кадры вьюера и Unity, разобрать расхождения, откалибровать и зафиксировать пороги (`худшее × 1.25`).
   - Если локально доступны данные WC3 (CASC/MPQ), прогнать 3 реальных эффекта (снаряд, аура, взрыв) без коммита ассетов Blizzard.
   - Визуально проверить HTML-отчёт и закоммитить (`Unity: statistical frame comparison for particles`).
3. **Финальное ревью всей ветки этапа 2** — разобрать отложенные минорные замечания из задач 1–8:
   - **Порядок отрисовки частиц и прозрачных слоёв FBX**: сейчас задаётся очередью рендера (`3000` против `3000 + rank`), а не правилом WC3 — описать в документации / отчёте о потерях.
   - Task 1: тест squirt не фиксирует точную границу `0.02`.
   - Task 2: `VisibleCurves` вызывает `Evaluate` на каждую мс даже при отсутствии трека видимости; `midTime` вне `[0, 1]` не покрыт тестом; тест GS-видимости не проверяет ветку `Mixed` (отдельно можно предложить аппроксимацию GS-видимости для `Mixed`).
   - Task 3: список ярусов продублирован в `unity_particle_sim.cpp` и `unity_emitters.cpp`, литерал `"8192"` в отчёте; `textureBytes` — оценка RGBA8 без мипов/сжатия (явно пометить); различие top-level `peak` (seed 0) и per-sequence/emitter `peak` (8-seed max) в `reference.json` не задокументировано.
   - Task 5: `SquirtSpawnsItsCount` утекает `vfx`-объект при падении ассерта.
   - Task 6: цвета проверяются только на emitter 0; предупреждение о дублировании имени не ассертится; коллизия имени эмиттера с дочерним узлом FBX не проверяется.
   - Task 7: ложноотрицательные случаи `SquirtPeak` (`lifeSpan > 2*clip`, GS-управляемый `rate`, перенос фронта между клипами, видимость).
4. **Финализация этапа 2**:
   - Прогнать все гейты: `unity_export_test "[unity]"`, `particle_sim_test`, `particle_trace_test`, Unity `EditMode` + `PlayMode`, PSNR этапа 1 на `CompareEffect`, `--stats` на `Pe2CompareEffect`.
   - Обновить `unity/com.icheremisov.wc3-effects/README.md`: раздел **«Частицы PE2»** (что поддержано, ярусы, бюджет, известные ограничения: ГСЧ не побитовый, Mod2X требует HDR-камеру; заметки про регенерацию шаблонов с переписыванием `fileID` и регенерацию фикстур через `unity_export_test "[.fixtures]"` с `WC3FX_FIXTURE_DIR`).
   - Запушить в `fork` (`git push fork feature/unity-vfx-export`). В облачной копии remote форка называется `origin`; перед push проверять `git remote -v`.

### 4.2. Следующие этапы (по спецификации)

- **Этап 3 — Ленты (Ribbon emitters)**: код готов (раздел 2.3). Осталось на Mac: генерация шаблонов, EditMode, PlayMode-тесты лент (Task 8 плана), сравнение кадров с вьюером и раздел 2.4.
- **Этап 4 — PE1, события, пакетный экспорт CLI**:
  - C#-спавнер для PE1 (модельные частицы);
  - перенос событий SPN/SPL/UBR/SND как сигналов;
  - пакетный экспорт через CLI;
  - прогон набора реальных эффектов WC3 в тестбеде, калибровка порогов сравнения и бюджета.
- **Отдельно в `allstars`**: ADR на пакет, подключение, интеграция с `EffectInstance`, LOD, лимиты, якоря, фолбэк для устройств без VFX Graph, тюнинг.

---

## 5. Команды для сборки и проверки

```bash
# C++ тесты (использовать прогретую папку build-tests, не переконфигурировать с нуля)
cmake --build /Volumes/Storage/Projects/WhiteoutFlakes/build-tests --target unity_export_test particle_sim_test particle_trace_test
/Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/unity_export_test "[unity]"
/Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/particle_sim_test
/Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/particle_trace_test

# Регенерация Unity-фикстур (папка Assets/Wc3Fixtures в .gitignore)
WC3FX_FIXTURE_DIR=/Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed/Assets/Wc3Fixtures \
  /Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/unity_export_test "[.fixtures]"

# Unity EditMode и PlayMode тесты (нужен GPU, без -nographics)
/Users/cheremisov/.unity/bin/unity test /Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed --mode EditMode -o /tmp/editmode.xml
/Users/cheremisov/.unity/bin/unity test /Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed --mode PlayMode -o /tmp/playmode.xml
```

### Обязательные ограничения
- Пушить **только** в remote `fork` (`https://github.com/icheremisov/WhiteoutFlakes.git`), ветка `feature/unity-vfx-export`. **Никогда** `git push origin`, без PR в апстрим.
- Коммиты без атрибуции (`Co-Authored-By`, `Generated with ...`), файлы добавлять явно по путям.
- Не коммитить ассеты Blizzard, секреты и файлы из `allstars`.
- Не модифицировать субмодуль `WhiteoutLib`.
