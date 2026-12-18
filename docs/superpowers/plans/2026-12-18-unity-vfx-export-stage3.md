# Экспорт эффектов WC3 в Unity — план реализации, этап 3 (ленты)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ribbon emitters классического MDX экспортируются в пакет эффекта и проигрываются в Unity на VFX Graph (Particle Strip). Поддерживаются:
- все режимы смешивания слоя 0 материала ленты;
- анимированные above/below/alpha/color/видимость/слот текстуры;
- сетка текстуры rows × columns (транспонированная, как у WC3);
- гравитация;
- ярусы ёмкости.

Точность доказывают:
- C++-тесты кривых против `MdxModelAdapter::Evaluate(...).ribbonStates`;
- C++-зеркало алгоритма шаблона (`tests/unity_ribbon_eval.h`), сверенное с настоящим `renderer::ribbon::RibbonEmitter` ребро в ребро;
- эталон CPU-симуляции ленты в `<stem>.reference.json` и строки бюджета;
- Unity-тесты против эталона (на Mac).

**Architecture:**
- C++:
  - модуль `unity_ribbons` пишет в `.wc3fx` массив `ribbons` (статика + кривые по клипам и глобальным последовательностям);
  - эталон: настоящий `RibbonEmitter` (`DescFromWc3Config` + `ToRibbonState`) на 60 шагах в секунду, его пик рёбер задаёт ярус;
  - параметры кадра — из `MdxModelAdapter::Evaluate`, формулы рендерера не копируются (кривые — через `BakeScalar`/`BakeVector`/`BakeStep` этапа 1, как у PE2).
- Unity:
  - шаблоны `Ribbon_<mode>_<tier>.vfx` (Particle Strip, одна лента = одна полоса) создаёт dev-time генератор тестбеда и коммитит в пакет;
  - фрагмент — существующий Shader Graph `Wc3Particle` (без новой графы, см. R17);
  - импортёр вешает на узел `VisualEffect` и `Wc3RibbonSource`;
  - `Wc3RibbonSource` на часах `Wc3EffectPlayer` считает позу узла, перенос эмиссии и шлёт одно событие рождения на тик; рождение рёбер, их движение и отмирание — в HLSL.
- Формулы ленты на GPU живут в одном HLSL-файле `Wc3Ribbon.hlsl`. Его C++-зеркало сверяется с `RibbonEmitter::Edges()`.

**Tech Stack:** как у этапа 2 (C++20/CMake/Catch2; Unity 6000.6.7f1, URP/VFX Graph/Shader Graph 17.6.0, UTF 1.8.0; Python 3 с numpy и Pillow).

**Spec:** `docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`, §8 этап 3 («Ленты.») и §6.7. Нужные разделы: §5.3 (`Wc3RibbonSource`), §6.7, §6.9–§6.11, §7. PE1, события, пакетный CLI и калибровка — этап 4.

**Предусловие (важно):** этап 2 написан в облаке и ещё ни разу не запускался в Unity. До Task 6–9 этого плана на Mac нужно прогнать EditMode/PlayMode этапа 2 (команды — `docs/superpowers/2026-12-18-unity-vfx-export-status.md`, §2.2) и починить то, что упадёт: ленты переиспользуют генератор, `Wc3Particle`, импортёр и плеер этапа 2, и ошибки там умножатся.

## Global Constraints

- Все ограничения этапов 1 и 2 действуют без изменений:
  - форк, ветка `feature/unity-vfx-export`, никогда upstream, без PR;
  - коммиты без атрибуции, файлы явно по путям, `git diff --cached --stat` перед коммитом;
  - новые файлы — в списки CMake, строки UI — во все 11 каталогов;
  - модели только синтетические, allstars и Blizzard-ассеты не трогаются, субмодуль `WhiteoutLib` не меняется;
  - внутренний API VFX Graph/Shader Graph — только в генераторе тестбеда (`Unity.VisualEffectGraph.EditorTests`); импортёр и рантайм — только публичный API.
- Рендерер не меняется. Выносов в этом этапе нет: экспортёр зовёт `RibbonEmitter`, `DescFromWc3Config`, `ToRibbonState`, `AdvanceEmissionCarry` как чёрный ящик.
- Параметры кадра ленты проверяются против `MdxModelAdapter::Evaluate(PoseRequest::OneClip(...)).ribbonStates[i]` в каждой миллисекунде окна.
- Версия схемы `.wc3fx` поднимается до 3; импортёр принимает 2 и 3 (у 2 просто нет лент).
- Имена свойств шаблона ленты фиксированы и общие для генератора, импортёра и `Wc3RibbonSource`:
  - статические (импортёр): `Wc3Texture`, `Wc3FlipBook` (Vector2 **(rows, cols)** — порядок обратный PE2, см. R17), `Wc3GammaB`, `Wc3Life` (`max(lifespan, 0.25)`), `Wc3Gravity` (`gravity · unitScale`, метры Unity/с²);
  - живые (каждый тик): `Wc3PrevPos`, `Wc3CurrPos`, `Wc3PrevDir`, `Wc3CurrDir`, `Wc3PrevUp`, `Wc3CurrUp` (Vector3, мир Unity), `Wc3Above`, `Wc3Below` (метры), `Wc3Dt`, `Wc3CarryAtEntry`, `Wc3OoSpan`, `Wc3Count` (int, число промежуточных рёбер тика), `Wc3Step` (номер тика), `Wc3Epoch` (номер сброса), `Wc3Rgb` (Vector3, гамма WC3), `Wc3Alpha` (0 при невидимости, R20), `Wc3Cell` (`slotCol · rows + slotRow`);
  - `Wc3Mode` не выставляется наружу: это константа шаблона (режим зашит в материал `Ribbon_<mode>_<tier>`);
  - событие `Wc3Emit` с атрибутом `spawnCount = count + 1`.

## Rulings (продолжают R1–R14 этапа 2)

- **R15. Тик ленты не чаще 60 Гц.** Голова ленты WC3 добавляется каждый тик, поэтому число рёбер зависит от частоты кадров. `Wc3RibbonSource` копит время плеера и делает тики по `1/60` (остаток переносится), а при `dt ≥ 1/60` — один тик на кадр с настоящим `dt` (клэмп `[0, 0.5]`, как `ClampDeltaTime`). Эталон гоняется на том же `1/60`, ёмкость считается под него.
- **R16. Ёмкость.** `need = 1.15 · max(peakRef, (rate + 60) · max(lifespan, 0.25) + 2)`; ярусы те же `128/512/2048/8192`. Выше 8192 — строка отчёта, как у PE2.
- **R17. Фрагмент ленты — Shader Graph `Wc3Particle` этапа 2.** Сетка WC3-ленты транспонирована (`u` делится на rows, `v` на cols). Если передать `Wc3FlipBook = (rows, cols)`, `Wc3Cell = slotCol · rows + slotRow`, `uv.x = age / life`, `uv.y = 1` на верхней кромке и `0` на нижней, формула `Wc3ParticleFrag` даёт ровно `texL + cellU · age/life` и `texT`/`texB` ленты WC3 (вывод — в Task 4, проверка — C++-тест на всех слотах 4×4). Новой Shader Graph нет.
- **R18. Режимы.** Режим ленты — `bls::FromMdxLayer(layer0.filterMode, …).alpha`: `Opaque`, `AlphaKey`, `Blend`, `Add` (Additive и AddAlpha дают один `SrcAlpha One`), `Modulate`, `Mod2X`. `Wc3Mode` как у PE2 (0 Blend, 1 Additive, 2 AlphaKey, 3 Modulate, 4 Mod2X); `Opaque` — материал без смешивания с записью глубины и режимом 0; отличие (отсечение `a < 4/255`) — строка отчёта. Смешанные режимы получают строку гамма-ошибки по правилу R5/R13. Ленты всегда unlit (рендерер ставит `kDisableLighting`), строки про освещение нет.
- **R19. Порядок тика на GPU** повторяет `TickWc3`: Prep → Retire → Emit → Move.
  - Prep и перенос эмиссии — на CPU (`Wc3RibbonSource`, порт `AdvanceEmissionCarry` и позы, сверяется зеркалом); при `dt ≥ life` — `Wc3Epoch++`, событие не шлётся, `dt = 0`.
  - Retire и Move — в Update-контексте: ребро с `epoch ≠ Wc3Epoch` или `age ≥ life − dt` умирает; иначе, если оно родилось не в этом тике головой, `z -= g·dt² + 2g·age·dt` (в Unity — по оси Y), `age += dt`.
  - Emit — в Initialize (индекс — `spawnIndexInStrip`, см. «Уточнения» ниже): `spawnIndex < count` → промежуточное ребро с `t = Fraction(spawnIndex + 1)`, `age = −dt·t`; `spawnIndex == count` → голова, `age = 0`, помечается «голова тика `Wc3Step`» и в тике рождения не движется.
  - Порядок частиц в полосе — порядок рождения, как `edges_` у WC3. Отмирают они только с хвоста (возраст монотонен вдоль ленты), поэтому дыр в полосе нет; сброс эпохой убивает всю полосу сразу.
  - Что делать, если VFX не прогоняет Update для частиц в кадре их рождения, решает тест Task 8; зеркало написано так, что результат одинаков в обоих случаях (пометка тика рождения, а не допущение).
- **R20. Видимость.** `visibility ≤ 0` → нет эмиссии и головы (как `ShouldEmit`), рёбра продолжают стареть и падать; вывод прячет полосу (`size = 0`), как `BuildStrip`.
- **R21. Масштаб эффекта.** Ширина ленты (`above/below`) задаётся в метрах Unity без учёта масштаба корня эффекта, как и PE2 в мировом пространстве. Масштабирование эффекта в allstars — вопрос интеграции, в отчёт не пишется.

## Review Focus

- Зеркало `unity_ribbon_eval.h` транскрибирует HLSL/C# построчно; расхождение зеркала и шаблона — главный риск. Ревью сверяет три текста рядом.
- Порядок Retire/Emit/Move и отрицательный начальный возраст — самые частые ошибки.
- Ось «вверх» ленты: WC3 `+Y` узла → Unity `−X` узла (карта осей этапа 1); направление — WC3 `+Z` → Unity `+Y`. Тест на повёрнутом узле обязателен.
- Кривые: `restOf` (ключи в другом клипе → 0, у цвета — чёрный), BGR цвета, ступенчатый слот.

## Структура файлов

| Файл | Что |
|---|---|
| `tools/editor/export/unity/unity_ribbons.h/.cpp` | `BuildRibbons`, `RibbonCapacityNeed`, `RibbonTemplate`, `RibbonsJson` |
| `tools/editor/export/unity/unity_ribbon_sim.h/.cpp` | `SimulateRibbonReference`, `AssignRibbonTiers`, `RibbonReferenceJson`, строки бюджета |
| `tools/editor/export/unity/unity_export.cpp` | схема 3, `ribbons`, эталон, отчёт |
| `CMakeLists.txt` | два новых `.cpp` в `WhiteoutFlakesConvert` |
| `tests/unity_ribbon_eval.h` | C++-зеркало `Wc3Ribbon.hlsl` + `Wc3RibbonSource` |
| `tests/unity_export_fixtures.h` | синтетические модели с лентами |
| `tests/unity_export_test.cpp` | тесты `[unity][ribbon]` |
| `unity/com.icheremisov.wc3-effects/Shaders/Wc3Ribbon.hlsl` | Initialize/Update/Output ленты |
| `unity/com.icheremisov.wc3-effects/Runtime/Wc3RibbonSource.cs` | поза, перенос, тики 60 Гц, событие |
| `unity/com.icheremisov.wc3-effects/Runtime/Wc3EffectData.cs`, `Editor/Wc3EffectJson.cs`, `Editor/Wc3EffectImporter.cs` | `RibbonData`, схема 3, создание лент |
| `unity/com.icheremisov.wc3-effects/Runtime/Wc3EffectPlayer.cs` | шаг лент на часах плеера |
| `unity/Wc3EffectsTestbed/Assets/Wc3TemplateGen/Editor/Wc3TemplateGen.cs` | `WriteRibbonGraph`, 6 режимов × 4 яруса |
| `unity/com.icheremisov.wc3-effects/VFX/Ribbon_*.vfx` | сгенерированные шаблоны (на Mac) |
| `unity/com.icheremisov.wc3-effects/Tests/Editor/RibbonImportTests.cs`, `Tests/Runtime/RibbonTests.cs` | Unity-тесты |
| `unity/com.icheremisov.wc3-effects/README.md` | раздел «Ленты» |

## Что делается в облаке и что на Mac

- Облако (нет Unity, нет CASC/MPQ): Task 1–4 целиком с прогоном C++-тестов; Task 5–7 — код C#/HLSL с проверкой синтаксиса; тексты тестов Task 8.
- Mac: генерация шаблонов (Task 7, шаг 3), EditMode/PlayMode, сравнение с вьюером (Task 8–9), калибровка на реальных моделях (этап 4).

---

### Task 1: Ленты в `.wc3fx` — статика и кривые

**Files:** `unity_ribbons.h/.cpp`, `CMakeLists.txt`, `tests/unity_export_fixtures.h`, `tests/unity_export_test.cpp`.

**Interfaces:**
```cpp
struct UnityRibbonParamCurves { UnityCurve above, below, alpha, colorR, colorG, colorB, slot, visible; };
struct UnityRibbon {
    std::string name, node, mode;   // mode: Opaque | AlphaKey | Blend | Additive | Modulate | Mod2X
    i32 texture = -1, replaceable = 0, priorityPlane = 0;
    u32 rows = 1, cols = 1;
    f32 rate = 0, lifeSpan = 0.25f, gravity = 0; // lifeSpan = max(lifespan, 0.25); gravity · unitScale
    u32 tier = 128;
    std::vector<UnityRibbonParamCurves> sequences, globalSequences;
};
std::vector<UnityRibbon> BuildRibbons(const io::MdxModelAdapter&, const UnityNodeTable&, const UnitySpace&,
                                      UnityReport&, const UnityExportOptions& = {});
f32 RibbonCapacityNeed(const UnityRibbon&, u32 peak);
std::string RibbonTemplate(const UnityRibbon&);  // Ribbon_<mode>_<tier>
json::Value RibbonsJson(const std::vector<UnityRibbon>&);
```

- [ ] Фикстура `RibbonModel`: кость с анимацией вращения и переноса, лента на ней с ключами above/below/alpha/color (BGR!)/slot/visibility в клипе 0, без ключей в клипе 1 (проверка `restOf`), и вторая лента с alpha на глобальной последовательности; материал Additive, rows 2, cols 3.
- [ ] Тест (падает): для каждого клипа и каждой мс окна кривые совпадают с `ribbonStates[i]` (`above/below · unitScale`, `alpha`, `color`, `slot`, `visibility > 0`), допуск 1e-4; глобальная — на часах глобальной последовательности.
- [ ] Реализация через `BakeScalar(track, w, 0, scale)` для использованных дорожек (по умолчанию 0, как `restOf`), константа статического значения для неиспользованных; цвет — `BakeVector` с картой BGR → RGB и умолчанием чёрный; слот — `BakeStep`; видимость — `VisibleCurves`-подобный проход по `ribbonStates`, часы — как `VisibilityClocks` PE2. Режим — из `bls::FromMdxLayer` по слою 0 (как рендерер).
- [ ] Тест режимов: для каждого `filterMode` 0..6 режим ленты совпадает с `GxAlphaName` слоя этапа 1.
- [ ] Сборка и прогон: `ninja -C $WF/build-tests unity_export_test && $WF/build-tests/tests/unity_export_test "[unity]"`.

### Task 2: C++-зеркало алгоритма шаблона

**Files:** `tests/unity_ribbon_eval.h`, `tests/unity_export_test.cpp`.

Зеркало — это сначала спецификация для `Wc3Ribbon.hlsl` и `Wc3RibbonSource.cs`, потом проверка: Task 5–6 транскрибируют его построчно.

- [ ] `RibbonSourceMirror` (CPU-часть): поза из мировой матрицы узла в пространстве Unity (`pos = M·0`, `dir = normalize(M·(0,1,0))`, `up = normalize(M·(−1,0,0))` — образы WC3 `+Z` и `+Y`), первый тик сеет `prev = curr`, перенос — `AdvanceEmissionCarry` из рендерера по значению (вызов, не копия), Prep: `lifeSpan = max(life, 0.25)`, клэмп `dt`, сброс эпохой при `dt ≥ life`.
- [ ] `RibbonGpuMirror` (GPU-часть): массив частиц в порядке рождения; Update (retire/move с пометкой тика рождения) затем Initialize новых, **и** вариант «Initialize, затем Update без новых» — оба должны давать один результат.
- [ ] Тест (падает до реализации): случайные позы (сид фиксирован) — повороты, рывки, стоячий узел, `visibility` 0/1, `dt` 1/60, 1/30, 0.6 (сброс), `rate` 0..200, гравитация ±; 2000 тиков; после каждого тика рёбра зеркала, переведённые в WC3, совпадают с `RibbonEmitter::Edges()` (верх, низ, возраст), допуск `1e-4 · размер`.
- [ ] Тест R17: для всех `rows, cols ∈ 1..4` и всех слотов `Wc3ParticleFrag`-формула (зеркало из `unity_pe2_eval.h`) даёт те же `(u, v)`, что `BuildStrip`, на рёбрах с возрастом −0.1..1.
- [ ] Прогон `[unity]`.

### Task 3: Эталон, ярусы и бюджет

**Files:** `unity_ribbon_sim.h/.cpp`, `CMakeLists.txt`, тесты.

- [ ] `SimulateRibbonReference(adapter, ribbons, space, options)`: на каждый клип — свежие `RibbonEmitter(DescFromWc3Config(cfg))`; шаг 60 Гц, тайминг как у PE2 (шаг k оценивает `(k+1)·dt`); `SetState(ToRibbonState(states[i], {}))`, `Update(dt)`; петля — два прохода, иначе клип плюс `max lifespan`.
- [ ] В эталоне на ленту: число рёбер после каждого шага, каждые 6 шагов — рёбра в метрах Unity (верх/низ/возраст), пик.
- [ ] `AssignRibbonTiers` по R16; строки бюджета: суммарный пик рёбер, число систем и выводов (лента — 1 система, 1 вывод), ярусы.
- [ ] Тесты: стоячая лента rate 30, life 1 → пик ≈ (30 + 60)·1 + 2; ярус 128; лента rate 500, life 4 → строка «выше наибольшего яруса»; эталон детерминирован.
- [ ] Прогон `[unity]`.

### Task 4: Схема 3 и отчёт

**Files:** `unity_export.cpp`, тесты.

- [ ] `schemaVersion` 3; `ribbons` после `emitters`; эталон ленты — в `<stem>.reference.json` (ключ `ribbons`); бюджет учитывает ленты.
- [ ] Строки «ribbon … not exported in stage 1» уходят; PE1 и события остаются.
- [ ] Отчёт по R18: гамма-ошибка для смешанных режимов, отличие Opaque.
- [ ] Существующие тесты, которые ждут схему 2 или строку про ленты, обновляются.
- [ ] Полный прогон: `[unity]`, `particle_sim_test`, `particle_trace_test`, Python-тесты `tools/unity`.

### Task 5: `Wc3Ribbon.hlsl`

**Files:** `Shaders/Wc3Ribbon.hlsl` (+ `.meta`).

- [ ] Функции, построчно с зеркалом Task 2: `Wc3RibbonInit(spawnIndex, …)` → верх, низ, возраст, шаг рождения; `Wc3RibbonUpdate(…)` → жив/мёртв, падение, возраст; `Wc3RibbonOutput(top, bot, visible)` → центр, ось Y, ширина.
- [x] Хранение (изменено, см. «Уточнения»): центр — `position`, ось — `axisY`, высота — `size`, возраст — `age`, `u` — `texIndex = age / life`, шаг рождения — `mass`, эпоха — `lifetime`.
- [ ] Проверка: синтаксис (облако), компиляция — в генераторе (Mac).

### Task 6: Импорт и `Wc3RibbonSource`

**Files:** `Wc3EffectData.cs`, `Wc3EffectJson.cs`, `Wc3EffectImporter.cs`, `Wc3RibbonSource.cs`, `Wc3EffectPlayer.cs`, `Tests/Editor/RibbonImportTests.cs`.

- [ ] `RibbonData` (статика + кривые как `AnimationCurve`), разбор схемы 3, схема 2 без лент.
- [ ] Импортёр: на узел ленты — дочерний объект `Ribbon <name>` с `VisualEffect` (шаблон `Ribbon_<mode>_<tier>`, материал режима как у PE2) и `Wc3RibbonSource`; статические свойства — один раз.
- [ ] `Wc3RibbonSource.Step(dt)`: кривые клипа/глобальной последовательности (как `Wc3EmitterBinder`), тики по R15, поза/перенос по зеркалу, свойства, `SendEvent("Wc3Emit", spawnCount)`, `Simulate(tickDt, 1)`.
- [ ] `Wc3EffectPlayer` шагает ленты вместе с эмиттерами; лента без шаблона — предупреждение, не исключение.
- [ ] EditMode-тесты импорта: число лент, шаблон, свойства, кривые (по синтетическому `.wc3fx` из C++-фикстуры, лежащему в `Tests/Editor/Data`).
- [ ] Проверка синтаксиса C# (облако).

### Task 7: Генератор шаблонов лент

**Files:** `Wc3TemplateGen.cs`, `VFX/Ribbon_*.vfx`, `Tests/Editor/TemplateTests.cs`.

- [ ] `WriteRibbonGraph(mode, tier)`: данные Particle Strip, `stripCapacity 1`, `particlePerStripCount = tier`; Spawn — только событие `Wc3Emit`; Initialize — Custom HLSL `Wc3RibbonInit`; Update — Custom HLSL `Wc3RibbonUpdate` (авто-старение, авто-смерть и интеграция выключены, как у PE2); вывод — Output ParticleStrip Quad с Shader Graph `Wc3Particle`, ориентация по `axisY`, UV-режим Custom (`u` из атрибута); материал режима по R18; свойства — по списку Global Constraints.
- [ ] Генерация на Mac: меню тестбеда `WC3/Generate Templates` (тот же пункт, что у PE2), коммит `VFX/Ribbon_*.vfx` с `.meta`.
- [ ] `TemplateTests`: все 24 шаблона существуют, компилируются, имеют нужные свойства и тип полосы.

### Task 8: Unity-тесты лент (Mac)

**Files:** `Tests/Runtime/RibbonTests.cs`.

- [ ] Порядок Update/Initialize в кадре рождения: тест на одной голове (rate 0) — после двух тиков возраст головы `dt`, не `2·dt`.
- [ ] Сверка с эталоном: синтетическая лента на вращающемся узле, 120 тиков; положения частиц (`GetParticleSystemInfo`/readback через `VFXSpawnerState` недоступен — читаем через `GraphicsBuffer` выходного атрибута, как PlayMode-тесты PE2) против рёбер эталона, допуск 1 мм.
- [ ] Кромки и UV: кадр с текстурой-сеткой 2×3, пиксельная проверка ячейки слота.
- [ ] Видимость, сброс эпохой (`dt = 0.6`), гравитация.

### Task 9: Сравнение с вьюером, README, статус

- [ ] Захват ленты во вьюере и в Unity (`Wc3CaptureRunner`), `unity_frame_compare.py --stats`.
- [ ] Раздел «Ленты» в `README.md` пакета: что поддержано, R15–R21, ограничения.
- [ ] Статус-документ: этап 3, команды Mac.

## Команды на Mac

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
cmake --build $WF/build-tests --target unity_export_test particle_sim_test
$WF/build-tests/tests/unity_export_test "[unity]"
# сначала этап 2 (см. статус-документ §2.2), затем:
/Users/cheremisov/.unity/bin/unity test $TB --mode EditMode -o /tmp/editmode.xml
/Users/cheremisov/.unity/bin/unity test $TB --mode PlayMode -o /tmp/playmode.xml
```

## Открытые вопросы (для решения на Mac, не блокируют облачную часть)

1. Читает ли Output ParticleStrip Quad пользовательский `u` (UV Mode Custom) в 17.6 так, как нужно R17; если нет — `u` передаётся через `texIndex` и отдельный узел Shader Graph.
2. Какая кромка полосы получает `uv.y = 1` при ориентации по `axisY` — генератор имеет флаг переворота.
3. Если Particle Strip окажется непригоден (порядок, дыры, производительность), запасной путь — CPU-меш через `Mesh.SetVertices` с тем же зеркалом. Это меняет решение «всё на VFX Graph», поэтому — только с согласия пользователя.

## Уточнения по ходу реализации (облако, 2026-12-18)

Найдено при чтении исходников VFX Graph 17.6 (`Unity-Technologies/Graphics`) и закреплено в коде:

- **Ключ отчёта** о бюджете лент — `ribbonBudget` (отдельно от `budget` эмиттеров PE2).
- **Индекс ребра в тике — `spawnIndexInStrip`, не `spawnIndex`.** Initialize полосы берёт слоты через `InterlockedAdd`, поэтому порядок слотов не совпадает с `spawnIndex`; `spawnIndexInStrip` = позиция частицы в полосе относительно начала этого запуска. `Wc3RibbonInit` берёт его.
- **Хранение.** Вершина квада полосы — `position + axisY · size3 · (uv.y − 0.5)` (`PassVS.template`), а писать `position` в выводе нельзя (`VFXComposedParticleStripOutput` предупреждает). Поэтому Initialize/Update пишут сразу центр кромки (`position`), ось (`axisY`, нормированная `top − bottom`) и высоту (`size`). `u` вдоль полосы — `texIndex = age / life`, подаётся в слот `texCoord` топологии `ParticleTopologyQuadStrip` с `tilingMode = Custom`. Шаг рождения головы — `mass`, эпоха — `lifetime` (оба не используются встроенными блоками, потому что авто-старение, смерть и интеграция выключены).
- **Режим** — константа шаблона (`_Wc3Mode` на выводе), свойства `Wc3Mode` у лент нет. Отображение режимов WC3 в режимы шейдера: Opaque 0, AlphaKey 2, Blend 0, Add 1, Modulate 3, Mod2X 4; Opaque и AlphaKey — непрозрачный материал (`_Surface 0`).
- **Видимость** передаётся через `Wc3Alpha = 0` (R20), отдельного `Wc3Visible` нет.
- **Импортёр** создаёт ленту дочерним объектом узла с именем самой ленты (при коллизии — суффикс `_1`), а не `Ribbon <name>`. Тесты импорта используют фикстуру `RibbonEffect` из `Assets/Wc3Fixtures` (её пишет `unity_export_test "[.fixtures]"`), а не копию в `Tests/Editor/Data`.
- **Генератор** — отдельный пункт меню `Wc3/Generate Ribbon Templates` (`Wc3TemplateGen.GenerateRibbons`), 6 режимов × 4 яруса = 24 шаблона `Ribbon_<mode>_<tier>.vfx`.
