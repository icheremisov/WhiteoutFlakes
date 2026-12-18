# Экспорт эффектов WC3 в Unity — план реализации, этап 4 (PE1, события, пакетный CLI, калибровка)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** закрыть оставшиеся узлы классического MDX:
- PE1 (ParticleEmitter, «модельные частицы») — эмиттер, который рождает целые модели. Дочерние модели экспортируются отдельными пакетами в `children/`, в Unity их рождает `Wc3ModelSpawner` на часах `Wc3EffectPlayer`;
- события (`SPN`/`SPL`/`UBR`/`FPT`/`SND`) — сигналы плеера с тем же правилом пересечения ключей, что у вьюера; `SPN` с найденной строкой `SpawnData` рождает свой дочерний пакет;
- пакетный экспорт из CLI (несколько моделей или список файлов → `<dir>/<stem>/`);
- калибровка бюджета и сравнения на реальных эффектах WC3 (на Mac).

Точность доказывают:
- C++-тесты кривых PE1 против `MdxModelAdapter::Evaluate(...).pe1States` в каждой миллисекунде окна;
- C++-зеркало `Wc3ModelSpawner` (`tests/unity_pe1_eval.h`), сверенное с настоящим `renderer::particle::ChildModelEmitter` рождение в рождение и позиция в позицию;
- C++-тест времён событий против `effects::CrossedKeyCount` с окном вьюера;
- эталон PE1 в `<stem>.reference.json` (детерминированный: тот же генератор случайных чисел, что у вьюера) и строки бюджета;
- Unity-тесты (на Mac): спаунер против эталона, события против таблицы, импорт дочерних пакетов.

**Architecture:**
- C++:
  - `unity_pe1` пишет в `.wc3fx` массив `pe1`: статика, путь к дочернему пакету, кривые `rate/speed/latitude/longitude/gravity/lifeSpan/visible` по клипам и глобальным последовательностям (те же `BakeScalar`/`VisibleCurves`, что у PE2);
  - `unity_pe1_sim`: эталон — настоящий `ChildModelEmitter` (`DescFromWc3ChildModelConfig` + `ApplyPE1State`) на 60 шагах в секунду, с сидом вьюера; пик детей, глубина дерева и число экземпляров идут в бюджет;
  - `unity_events` пишет массив `events`: вид, id, узел, времена ключей по клипам (мс от начала клипа) и по глобальным последовательностям; для `SPN` — путь к дочернему пакету;
  - дочерние пакеты: `ExportModelAsUnity` рекурсивно экспортирует модели PE1 и SPN в `children/<Key>/` корневого пакета (общий список на всё дерево, без повторов, циклы обрезаются строкой отчёта);
  - пакетный CLI: `--export-unity <dir>` с несколькими моделями или с `--export-unity-list <file>` пишет каждую в `<dir>/<stem>/`.
- Unity:
  - `Wc3ModelSpawner` — CPU-порт PE1-пути `Emitter2` (Sync → Emit → Advance, генератор `xorshift32` вьюера); дети — экземпляры префаба дочернего пакета, их `Wc3EffectPlayer` идёт на часах родителя;
  - события — данные в `Wc3EffectData`, плеер сам считает пересечения (`prev < t ≤ now`, перенос петли), шлёт C#-событие и `OnWc3Event`, а `SPN` рождает дочерний пакет в мировой позе узла;
  - импортёр читает схему 4, зависит от дочерних пакетов (`GatherDependenciesFromSourceFile`) и вешает спаунеры.

**Tech Stack:** как у этапов 2–3 (C++20/CMake/Catch2; Unity 6000.6.7f1, URP/VFX Graph 17.6.0, UTF 1.8.0; Python 3 с numpy и Pillow в отдельном venv).

**Spec:** `docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`, §8 этап 4. Нужные разделы: §5.1 (CLI), §5.2 (`children/`), §6.3 (события), §6.8 (PE1), §6.9 (отчёт), §6.11 (бюджет), §7.

**Предусловие:** этапы 2 и 3 прогнаны на Mac (C++ 80/80, EditMode 44/44, PlayMode 54/54, пороги сравнения кадров откалиброваны в `scripts/unity_frame_compare.py`). Этап 4 не трогает пороги сравнения кадров: их константы и комментарий с источником данных остаются как есть.

## Global Constraints

- Все ограничения этапов 1–3 действуют без изменений:
  - форк, ветка `feature/unity-vfx-export`, никогда upstream, без PR;
  - коммиты без атрибуции, файлы явно по путям, `git diff --cached --stat` перед коммитом;
  - новые файлы — в списки CMake, строки UI — во все 11 каталогов;
  - модели только синтетические, allstars и Blizzard-ассеты не трогаются, субмодуль `WhiteoutLib` не меняется;
  - внутренний API VFX Graph — только в генераторе тестбеда. PE1 и события новых шаблонов VFX не требуют.
- Рендерер не меняется. Экспортёр зовёт `ChildModelEmitter`, `DescFromWc3ChildModelConfig`, `CrossedKeyCount`, `LoadEventDataFiles`/`FindSpn` как чёрный ящик.
- Параметры кадра PE1 проверяются против `MdxModelAdapter::Evaluate(PoseRequest::OneClip(...)).pe1States[i]` в каждой миллисекунде окна.
- Версия схемы `.wc3fx` поднимается до 4; импортёр принимает 2–4 (у 2–3 просто нет `pe1` и `events`).

## Rulings (продолжают R15–R21 этапа 3)

- **R22. PE1 в Unity — CPU, без VFX Graph.** Ребёнок PE1 — целая модель со своими эмиттерами, костями и событиями, на GPU её не нарисовать. `Wc3ModelSpawner` повторяет PE1-путь `Emitter2` при WC3-поведении построчно:
  - `Sync` (только при видимости): ёмкость `floor(1.15 · rate · life)`, только рост; при `rate ≤ 0` или `life ≤ 0` пул не растёт;
  - `Emit`: при видимости `numNew += dt · rate`, рождений `floor(numNew)`, пока в пуле есть место; `numNew -= рождённые` (WC3 не сбрасывает неотслуженное, `dropUnservedEmission = false`);
  - рождение: `age = dt · real_()`, `rotY = latitude · reals_()`, `rotZ = longitude · reals_()`, скорость `speed · (1 + reals_() · 0)` — четыре вызова генератора в этом порядке; `ConeVelocity`; позиция — начало координат узла, скорость — через матрицу узла (масштаб узла входит в скорость, как `transform_normal`);
  - `Advance`: `age += dt`; смерть, если `lifeSpan ≤ age` (живой, анимированный `lifeSpan`), до движения; иначе `pos += v·dt + ½·g·dt²`, `v += g·dt`; гравитация — мировая ось вниз (Unity `−Y`), `g · unitScale`;
  - новорождённые стареют и двигаются в шаге своего рождения (`StepOnce` = Emit, затем Advance);
  - шаг кадра клэмпится в `[0, 0.5]` (`ClampToMax`), подшагов нет.
- **R23. Генератор и сид.** Порт `RndSeed`/`CRandom` (`xorshift32`, `real_ = (x >> 8) / 2^24`, `reals_ = 2·real_ − 1`) и `MixSeed`. Сид спаунера `i` — `MixSeed(MixSeed(0x1234567, seed), 0x8000 + i)` (соль `kPe1SeedSalt` вьюера, база эталона PE2); `seed` — сид плеера (по умолчанию 0, капчер передаёт свой). Эталон PE1 считается на этом же сиде, поэтому сравнение в Unity — точное по числу детей и с допуском по позициям, а не статистическое.
- **R24. Ребёнок.** Префаб дочернего пакета, корень в мире (не дочерний объект эффекта): позиция — позиция частицы, поворот — единичный, масштаб — 1 (`TransformFor` = `scaling(childScale = 1) · translation(pos)` — поворот и масштаб эффекта ребёнок не наследует). Ребёнок играет последовательность с индексом 0 (`requestedSequence_` по умолчанию 0) без авто-перехода Birth → Stand; петля зацикливается, не-петля держит последний кадр. Его часы идут от родителя (рождение на часах предка, пауза вместе с ним). Смерть частицы — немедленное уничтожение ребёнка (`DestroyActor`). Сид ребёнка — сид родителя.
- **R25. Пределы.** Глубина дерева: спаунер плеера с глубиной ≥ 3 не рождает (`kMaxChildModelDepth`); экземпляров PE1 на одно корневое дерево — не больше 256 (`kMaxChildModelInstances`; у вьюера предел на сцену, в Unity — на корень эффекта, отдельная строка в README).
- **R26. Дочерние пакеты.** Модели PE1 (`spawnModelFileName`) и `SPN` (через `LoadEventDataFiles` + `FindSpn`) читаются через провайдер (`.mdl` ↔ `.mdx` разрешает провайдер), каждая экспортируется один раз в `children/<Key>/<Key>.wc3fx` корневого пакета; `Key` — основа имени файла, при совпадении у разных путей — суффикс `_2`, `_3`. Путь в JSON — относительно папки пакета, который на него ссылается (`children/X/X.wc3fx` у корня, `../X/X.wc3fx` у ребёнка). Ссылка на модель, которая уже открыта выше по цепочке (цикл), обрезается со строкой отчёта: Unity не импортирует циклические зависимости. Не найденная или не разобранная модель — строка отчёта, спаунер без префаба (пустой путь у вьюера тоже не создаёт эмиттер). `--unity-reference` действует и на детей.
- **R27. События — сигналы плеера, а не AnimationEvent.** Плеер ставит время клипа через `PlayableGraph.SetTime` вручную, а `AnimationEvent` при ручном `SetTime` не срабатывают надёжно (прыжок времени — не проигрывание). Поэтому времена ключей лежат в `Wc3EffectData`, и плеер сам считает пересечения порт `CrossedKeyCount`: часы в целых мс (`Wc3EmitterBinder.Ms`), окно клипа `[0, length]`, `prev < t ≤ now`, после смены клипа `prev = −1` (ключ на 0 мс срабатывает), откат курсора — хвост `(prev, hi]` плюс голова `(−1, now]`. Каждое срабатывание — C#-событие `Wc3EffectPlayer.EventFired` и `SendMessage("OnWc3Event", Wc3EffectEvent)` (спека §6.3 называла `OnWc3Event(id)`; передаётся весь объект, в нём `id`). `SND` срабатывает один раз за тик, сколько бы ключей он ни пересёк (как вьюер). Глобальные события — на часах своей глобальной последовательности.
- **R28. Что делает событие.**
  - `SPN` с найденным пакетом: плеер рождает дочерний пакет в мировой позе узла события (позиция и поворот узла, масштаб 1), играет последовательность 0 и уничтожает его через длину этой последовательности (1 с, если её нет или она нулевая) — как `SpnSpawner`; ребёнок идёт на часах плеера (`Advance` родителя), глубина — глубина плеера + 1, сид — сид плеера. *Уточнено при реализации:* вьюер рождает SPN через `SpawnChild` (глубина +1) и убирает их вместе с родителем (`RemoveSpawnsOf`), поэтому Unity делает так же.
  - `SPL`, `UBR`, `FPT`, `SND`, неизвестный вид: только сигнал. Строка отчёта на каждое такое событие: «signal only: no splat/ubersplat/footprint/sound in Unity». Звук и декали — интеграция allstars.
  - Событие без ключей ни в одном экспортированном клипе и ни на одной глобальной последовательности — строка отчёта «never fires in the exported clips».
- **R29. Бюджет PE1.** Эталон (сид 0, 60 Гц, клипы как у PE2: петля дважды, иначе один раз и удержание на самый длинный `lifeSpan`) даёт пик живых детей на спаунер и на модель, а дерево — глубину. В `budget` добавляются `pe1Peak`, `pe1Depth`, `pe1Instances` (пик × экземпляры детей вглубь, с пределом 256); строки отчёта, если пик выше 64 на спаунер или дерево упирается в предел 256 / глубину 3. Пороги 64 — стартовые, калибруются на Mac (Task 10).
- **R30. Освобождение.** `Release()` после Death перестаёт эмитировать PE1 (как PE2) и ждёт, пока умрут все дети, не дольше `max(lifeSpan) + 0.5 с`, затем уничтожает эффект. *Уточнено при реализации:* живые SPN-дети уничтожаются вместе с эффектом, как у вьюера (`RemoveSpawnsOf` при удалении родителя); исходная формулировка «живут свой срок отдельно» не совпадала с вьюером.
- **R31. Пакетный CLI.** `--export-unity <dir>` с одной моделью пишет пакет прямо в `<dir>` (как раньше). С несколькими моделями (позиционные аргументы) или с `--export-unity-list <file>` (путь на строку, `#` — комментарий, пустые строки пропускаются, относительные пути — от папки списка) каждая модель пишется в `<dir>/<stem>/`. В конце — сводка `[unity] N exported, M failed`; код выхода 1, если хоть одна модель не вышла. Логика выбора папок и разбора списка — чистые функции в экспортном слое (тестируются здесь), обход вкладок — в `cli_commands.cpp` (проверяется на Mac).

## Review Focus

- Зеркало `unity_pe1_eval.h` транскрибирует C# `Wc3ModelSpawner` построчно; порядок вызовов генератора (возраст, широта, долгота, скорость) и порядок Emit → Advance — главный риск.
- Карта осей: скорость узла WC3 → Unity `(−y, z, x)·unitScale` до матрицы узла; гравитация по мировой `−Y`. Тест на повёрнутом и масштабированном узле обязателен.
- Видимость PE1 — `visibility × gateByBoneAncestors` (как в `pe1States`), а не голая дорожка.
- Окно событий: ключи на границах клипа (0 и `length`), петля, `SND` один раз за тик.
- Циклы и повторы в дереве дочерних пакетов.

## Структура файлов

| Файл | Что |
|---|---|
| `tools/editor/export/unity/unity_pe1.h/.cpp` | `BuildPe1`, `Pe1Json` |
| `tools/editor/export/unity/unity_pe1_sim.h/.cpp` | `SimulatePe1Reference`, `Pe1ReferenceJson`, `Pe1Budget` |
| `tools/editor/export/unity/unity_events.h/.cpp` | `BuildEvents`, `EventsJson` |
| `tools/editor/export/unity/unity_children.h/.cpp` | `UnityChildChain`, `ChildKey`, `RelativePackagePath` |
| `tools/editor/export/unity/unity_batch.h/.cpp` | `ReadUnityExportList`, `UnityBatchFolder` |
| `tools/editor/export/unity/unity_export.cpp` | схема 4, рекурсия детей, новые разделы |
| `tools/editor/cli/cli_options.{h,cpp}`, `cli_commands.cpp` | `--export-unity-list`, обход моделей |
| `tests/unity_pe1_eval.h` | C++-зеркало `Wc3ModelSpawner` |
| `tests/unity_export_fixtures.h`, `tests/unity_export_test.cpp` | фикстуры `Pe1Model`, `EventModel`, `ChildModel`, тесты |
| `unity/.../Runtime/Wc3ModelSpawner.cs` | спаунер PE1 |
| `unity/.../Runtime/Wc3Random.cs` | `xorshift32`, `MixSeed` |
| `unity/.../Runtime/Wc3EffectData.cs`, `Wc3EffectPlayer.cs` | данные PE1/событий, события, дети, `seed`, глубина |
| `unity/.../Editor/Wc3EffectJson.cs`, `Wc3EffectImporter.cs` | схема 4, зависимости на детей |
| `unity/.../Tests/Editor/Pe1ImportTests.cs`, `Tests/Runtime/Pe1Tests.cs`, `Tests/Runtime/EventTests.cs` | Unity-тесты (Mac) |
| `unity/.../README.md`, `docs/superpowers/2026-12-18-unity-vfx-export-status.md` | документация, команды |

## Что делается в облаке и что на Mac

- Облако (нет Unity, нет CASC/MPQ): Task 1–6 целиком с прогоном C++-тестов; Task 7–8 — код C# с проверкой синтаксиса (tree-sitter); тексты тестов Task 9.
- Mac: EditMode/PlayMode (Task 9), пакетный экспорт реальных эффектов и калибровка бюджета (Task 10), README по итогам.

---

### Task 1: PE1 в `.wc3fx` — статика и кривые

**Files:** `unity_pe1.h/.cpp`, `CMakeLists.txt`, `tests/unity_export_fixtures.h`, `tests/unity_export_test.cpp`.

**Interfaces:**
```cpp
struct UnityPe1ParamCurves { UnityCurve rate, speed, latitude, longitude, gravity, lifeSpan, visible; };
struct UnityPe1 {
    std::string name, node;      // node — имя в UnityNodeTable
    std::string model;           // spawnModelFileName как в модели
    std::string child;           // путь к .wc3fx ребёнка относительно пакета; пусто — без ребёнка
    f32 lifeSpan = 0;            // статический (DescFromWc3ChildModelConfig)
    std::vector<UnityPe1ParamCurves> sequences, globalSequences;
};
std::vector<UnityPe1> BuildPe1(const io::MdxModelAdapter&, const UnityNodeTable&, const UnitySpace&,
                               UnityReport&, const UnityExportOptions& = {});
json::Value Pe1Json(const std::vector<UnityPe1>&);
```

- [x] Фикстура `Pe1Model`: кость с вращением, PE1 на ней с ключами rate/speed/latitude/longitude/gravity/lifespan/visibility в клипе 0, без ключей в клипе 1, второй PE1 с rate на глобальной последовательности.
- [x] Тест (падает): для каждого клипа и каждой мс окна кривые совпадают с `pe1States[i]` (`speed`, `gravity` × `unitScale`; широта и долгота — сырые, как у вьюера; `visible = visibility > 0`), допуск 1e-4.
- [x] Реализация по образцу `BuildEmitters`: неиспользуемая дорожка — константа статики, глобальная — константа в клипе и кривая в своей глобальной последовательности, видимость — `VisibleCurves` по `pe1States`.

### Task 2: C++-зеркало `Wc3ModelSpawner`

**Files:** `tests/unity_pe1_eval.h`, `tests/unity_export_test.cpp`.

- [x] Зеркало: `Pe1Rng` (`xorshift32`, `MixSeed`), `Pe1SpawnerMirror::Step(dt, params, nodeToWorld)` в пространстве Unity — построчно то, что будет в C#.
- [x] Тест: зеркало и `ChildModelEmitter` (тот же сид, те же состояния кадра, матрица узла с поворотом, масштабом и переносом) 2000 шагов со случайными `dt ∈ [0, 0.6]`, случайными rate/lifespan/visibility: одинаковое число рождений и смертей на каждом шаге, позиции детей (как множество) совпадают после перевода WC3 → Unity с допуском 1e-4 относительно.

### Task 3: Эталон PE1 и бюджет

**Files:** `unity_pe1_sim.h/.cpp`, `unity_export.cpp`, тесты.

- [x] `SimulatePe1Reference`: настоящий `ChildModelEmitter` на 60 Гц по клипам (как `SimulateReference`), сид 0 (и 1..7 при `--unity-reference`): живые по шагам, первые 32 позиции детей каждые 6 шагов (Unity-пространство), пик.
- [x] `budget.pe1Peak`, `pe1Depth`, `pe1Instances`, строки отчёта по R29.
- [x] Тест: пик эталона равен максимуму зеркала; бюджет на дереве глубины 2.

### Task 4: События

**Files:** `unity_events.h/.cpp`, тесты.

- [x] `BuildEvents`: по `GetEventObjects` — имя, узел, вид, id, глобальная последовательность, времена ключей в окне каждого клипа (мс от начала, включая границы) и в каждой глобальной последовательности.
- [x] Тест: для каждого клипа и случайных пар `prev → now` (включая откат петли и первый тик) `CrossedKeyCount` по абсолютным временам и окну вьюера равен порту C# по относительным временам.
- [x] Строки отчёта R28.

### Task 5: Дочерние пакеты

**Files:** `unity_children.h/.cpp`, `unity_export.cpp`, тесты.

- [x] Рекурсия `ExportModelAsUnity` с общей цепочкой: ключи, повторы, циклы, не найденные модели; PE1 и SPN (`LoadEventDataFiles` по провайдеру).
- [x] Тесты на `MemoryProvider`: дерево A → B → C, A → B второй раз (один пакет), A → B → A (обрезка + строка), `.mdl` по запросу `.mdx`, не найденная модель; пути `children/B/B.wc3fx` и `../C/C.wc3fx`.
- [x] Схема 4, разделы `pe1` и `events`; строки «not exported in stage 1» убираются.

### Task 6: Пакетный CLI

**Files:** `unity_batch.h/.cpp`, `cli_options.{h,cpp}`, `cli_commands.cpp`, тесты.

- [x] `ReadUnityExportList` (комментарии, пустые строки, относительные пути) и `UnityBatchFolder` (`<dir>/<stem>`, повтор основы — суффикс `_2`).
- [x] Опция `--export-unity-list <file>` в группе Conversion, строки UI — во все 11 каталогов (если опции видны в UI).
- [x] Обход: модели открываются по одной, каждая экспортируется во вкладке, вкладка закрывается; сводка и код выхода (R31).
- [x] Тест разбора опций (`cli_options`), тест списка и папок.

### Task 7: Unity — данные, импорт схемы 4

**Files:** `Wc3EffectJson.cs`, `Wc3EffectImporter.cs`, `Wc3EffectData.cs`.

- [x] Чтение `pe1` и `events`; `Wc3EffectData.Pe1`, `Wc3EffectData.Event` (вид, id, путь узла, времена по клипам и глобальным, префаб ребёнка).
- [x] `GatherDependenciesFromSourceFile` возвращает пути `.wc3fx` детей; импорт грузит их префабы (`AssetDatabase.LoadAssetAtPath<GameObject>`), отсутствующий — предупреждение импорта и спаунер без префаба.
- [x] Спаунер на объекте узла PE1 (дочерний объект с именем PE1, коллизия — суффикс `_1`).

### Task 8: Unity — `Wc3ModelSpawner`, события в плеере

**Files:** `Wc3ModelSpawner.cs`, `Wc3Random.cs`, `Wc3EffectPlayer.cs`.

- [x] Спаунер по R22–R25, шаг — из `Wc3EffectPlayer.StepEmitters`; дети ведутся `Advance` родителя.
- [x] `Wc3EffectPlayer`: `seed`, `Depth`, `Root`, `PlayIndex(int)`, `driven` (часы от родителя), события по R27–R28, ожидание детей в `Release` (R30).
- [x] Проверка синтаксиса tree-sitter всех изменённых `.cs`.

### Task 9: Unity-тесты (Mac)

- [ ] EditMode `Pe1ImportTests`: пакет с детьми импортируется, у спаунера есть префаб, у цикла — нет и есть предупреждение.
- [ ] PlayMode `Pe1Tests`: 60 Гц, сид 0 — число детей по шагам равно эталону (`reference.json`, допуск ±1 на ≤ 1 % шагов), позиции — допуск 1 мм; глубина 3 не рождает; предел 256.
- [ ] PlayMode `EventTests`: события фикстуры срабатывают в мс-шагах ровно по таблице, петля, `SND` один раз за тик, `SPN` рождает и через длину уничтожает.

### Task 10: Реальные эффекты и калибровка (Mac)

- [ ] Пакетный экспорт списка реальных эффектов (PE1, события, ленты, PE2) из локального CASC/MPQ в `$TB/Assets/Wc3Real/` (в `.gitignore`, не коммитится).
- [ ] Бюджет: распределение `pe1Peak`, `pe1Depth`, пиков PE2 и лент → пороги R29 и строки отчёта.
- [ ] Сравнение кадров вьюер ↔ Unity на 3–5 эффектах с PE1 (`scripts/unity_frame_compare.py` с текущими порогами); расхождения — в статус-документ.

## Команды на Mac

Полный список — в статус-документе §2.7.

## Открытые вопросы (для решения на Mac, не блокируют облачную часть)

1. Тянет ли импорт `.wc3fx` с зависимостями от других `.wc3fx` порядок импорта без второго прохода (`GatherDependenciesFromSourceFile` обещает это); если нет — импорт ребёнка через `ctx.DependsOnArtifact` и повторный импорт корня.
2. Цена 256 детей в Unity (каждый — префаб с аниматором и своими VFX): если дорого, предел корня опускается, это решение — с пользователем.
3. Как allstars хочет получать звуки и декали событий (`SND`, `SPL`, `UBR`, `FPT`) — вопрос интеграции, не этого этапа.

## Уточнения по ходу (облако, 2026-12-18)

- Эталон PE1 (`reference.json`, раздел `pe1`) пишет и среднее по 8 сидам, и сид 0 отдельно: `aliveSeed0` на каждый шаг, `countSeed0` и `centroidSeed0` в выборках. `Pe1Tests` сравнивают сид 0 точно (±1 на ≤ 1 % шагов) и центроид с допуском 1 мм.
- `expected.json` фикстур получил раздел `events`: срабатывания пула событий вьюера по шагам 60 Гц на каждом клипе (`seq`, `step`, `name`, `count`); `EventTests` сравнивают с ним поштучно.
- Новые фикстуры `[.fixtures]`: `Pe1Effect` (дети `Child.mdx` и `Drop.mdl`), `EventEffect` (SpawnData.slk, ребёнок `Blood`), `Pe1DeepEffect` (L1 → L2 → L3 → L4, проверка глубины 3), `Pe1CapEffect` (пик 354, проверка предела 256). Писатель фикстур кладёт рядом с MDX файлы провайдера (`Fixture.files`).
- Кадр клипа для событий в Unity — `WholeMs(Time) % length` на петле: конец петли — её начало, как `elapsed % len` у вьюера.
- Золотые значения генератора (`MixSeed`, `xorshift32`, `real_`, `reals_`, `dice_`) сняты с `rnd_seed.h` вьюера и лежат в `Pe1Tests.SeedsDrawTheReferenceStream`.
- Открыто для Mac: часы ребёнка в момент рождения (у вьюера ребёнок мог уже пройти часть шага), видимость родителя не скрывает детей PE1, и входит ли `unitScale` в `lossyScale` узла (скорость идёт через `TransformVector` узла).

