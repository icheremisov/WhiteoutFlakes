# Экспорт эффектов WC3 в Unity — план реализации, этап 1

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Экспортёр WhiteoutFlakes пишет пакет эффекта из классического MDX: FBX, PNG, `.wc3fx` и отчёт. Unity-пакет импортирует его в префаб, который проигрывает последовательности. Точность доказывается тестами и покадровым сравнением; частиц на этом этапе нет.

**Architecture:**
- C++-экспортёр лежит в `tools/editor/export/unity/` и входит в `WhiteoutFlakesConvert`.
- FBX (только bind pose) пишется штатным путём `StageInterchangeExport` → `FbxConverter`.
- Классические данные читаются прямо из `mdx::Model` (через `MdxModelAdapter::SourceModel()`). Вычисляются они функциями `io::EvaluateTrack*`, `io::MdxHierarchy` и `renderer::bls::*`, а не копиями их формул.
- Unity-пакет `unity/com.icheremisov.wc3-effects/` собирает префаб в ScriptedImporter.
- Проигрывание идёт через `Wc3EffectPlayer`: PlayableGraph на собственных часах.

**Tech Stack:**
- C++20, CMake, Catch2; JSON — `whiteout::models::gltf::json`.
- Unity 6000.6.7f1, URP 17.6.0, VFX Graph 17.6.0 (на этом этапе только как зависимость тестбеда), Unity Test Framework 1.8.0.
- Python 3 с numpy и Pillow — для отчёта сравнения кадров.

**Spec:** `docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`. Этот план покрывает §8, этап 1. Этапы 2–4 (PE2, ленты, PE1/события/пакетный CLI) получат отдельные планы.

## Global Constraints

- Работа живёт только в форке. Пушить только в remote `fork` (`https://github.com/icheremisov/WhiteoutFlakes.git`), ветка `feature/unity-vfx-export`. `origin` — это апстрим FernandoS27: **никогда** `git push origin`, никаких PR в апстрим, никаких задач в трекере.
- Коммиты:
  - без `Co-Authored-By` и «Generated with Claude Code»;
  - файлы добавляются явно по путям (никогда `git add -A` / `git add .`);
  - перед коммитом — `git diff --cached --stat`.
- Новый `.cpp` вносится в список исходников `WhiteoutFlakesConvert` (`CMakeLists.txt`, рядом с `tools/editor/export/fbx_export.cpp`, ~2240). Новый заголовок — в `WDX_CONVERT_HEADERS` (`tests/CMakeLists.txt:967`) как `unity/<имя>.h`.
- Каждая новая строка UI — во все 11 каталогов `resources/lang/*.ini` (UTF-8 без BOM, паритет ключей). Переведённая строка не передаётся в printf-подобный вызов ImGui.
- Рендерер не меняется. Формулы рендерера в экспортёре не копируются: вызывается сама функция. Если функция недоступна — маленький вынос без изменения поведения, плюс тест эквивалентности.
- Модели в тестах только синтетические, собранные в коде. Ассеты Blizzard не коммитятся.
- Внутренний API `UnityEditor.VFX` не используется. allstars не меняется. Файлы из allstars в форк не копируются: форк публичный, настройки тестбеда задаются значениями (Task 9).
- Значения по умолчанию:
  - `unitScale` = 1/128;
  - сэмплирование кватернионов — 60 Гц;
  - допуск прореживания — 0.05°;
  - командный цвет — игрок 1 (красный);
  - фон гамма-эмуляции B = 0.16.
- Допуски C++-тестов (§7.1), проверка в 1000+ точках:
  - позиции — 1e-5;
  - вращение — 0.05°;
  - цвет — 1/255.
- Координаты:
  - позиция WC3 → Unity: `(x, y, z) → (−y, z, x)·unitScale`;
  - время — в секундах;
  - JSON уже в пространстве Unity, C# ничего не конвертирует.
- Тесты C++ собираются в отдельной папке `build-tests` (в `build/` тесты выключены):
  - `cmake -S /Volumes/Storage/Projects/WhiteoutFlakes -B /Volumes/Storage/Projects/WhiteoutFlakes/build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DWDX_BUILD_TESTS=ON` (один раз);
  - затем `cmake --build /Volumes/Storage/Projects/WhiteoutFlakes/build-tests --target unity_export_test`;
  - бинарник: `build-tests/tests/unity_export_test`.
- Тесты Unity: `/Users/cheremisov/.unity/bin/unity test /Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed --mode EditMode|PlayMode -o <results.xml>`. Нужен GPU, флаг `-nographics` не ставится.
- Все команды Bash — с абсолютными путями.

## Review Focus

1. **Трек, у которого ключи есть в другой последовательности, но нет в этой.** WC3 берёт не статическое значение, а значение по умолчанию: альфа 1, цвет 0 (`mdx_model_adapter.cpp` ~820–1000). Ожидаемое поведение — константный ключ этого значения. Тест — Task 4: `default value when keys live only in another sequence`.
2. **Одинаковые имена узлов или имена с `/`.** Unity ищет узлы по пути через `/`. Ожидаемое поведение — экспортёр переименовывает узлы в staged-документе до записи FBX (`name`, `name#2`, `/` → `_`), а JSON ссылается на итоговые имена. Тест — Task 3: `duplicate and slash node names stay addressable`.
3. **Последовательность нулевой длины и глобальная последовательность длиной 0.** Ожидаемое поведение — нет деления на ноль; клип из одного константного ключа, длина `1/60` с. Тест — Task 5: `zero-length sequences bake to a constant clip`.
4. **Повторный экспорт в ту же папку**, когда текстур или последовательностей стало меньше. Ожидаемое поведение — пакет совпадает со свежим экспортом: устаревшие PNG экспортёра удалены, чужие файлы не тронуты. Тест — Task 1: `re-export removes stale textures it wrote`.
5. **Текстура не найдена провайдером.** Ожидаемое поведение — пакет всё равно пишется; в отчёте строка со слоем и путём; импортёр подставляет fallback-текстуру и пишет предупреждение. Тесты: Task 1 `missing texture is reported, not fatal`; Task 11 `missing texture falls back with a warning`.

---

## Структура файлов

C++ (`tools/editor/export/unity/`):

| Файл | Ответственность |
|---|---|
| `unity_export.h/.cpp` | `ExportModelAsUnity`: пакет целиком — FBX, PNG, JSON, отчёт, чистка устаревших файлов |
| `unity_space.h/.cpp` | Перевод WC3 → Unity: позиции, кватернионы, масштаб, разложение матрицы в TRS |
| `unity_nodes.h/.cpp` | Узлы: имена, иерархия, bind TRS, флаги, связь геосет → FBX-меш |
| `unity_curves.h/.cpp` | `mdx::Track` → кривые Unity (ключи, касательные, окно последовательности) |
| `unity_clips.h/.cpp` | Клипы на последовательность: TRS узлов, кватернионы с прореживанием, DontInherit, глобальные последовательности |
| `unity_materials.h/.cpp` | Слои: состояние рендера из `bls::*`, кривые альфы/цвета/UV/TextureID, заменяемые текстуры |
| `unity_gamma.h/.cpp` | sRGB ↔ линейный и оценка ошибки гамма-эмуляции §6.10 |
| `unity_report.h/.cpp` | Строки отчёта о потерях: `report.txt` и массив в JSON |

Тесты: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h` (синтетические модели), `tests/unity_curve_eval.h` (вычисление кривых «как Unity»).

Unity:
- `unity/com.icheremisov.wc3-effects/` — `Runtime/`, `Editor/`, `Shaders/`, `Tests/Editor/`, `Tests/Runtime/`;
- `unity/Wc3EffectsTestbed/`.

Скрипты: `scripts/unity_frame_compare.py`.

---

### Task 1: Каркас пакета экспорта

**Files:**
- Create: `tools/editor/export/unity/unity_export.h`, `unity_export.cpp`, `unity_report.h`, `unity_report.cpp`
- Modify: `tools/editor/export/export_options.h` (рядом с `FbxExportOptions`, ~490), `CMakeLists.txt` (~2240), `tests/CMakeLists.txt` (после ~966, и `WDX_CONVERT_HEADERS`)
- Test: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h`

**Interfaces:**
- Produces:
  ```cpp
  struct UnityExportOptions {          // export_options.h, с reflect() по образцу FbxExportOptions
      f32 unitScale = 1.0f / 128.0f;
      f32 rotationSampleHz = 60.0f;
      f32 rotationToleranceDeg = 0.05f;
      u32 teamColor = 0;               // индекс игрока, 0 = красный
      f32 gammaBackground = 0.16f;     // B из §6.10
      bool reference = false;          // §7.2, на этапе 1 не используется
      std::vector<ClipPick> clips;     // пусто = все последовательности
  };
  // unity_export.h, namespace whiteout::flakes::tools::unity_export
  struct UnityExportResult { bool ok = false; std::filesystem::path folder; std::vector<std::string> report; std::string error; };
  UnityExportResult ExportModelAsUnity(const ExportSubject& subject, const UnityExportOptions& options);
  // unity_report.h
  class UnityReport { public: void Add(std::string_view area, std::string_view item, std::string_view text);
                      const std::vector<std::string>& Lines() const; };
  ```
- Пакет, который пишет `ExportModelAsUnity(subject, options)` в папку `subject.outPath`:

  | Путь | Содержимое |
  |---|---|
  | `<stem>.wc3fx` | JSON |
  | `<stem>.fbx` | меши, skin, узлы в bind pose, без анимации |
  | `textures/*.png` | текстуры |
  | `report.txt` | отчёт о потерях |

  `stem` = `subject.modelName`.
- Верх JSON:
  ```
  {"schemaVersion":1,"generator":"WhiteoutFlakes","unitScale":…,"uvFlipV":bool,
   "textures":[…],"nodes":[…],"geosets":[…],"layers":[…],"sequences":[…],"globalSequences":[…],
   "cameras":[…],"report":[…]}
  ```
  Каждый массив наполняет своя задача.

- [ ] **Step 1: Написать фикстуры и падающие тесты**

  В `unity_export_fixtures.h`, `namespace unity_fixtures`, собрать `mdx::Model QuadEffect()`:
  - один геосет-квадрат, одна кость;
  - один материал, один слой Blend;
  - текстура `Textures\Quad.blp`;
  - последовательности `Birth` 0–333, `Stand` 333–1333 и `Death` 1333–2000;
  - `NonLooping` у Birth и Death.

  Образец — `QuadModel()` в `tests/gltf_integration_test.cpp:37`. Текстура отдаётся через провайдер в памяти, по образцу `viewer_convert_test.cpp`, а при его отсутствии — файлом BLP рядом с моделью: `EncodeClassicBlp` из `texture_codec.h`, `basePath` адаптера.

  Тесты (тег `[unity]`):
  - `package has fbx, wc3fx, png and report`:
    - все четыре пути существуют;
    - `Parse(wc3fx).ok`, `schemaVersion == 1`;
    - `unitScale == Approx(1/128.)`;
    - `io::ParseFbxFile(fbx)` не содержит `AnimationStack`.
  - `re-export removes stale textures it wrote`:
    1. экспорт модели с двумя текстурами;
    2. в `textures/` подбрасывается `keep.txt`;
    3. экспорт той же модели с одной текстурой в ту же папку.

    Ожидание: в `textures/` ровно одна PNG и `keep.txt`.
  - `missing texture is reported, not fatal`:
    - у модели путь текстуры не резолвится;
    - `ok == true`;
    - в `report` есть строка с этим путём;
    - в `report.txt` она же.
  - `fbx uv orientation is recorded`:
    - `uvFlipV` в JSON совпадает с фактом: V вершины в прочитанном FBX равна `1 − v` из MDX;
    - сейчас FBX-экспорт переворачивает V (`fbx_export.cpp:613`), поэтому ожидается `true`.

- [ ] **Step 2: Подключить тест к CMake и убедиться, что он падает**

  В `tests/CMakeLists.txt` по образцу `viewer_convert_test` (961–966):
  ```cmake
  wdx_add_test(unity_export_test unity_export_test.cpp)
  target_link_libraries(unity_export_test PRIVATE WhiteoutFlakesConvert)
  target_include_directories(unity_export_test PRIVATE "${WhiteoutFlakes_SOURCE_DIR}/tools/editor" "${WhiteoutFlakes_SOURCE_DIR}/tools/common")
  ```
  Run: `cmake --build /Volumes/Storage/Projects/WhiteoutFlakes/build-tests --target unity_export_test`
  Expected: ошибка компиляции — нет `unity/unity_export.h`.

- [ ] **Step 3: Реализовать `ExportModelAsUnity`**

  FBX — по шаблону `ExportModelAsFbx` (`fbx_export.cpp:37-123`) со следующими настройками:
  - `axes = YUp`;
  - `units` — сантиметры, `unitScaleFactor = 1`;
  - `version = 7400`, `triangulate = true`;
  - все клипы `InterchangeStaging.clips` передаются как `ClipPick{clip, false}`, чтобы в FBX не осталось анимации.

  PNG пишет `WriteInterchangeImages` в `textures/`.

  Чистка при повторном экспорте:
  - удаляются только PNG, перечисленные в `textures` прошлого `.wc3fx` из этой папки;
  - чужие файлы не трогаются.

  JSON собирается через `json::Value`, запись — `json::Write`. `report.txt` — по строке на запись.

  Ранний выход с `error`:
  - субъект не `MdxModelAdapter` → `"unity export: classic MDX only"`;
  - модель с эмиттерами PE2/лент/PE1/событиями пишется, но каждый такой узел даёт строку отчёта `"<тип> <имя>: not exported in stage 1"`.

- [ ] **Step 4: Прогнать тесты**

  Run: `/Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/unity_export_test "[unity]"`
  Expected: все тесты PASS.

- [ ] **Step 5: Commit**

  ```bash
  git add tools/editor/export/unity/unity_export.h tools/editor/export/unity/unity_export.cpp tools/editor/export/unity/unity_report.h tools/editor/export/unity/unity_report.cpp tools/editor/export/export_options.h CMakeLists.txt tests/CMakeLists.txt tests/unity_export_test.cpp tests/unity_export_fixtures.h
  git commit -m "Unity export: package skeleton (FBX bind pose, PNG, wc3fx, report)"
  ```

### Task 2: Пространство Unity

**Files:**
- Create: `tools/editor/export/unity/unity_space.h`, `unity_space.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt` (`WDX_CONVERT_HEADERS`)
- Test: `tests/unity_export_test.cpp`

**Interfaces:**
- Produces (`namespace …::unity_export`):
  ```cpp
  struct UnitySpace { f32 unitScale; };
  Vector3f ToUnityPosition(const UnitySpace&, const Vector3f& wc3);   // (−y, z, x)·unitScale
  Vector3f ToUnityDirection(const Vector3f& wc3);                      // (−y, z, x), без масштаба
  Quaternion ToUnityRotation(const Quaternion& wc3);                   // ожидается (qy, −qz, −qx, qw)
  Vector3f ToUnityScale(const Vector3f& wc3);                          // (sy, sz, sx)
  struct UnityTrs { Vector3f t; Quaternion r; Vector3f s; f32 shear = 0; };
  UnityTrs DecomposeToUnity(const UnitySpace&, const Matrix44f& wc3Local); // shear — норма недиагональной части, для отчёта
  ```

- [ ] **Step 1: Падающие тесты**
  - `rotation maps like the position basis`: для 1000 случайных пар (единичный `q`, вектор `v`), с фиксированным сидом: `ToUnityDirection(rotate(q, v)) ≈ rotate(ToUnityRotation(q), ToUnityDirection(v))`, допуск 1e-5.
  - `handedness flips`: детерминант матрицы базиса = −1; `ToUnityPosition({1,0,0}) == {0,0,1/128}`; `({0,1,0}) == {−1/128,0,0}`; `({0,0,1}) == {0,1/128,0}`.
  - `decompose round-trips`:
    - 1000 случайных TRS (масштаб 0.1–10, без сдвига);
    - матрица собирается как `io::Vec3QuatScaleToMatrix44f(t, r, s, {0,0,0})`;
    - `DecomposeToUnity` даёт `ToUnity*` от исходных: позиции 1e-5, угол 0.05°, `shear < 1e-5`.

- [ ] **Step 2: Убедиться, что падают** — `cmake --build …/build-tests --target unity_export_test`: ошибка компиляции.
- [ ] **Step 3: Реализовать `unity_space.cpp`.** Матрица переводится как `M·A·Mᵀ` с базисом `M`, затем полярное разложение. Кватернион — из ортонормированной части через `Quaternion` WhiteoutLib.
- [ ] **Step 4: Прогнать** — `…/unity_export_test "[unity]"`: PASS.
- [ ] **Step 5: Commit** — `unity_space.h`, `unity_space.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/unity_export_test.cpp`; сообщение `Unity export: WC3 to Unity space conversion`.

### Task 3: Узлы и иерархия

**Files:**
- Create: `tools/editor/export/unity/unity_nodes.h`, `unity_nodes.cpp`
- Modify: `unity_export.cpp` (вызов до `toFbx` и запись `nodes` / `geosets`), CMake (оба файла)
- Test: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h` (+ `HierarchyEffect()`)

**Interfaces:**
- Consumes: `ToUnityPosition`, `ToUnityRotation`, `ToUnityScale` (Task 2).
- Produces:
  ```cpp
  struct UnityNode { std::string name; i32 parent = -1; u32 objectId; u32 flags;  // mdx Node flags как есть
                     Vector3f bindT; Quaternion bindR; Vector3f bindS; std::string kind; }; // kind: bone|helper|attachment|emitter|light|event|collision
  struct UnityNodeTable { std::vector<UnityNode> nodes; std::unordered_map<u32, u32> byObjectId;
                          std::vector<std::string> geosetMeshNames; };            // индекс геосета → имя меша в FBX
  UnityNodeTable BuildNodeTable(const mdx::Model&, wem::Document& staged, const UnitySpace&, UnityReport&);
  ```
  `BuildNodeTable` переименовывает узлы и меши прямо в `staged`, поэтому вызывается **до** `FbxConverter::toFbx`.

  Bind TRS: `t = ToUnityPosition(pivot − parentPivot)`, `r = identity`, `s = (1,1,1)`. Вывод — §6.1: при локальной матрице `T(−p)·S·R·T(p+t)` кадр объекта — это `T(p − p_parent + t)·R·S`.

  JSON `nodes[i]`:
  ```
  {"name","parent","kind","billboard":{"mode":"full|lockX|lockY|lockZ|none","cameraAnchored":bool},
   "dontInherit":{"t","r","s"},"bind":{"t":[3],"r":[4],"s":[3]}}
  ```
  JSON `geosets[g]` = `{"mesh": "<имя в FBX>", "skinned": bool}`.

- [ ] **Step 1: Падающие тесты**
  - `bind pose matches the hierarchy`. Модель `HierarchyEffect()`: цепочка из трёх костей с разными pivot, хелпер, attachment `Origin Ref`, billboard-кость. Для каждого узла мировая позиция по цепочке bind-TRS из JSON (простая композиция TRS в тесте) совпадает с `ToUnityPosition` pivot'а из `MdxHierarchy` в bind pose (`bindPose = true`), допуск 1e-5.
  - `duplicate and slash node names stay addressable`:
    - два узла `Bone` и один `A/B`;
    - имена в JSON уникальны и без `/`;
    - каждое имя JSON встречается среди имён `Model` прочитанного FBX ровно один раз.
  - `geoset mesh names exist in the fbx`: каждое `geosets[g].mesh` есть среди мешей FBX.
  - `billboard flags are carried`: у billboard-кости `mode == "full"`; у узла с LockZ — `"lockZ"`.

- [ ] **Step 2: Убедиться, что падают.**
- [ ] **Step 3: Реализовать `BuildNodeTable`.** Узлы — в порядке `objectId`, как их нумерует MDX-конвертер (`mdx_converter.cpp:243-290`). `kind` берётся из чанка-источника. Уникализация имён: первое вхождение без суффикса, дальше `#2`, `#3`…
- [ ] **Step 4: Прогнать** — PASS.
- [ ] **Step 5: Commit** — `Unity export: node table, unique names, bind pose`.

### Task 4: Кривые Unity из треков WC3

**Files:**
- Create: `tools/editor/export/unity/unity_curves.h`, `unity_curves.cpp`; `tests/unity_curve_eval.h`
- Modify: CMake (оба файла)
- Test: `tests/unity_export_test.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct UnityKey { f32 time; f32 value; f32 inSlope; f32 outSlope; };   // время в секундах от начала клипа
  using UnityCurve = std::vector<UnityKey>;
  struct SeqWindow { i32 startMs; i32 endMs; };
  // По компоненте на кривую. defaultValue — значение WC3, когда в окне нет ключей.
  UnityCurve BakeScalar(const mdx::Track<f32>&, SeqWindow, f32 defaultValue, f32 scale = 1.0f);
  std::array<UnityCurve, 3> BakeVector(const mdx::Track<Vector3f>&, SeqWindow, Vector3f defaultValue,
                                       const std::function<Vector3f(Vector3f)>& map);   // map = ToUnityPosition / ToUnityScale / перестановка BGR→RGB
  UnityCurve BakeStep(const mdx::Track<u32>&, SeqWindow, u32 defaultValue);             // константные касательные
  ```
  Касательные: `inf` в `inSlope`/`outSlope` = ступенька, это та же константная касательная, что у Unity.

  Перевод интерполяции:

  | WC3 | Unity |
  |---|---|
  | None | ступенька |
  | Linear | наклон хорды |
  | Hermite | `slope = tan / (t1 − t0)` |
  | Bezier | `out = 3·(outTan − v0)/dt`, `in = 3·(v1 − inTan)/dt` |

  Граничные ключи на `0` и `end − start` вычисляются через `io::EvaluateTrack*`. Так переносятся заворот по краю окна и экстраполяция до первого ключа (§6.3).

- `tests/unity_curve_eval.h` — `f32 EvalUnityCurve(const UnityCurve&, f32 t)`: кубический Эрмит Unity (`weightedMode = None`). При бесконечном наклоне любой из сторон сегмент держит значение левого ключа. Это тестовый оракул, в продукт он не попадает.

- [ ] **Step 1: Падающие тесты**
  - `hermite and bezier match the renderer`:
    - для каждого типа интерполяции, на треках из 2–6 ключей со случайными значениями и касательными (фиксированный сид);
    - `EvalUnityCurve(Bake…, t)` против `io::EvaluateTrackF32(track, startMs + t·1000, startMs, endMs, def)`;
    - 1000 точек на трек, допуск 1e-5 · max(1, |v|).
  - `vector tracks map per component`: `BakeVector` с `ToUnityPosition` против `ToUnityPosition(io::EvaluateTrackVec3(…))`, 1000 точек, 1e-5.
  - `step tracks hold the lower key`: u32-трек (TextureID) против `io::EvaluateTrackU32`, точное совпадение в 1000 точках, включая сами времена ключей.
  - `default value when keys live only in another sequence`: альфа-трек с ключами только в Stand; `BakeScalar` для Birth с `defaultValue = 1` даёт один ключ со значением 1.
  - `keys outside the window are ignored, edges wrap`: ключи до и после окна; значение на краях = `EvaluateTrackF32` на краях.
  - `global sequence window`: трек с `globalSequenceId`, окно `[0, gsLength]`. `BakeScalar` против `EvaluateTrackF32` при времени из `io::GlobalSequenceTime`, 1000 точек.

- [ ] **Step 2: Убедиться, что падают.**
- [ ] **Step 3: Реализовать `unity_curves.cpp`.** Кривая строится из ключей в окне, граничные ключи — из вычислителя. Касательные граничных ключей = наклоны того сегмента WC3, который их содержит; их вычисляют те же формулы Эрмита/Безье, применённые к разрезанному сегменту (де Кастельжо по параметру разреза). Обычное сечение по времени тут не годится.
- [ ] **Step 4: Прогнать** — PASS.
- [ ] **Step 5: Commit** — `Unity export: WC3 tracks to Unity curves`.

### Task 5: Клипы узлов

**Files:**
- Create: `tools/editor/export/unity/unity_clips.h`, `unity_clips.cpp`
- Modify: `unity_export.cpp` (запись `sequences`, `globalSequences`), CMake (оба файла)
- Test: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h` (+ `AnimatedEffect()`)

**Interfaces:**
- Consumes: `UnityNodeTable` (Task 3), `BakeVector` и `SeqWindow` (Task 4), `DecomposeToUnity` (Task 2).
- Produces:
  ```cpp
  struct NodeCurves { u32 node; std::array<UnityCurve,3> t; std::array<UnityCurve,4> r; std::array<UnityCurve,3> s; };
  struct UnityClip { std::string name; f32 length; bool loop; f32 rarity; f32 moveSpeed;
                     std::vector<NodeCurves> nodes; json::Value materials; }; // materials заполняет Task 6
  std::vector<UnityClip> BakeSequences(const mdx::Model&, const UnityNodeTable&, const UnitySpace&,
                                       const UnityExportOptions&, UnityReport&);
  std::vector<UnityClip> BakeGlobalSequences(...);   // те же аргументы; по клипу на глобальную последовательность, loop = true
  ```
  Правила по виду узла:

  | Узел | Перенос |
  |---|---|
  | Обычный | `t` и `s` — ключ-в-ключ через `BakeVector`. `t` = `ToUnityPosition(pivot − parentPivot + track)`: константа `pivot − parentPivot` прибавляется к значениям и не трогает наклоны. `r` — сэмплирование. |
  | С `DontInherit*` | Все TRS — сэмплирование: мир берётся из `MdxHierarchy::Evaluate`, затем `local = parentWorld⁻¹·world` → `DecomposeToUnity`. При `shear > 1e-4` — строка отчёта. |
  | Под глобальной последовательностью | Попадает в клип своей глобальной последовательности, а не в клипы последовательностей. |

  Сэмплирование вращения:
  1. сетка `1/rotationSampleHz` плюс времена исходных ключей;
  2. значение — через `io::EvaluateTrackQuat`, затем `ToUnityRotation`;
  3. знаки соседних кватернионов выравниваются (dot ≥ 0);
  4. касательные линейные;
  5. жадное прореживание: ключ удаляется, пока угловая ошибка nlerp-оценки (так Unity интерполирует 4 линейные кривые и нормализует) во всех исходных сэмплах ≤ `rotationToleranceDeg`.

  JSON `sequences[k]`:
  ```
  {"name","length","loop","rarity","moveSpeed",
   "curves":[{"node":i,"prop":"localPosition.x|…|localRotation.w|localScale.z","keys":[[t,v,in,out],…]}],
   "materialCurves":[…Task 6…]}
  ```
  `globalSequences` — та же форма.

- [ ] **Step 1: Падающие тесты**
  - `node world transforms match the hierarchy`:
    - модель `AnimatedEffect()`: цепочка с Hermite-переносом, Bezier-масштабом и Linear-вращением, узел с DontInherit Rotation, узел под глобальной последовательностью;
    - по 1000 времён на каждую последовательность;
    - мир каждого узла собирается из кривых JSON (`EvalUnityCurve`, кватернион нормализуется) композицией TRS вверх по `parent`;
    - эталон — `MdxHierarchy::Evaluate` при том же времени, через `ToUnityPosition` / `ToUnityRotation`;
    - допуски: позиция 1e-5, угол 0.05°.
  - `rotation reduction stays within tolerance`: после прореживания число ключей меньше числа сэмплов; ошибка nlerp ≤ 0.05° в 1000 точках против `EvaluateTrackQuat`.
  - `zero-length sequences bake to a constant clip`: Stand с `intervalStart == intervalEnd` и глобальная последовательность длины 0. В каждой кривой один ключ, `length == 1/60`, NaN нет.
  - `sequence metadata`: Birth `loop == false`; Stand `loop == true`; `rarity` и `moveSpeed` перенесены.

- [ ] **Step 2: Убедиться, что падают.**
- [ ] **Step 3: Реализовать `unity_clips.cpp`.**
- [ ] **Step 4: Прогнать** — PASS.
- [ ] **Step 5: Commit** — `Unity export: per-sequence node clips, DontInherit recompute, global sequences`.

### Task 6: Слои материалов и оценка гамма-ошибки

**Files:**
- Create: `tools/editor/export/unity/unity_materials.h`, `unity_materials.cpp`, `unity_gamma.h`, `unity_gamma.cpp`
- Modify: `unity_clips.cpp` (кривые материалов в клипах), `unity_export.cpp` (`textures`, `layers`), CMake (оба файла)
- Test: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h` (+ `LayeredEffect()`)

**Interfaces:**
- Consumes:
  - `renderer::bls::FromMdxLayer(filterMode, matFlags, GxShaderID::SD)`, `FilterToGxAlpha`, `FilterToDisables`, `kAlphaKeyRef`;
  - `ResolveLayerMaterial(DepthFill::None, base, isOpaqueFading, color)` — `src/renderer/bls/layer_material.h`;
  - `BlendFor(GxMatAlpha)` — `src/renderer/bls/bls_pso_builder.h:140`;
  - `BakeScalar`, `BakeVector`, `BakeStep` (Task 4).
- Produces:
  ```cpp
  // unity_gamma.h
  f32 SrgbToLinear(f32 g); f32 LinearToSrgb(f32 l);                     // кусочная sRGB, как в Unity
  struct GammaError { f32 maxAbs8; f32 mean8; };                          // в единицах 8-битного гамма-значения
  GammaError EstimateGammaError(renderer::bls::GxMatAlpha mode, f32 background);  // сетка s, a ∈ [0,1] шаг 1/32
  ```
  `EstimateGammaError`:
  - Эталон WC3 считается в гамме по факторам `BlendFor`.
  - Эмуляция считается в линейном так, как это сделает шейдер (§6.10):
    - Opaque / AlphaKey → `lin(s)`;
    - Modulate → `lin(d)·lin(s)`;
    - Mod2X → `lin(d)·lin(2s)`;
    - Add → `lin(d) + lin(B + s·a) − lin(B)`;
    - Blend → `lin(d)·(1−a) + lin(s)·a`.
  - Результат переводится в гамму через `LinearToSrgb` и сравнивается с эталоном.

  JSON `layers[j]`:
  ```
  {"geoset","material","layer","renderQueueOffset", "filterMode", "gxAlpha":"Opaque|AlphaKey|Blend|Add|Modulate|Modulate2X",
   "srcBlend","dstBlend","alphaRef","zWrite","zTest":"LessEqual|Always","cull":"Back|Off","unshaded","unfogged",
   "promotable":bool,"promoted":{…те же поля состояния после ResolveLayerMaterial…},
   "texture": index|-1, "replaceable": 0|1|2|n, "textureIds":[…] , "uvAnimation": index|-1,
   "static":{"layerAlpha","geosetAlpha","geosetColor":[3]}}
  ```
  `srcBlend` / `dstBlend` — имена `UnityEngine.Rendering.BlendMode`, переведённые из `BlendFor` один к одному.

  JSON `textures[i]` = `{"png":"textures/<имя>.png","wrapU":bool,"wrapV":bool,"replaceable":n}`. Wrap — как `SamplerAssetManager::WrapVariant`: бит 1 → U Repeat, иначе Clamp; бит 2 → V.

  Кривые материалов в клипе (`materialCurves`):
  ```
  {"layer":j,"prop":"_LayerAlpha|_GeosetAlpha|_GeosetColor.r|g|b|_UvT.x|y|z|_UvS.x|y|z|_UvR.x|y|z|w|_TexIndex","keys":[…]}
  ```
  - Цвет геосета приходит в BGR и переставляется в RGB.
  - Умолчания вне окна, как в адаптере: альфа 1, цвет 0.
  - `_UvR` сэмплируется как вращение в Task 5.
  - `_TexIndex` — через `BakeStep`.

  Заменяемые текстуры 1 и 2 резолвятся тем же провайдером, что во вьюере, по индексу `teamColor`, и пишутся PNG. Если резолва нет — строка отчёта и `"replaceable"` без PNG; цвет игрока 0 = (255, 3, 3).

  Отчёт для каждого слоя Blend и Add пишет `EstimateGammaError` на фонах `{0.0, B, 0.5}`.

- [ ] **Step 1: Падающие тесты**
  - `layer state comes from the renderer tables`:
    - модель `LayeredEffect()`: 7 слоёв с filterMode 0–6 плюс флаги TwoSided, NoDepthTest, NoDepthSet, Unshaded, Unfogged;
    - для каждого слоя `srcBlend` / `dstBlend` / `zWrite` / `alphaRef` / `cull` в JSON = значения `FromMdxLayer` + `BlendFor`, переведённые в имена.

    Таблица проверки:

    | filterMode | gxAlpha | srcBlend / dstBlend | zWrite | alphaRef |
    |---|---|---|---|---|
    | 1 | AlphaKey | — | — | 192/255 |
    | 2 | — | SrcAlpha / OneMinusSrcAlpha | off | — |
    | 3, 4 | — | SrcAlpha / One | — | — |
    | 6 | — | DstColor / SrcColor | — | — |
  - `promotion state matches ResolveLayerMaterial`: у слоя AlphaKey `promoted.gxAlpha == "Blend"` и `promoted.alphaRef == 192/255`; у слоя Blend `promotable == false`.
  - `material curves match the adapter`: `_LayerAlpha`, `_GeosetAlpha` и `_GeosetColor.*` из клипа (через `EvalUnityCurve`) против значений, которые `MdxModelAdapter` отдаёт рендереру в те же моменты (публичный API адаптера, по которому рендерер берёт альфу и цвет геосета). 1000 точек, допуск 1/255 по цвету, 1e-5 по альфе.
  - `uv animation and texture flipbook`: `_UvT`/`_UvS` ключ-в-ключ против `EvaluateTrackVec3`; `_TexIndex` против `EvaluateTrackU32`.
  - `wrap flags follow the sampler`: текстура с флагами 1 → `wrapU && !wrapV`.
  - `gamma error estimate`:
    - `EstimateGammaError(Opaque, *)` < 0.5;
    - `Add` при фоне B < 0.5;
    - `Add` при фоне 0.5 > 1;
    - `Blend` при фоне 0 > 1;
    - `SrgbToLinear(LinearToSrgb(x)) ≈ x` в 1000 точках, 1e-6.

- [ ] **Step 2: Убедиться, что падают.**
- [ ] **Step 3: Реализовать `unity_materials.cpp` и `unity_gamma.cpp`.**
  - Порядок слоёв: `renderQueueOffset` = порядок рисования WC3. Внутри геосета это порядок слоёв; между материалами — `priorityPlane`. Порядок рисования сверяется с `geoset_pass_bls.h` (~99–160).
  - Если API адаптера для альфы и цвета геосета в один момент времени недоступен снаружи, сделать вынос по правилу из Global Constraints.
- [ ] **Step 4: Прогнать** — PASS.
- [ ] **Step 5: Commit** — `Unity export: material layers from renderer state, material curves, gamma error estimate`.

### Task 7: Камеры и фикстуры для Unity

**Files:**
- Modify: `unity_export.cpp` (запись `cameras`), `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h`
- Create: `unity/Wc3EffectsTestbed/.gitignore` (строка `Assets/Wc3Fixtures/`; остальное — в Task 9)

**Interfaces:**
- JSON `cameras[i]`:
  ```
  {"name","position":[3],"target":[3],"fovDiagonal":rad,"near","far"}
  ```
  Позиции — `ToUnityPosition`. `near` и `far` умножены на `unitScale`.

  Вертикальный FOV при соотношении сторон `a` Unity считает как `2·atan(tan(0.5·fovDiagonal / sqrt(a²+1)))`. Это `Camera::VerticalFovAt` (`src/renderer/camera.h:411`); формулу повторяет только тестбед, и тест Task 12 сверяет её с эталоном C++.
- Скрытый тест `[.fixtures]` пишет в `$WC3FX_FIXTURE_DIR` по папке на модель: `QuadEffect`, `HierarchyEffect`, `AnimatedEffect`, `LayeredEffect`, `CompareEffect`.

  В каждой папке:
  - `<имя>.mdx` (через `whiteout::mdx::Writer`) и его BLP — для вьюера;
  - пакет экспорта;
  - `expected.json`.

  `expected.json`:
  ```
  {"nodeWorld":[{"seq","time","node","t":[3],"r":[4]}…],              // MdxHierarchy → Unity-пространство
   "billboard":[{"camEye":[3],"camForward":[3],"camUp":[3],"seq","time","node","r":[4]}…],  // с MdxBillboardCamera, в Unity-пространстве
   "fovVertical":[{"aspect","rad"}…],
   "gamma":[{"mode","background","s":[3],"a","expected8":[3]}…]}     // эталон WC3 в 8-битной гамме
  ```

  `CompareEffect` — модель для покадрового сравнения:
  - камера `Camera01`;
  - три unshaded-геосета со слоями None, Blend и Additive;
  - анимация переноса, вращения, альфы и UV.

  Освещённые слои в сравнение не входят: их модель освещения в Unity приближённая.

- [ ] **Step 1: Падающий тест** `camera is exported in unity space`: камера модели с `position (100, 0, 50)` даёт в JSON `position == ToUnityPosition(...)`; `fovDiagonal` равен исходному.
- [ ] **Step 2: Убедиться, что падает.**
- [ ] **Step 3: Реализовать запись камер и тест `[.fixtures]`.** Тест пропускается с сообщением, если переменная окружения не задана.
- [ ] **Step 4: Прогнать оба**
  - Run: `…/unity_export_test "[unity]"` — PASS.
  - Run: `WC3FX_FIXTURE_DIR=/Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed/Assets/Wc3Fixtures …/unity_export_test "[.fixtures]"`
  - Expected: PASS; в папке пять подпапок, в каждой `.mdx`, `.wc3fx`, `.fbx` и `expected.json`.
- [ ] **Step 5: Commit** — `tools/editor/export/unity/unity_export.cpp tests/unity_export_test.cpp tests/unity_export_fixtures.h unity/Wc3EffectsTestbed/.gitignore`; сообщение `Unity export: model cameras, Unity fixture generator`.

### Task 8: Подключение к вьюеру, CLI и MCP

**Files:**
- Modify:
  - `tools/editor/export/model_export_service.h` (~106, ~259, ~275) и `.cpp` (~810, ~1090);
  - `tools/editor/ui/export_dialogs.h` (~249, ~351) и `.cpp` (~941, ~1000, ~1798);
  - `tools/editor/ui/menu_bar.cpp:194`, `tools/editor/ui/ribbon.cpp:422`;
  - `resources/lang/*.ini` (11 файлов);
  - `tools/editor/cli/cli_options.h` (~243, ~447) и `.cpp` (~609, ~1264);
  - `tools/editor/cli/cli_commands.cpp` (~76, ~225);
  - `tools/editor/mcp/tools_edit.cpp` (~572–652);
  - `README.md:228`.
  - Точные пути `menu_bar.cpp`, `ribbon.cpp` и `export_dialogs.*` найти через `git ls-files | grep`.
- Test: `tests/unity_export_test.cpp`

**Interfaces:**
- Consumes: `ExportModelAsUnity` и `UnityExportOptions` (Task 1).
- Produces:
  - `ExportOutcome ModelExportService::ExportUnity(const std::filesystem::path& folder, const UnityExportOptions&)`;
  - `ExportRun PrepareUnity(...)` — по образцу `ExportFbx` / `PrepareFbx`;
  - флаг `caps.exportUnity` = `caps.exportWem` и «фокус — классический MDX»;
  - CLI `--export-unity <dir>` (`Group::Conversion`, `ROW_PATH(convert.unityPath)`) → `RunMode::ExportUnity` → `logged("Export Unity", exports.ExportUnity(...))`;
  - подфлаги `--unity-scale <f>` и `--unity-rot-tol <deg>` (`ROW_FLOAT`);
  - MCP `RunDocSave`: путь с расширением `.wc3fx` → папка = родитель, `Patched<UnityExportOptions>`. Расширение дописывается в сообщение об ошибке неподдерживаемого формата.
- Строки (11 каталогов):
  - `menu.file.export_unity` — en «Export Unity effect…», ru «Экспорт эффекта в Unity…»;
  - `dialog.unity.title`;
  - `dialog.unity.scale`;
  - `dialog.unity.rotation_tolerance`;
  - `dialog.unity.team_color`;
  - `dialog.unity.sequences`.

  Остальные 9 языков — перевод, не копия английского.

- [ ] **Step 1: Падающий тест** `cli exports a unity package`. Через `ModelExportService` на `MdxModelAdapter(QuadEffect())` по образцу `viewer_convert_test.cpp:727-743`: `ExportUnity(dir, {})` возвращает успех, в `dir` есть `.wc3fx`.
- [ ] **Step 2: Убедиться, что падает.**
- [ ] **Step 3: Реализовать сервис, диалог, меню, ленту, CLI, MCP, README и строки.** Диалог — `ui::OptionsModal<UnityChoices>` по образцу `FbxChoices` с выбором папки вместо файла; последовательности — `PrepareClipChoices(..., ClipNaming::Own)`.
- [ ] **Step 4: Прогнать**
  - `…/unity_export_test "[unity]"` — PASS.
  - Тест паритета каталогов (`ctest --test-dir /Volumes/Storage/Projects/WhiteoutFlakes/build-tests -R "lang|i18n|guide"`) — PASS.
  - Собрать вьюер: `cmake --build /Volumes/Storage/Projects/WhiteoutFlakes/build --target WhiteoutFlakesStandalone`. Затем прогнать `/Volumes/Storage/Projects/WhiteoutFlakes/build/standalone/WhiteoutFlakes.app/Contents/MacOS/WhiteoutFlakes <fixture>/QuadEffect.mdx --export-unity /private/tmp/…/out` (путь к exe сверить по сборке). Выход 0, пакет на месте.
  - Открыть вьюер, вызвать «Экспорт эффекта в Unity…» на `QuadEffect.mdx`, снять скриншот диалога и посмотреть на него.
- [ ] **Step 5: Commit** — все перечисленные файлы явно; сообщение `Unity export: menu, ribbon, dialog, CLI --export-unity, MCP .wc3fx`.

### Task 9: Тестбед и каркас Unity-пакета

**Files:**
- Create в `unity/com.icheremisov.wc3-effects/`:
  - `package.json`:
    - `"name": "com.icheremisov.wc3-effects"`, `"unity": "6000.6"`;
    - dependencies: `com.unity.render-pipelines.universal 17.6.0`, `com.unity.visualeffectgraph 17.6.0`;
  - `Runtime/Wc3Effects.Runtime.asmdef`;
  - `Editor/Wc3Effects.Editor.asmdef`;
  - `Tests/Editor/Wc3Effects.Tests.Editor.asmdef`;
  - `Tests/Runtime/Wc3Effects.Tests.Runtime.asmdef`.
- Create в `unity/Wc3EffectsTestbed/`:
  - `Packages/manifest.json`:
    - URP 17.6.0, VFX Graph 17.6.0, `com.unity.test-framework 1.8.0`;
    - `"com.icheremisov.wc3-effects": "file:../../com.icheremisov.wc3-effects"`;
    - `"testables": ["com.icheremisov.wc3-effects"]`;
  - `ProjectSettings/ProjectVersion.txt` (`m_EditorVersion: 6000.6.7f1`);
  - `Assets/Editor/TestbedSetup.cs`;
- Modify: `unity/Wc3EffectsTestbed/.gitignore` (из Task 7): дописать `Library/ Temp/ Logs/ UserSettings/ obj/ *.csproj *.sln`.
- Test: `Tests/Editor/SmokeTests.cs`

**Interfaces:**
- `TestbedSetup.Apply()` (`-executeMethod`, идемпотентный) создаёт `Assets/Settings/PC_RPAsset`, `Mobile_RPAsset` и их рендереры со значениями allstars:

  | Параметр | PC | Mobile |
  |---|---|---|
  | HDR | on | on |
  | HDR precision | 32 bit | 32 bit |
  | MSAA | 4 | 1 |
  | renderScale | 1 | 0.8 |
  | colorGrading | LDR | LDR |

  Кроме того он:
  - ставит Linear color space;
  - заводит два уровня качества PC и Mobile;
  - назначает PC по умолчанию.

- [ ] **Step 1: Тест** `SmokeTests.ColorSpaceAndPipeline`:
  - `PlayerSettings.colorSpace == Linear`;
  - `GraphicsSettings.defaultRenderPipeline` — URP-ассет с `supportsHDR`;
  - у Mobile `renderScale == 0.8f`.
- [ ] **Step 2: Запустить до Setup — падает**
  - Run: `/Users/cheremisov/.unity/bin/unity test /Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed --mode EditMode -o /private/tmp/claude-501/wc3fx-edit.xml`
  - Expected: FAIL `ColorSpaceAndPipeline`.
- [ ] **Step 3: Прогнать Setup.** Unity 6000.6.7f1 в batchmode с `-executeMethod TestbedSetup.Apply -quit`, точную форму команды взять из `unity --help`. Закоммитить созданные `Assets/Settings/*` и `ProjectSettings/*`.
- [ ] **Step 4: Тест снова** — PASS.
- [ ] **Step 5: Commit** — пакетные файлы, `Packages/manifest.json`, `Packages/packages-lock.json`, `ProjectSettings/*`, `Assets/Settings/*`, `Assets/Editor/TestbedSetup.cs` (+ `.meta`), `.gitignore`; сообщение `Unity: testbed with allstars render settings, package skeleton`.

### Task 10: Шейдер `Wc3/Layer` с гамма-эмуляцией

**Files:**
- Create:
  - `unity/com.icheremisov.wc3-effects/Shaders/Wc3Layer.shader`;
  - `Shaders/Wc3Gamma.hlsl`;
  - `Runtime/Wc3LayerKeys.cs` (имена свойств и кейвордов).
- Test: `Tests/Editor/GammaPixelTests.cs`

**Interfaces:**
- Свойства шейдера:
  - текстуры и цвета: `_MainTex`, `_MainTexArray`, `_TexIndex`, `_TeamColor`, `_GeosetColor`;
  - альфа: `_GeosetAlpha`, `_LayerAlpha`, `_AlphaRef`;
  - UV: `_UvT`, `_UvS`, `_UvR`, `_UvFlipV`;
  - режим и состояние: `_GxAlpha`, `[Enum] _SrcBlend/_DstBlend`, `_ZWrite`, `[Enum] _ZTest`, `[Enum] _Cull`, `_Unshaded`, `_B`.
- Кейворды: `WC3_ADDITIVE_EMU`, `WC3_MOD2X`, `WC3_TEXARRAY`, `WC3_REPLACEABLE`.
- Цвет источника считается в гамме ровно как SD-шейдер WC3. Формулу переписать из `externals/Wc3Shaders/wc3_shaders/sd_classic_ps.slang`, включая Modulate, который берёт альфу из `.r` (`ResolveLayerMaterial`).
- Затем:
  1. `combined = _GeosetAlpha·_LayerAlpha`; `clip(combined − 0.004)`; `clip(a − _AlphaRef)`;
  2. вывод по таблице §6.10 через функции `Wc3Gamma.hlsl`.
- UV: `uvw = _UvFlipV ? (u, 1−v) : uv`. Формула `((uvw + T − 0.5)·S)` поворачивается кватернионом `_UvR` как `(u, v, 0)`, `+ 0.5`, затем обратный переворот.
- Неосвещённые слои: без освещения. Освещённые: Ламберт по main light URP + ambient. Освещение в пиксельные тесты не входит.

- [ ] **Step 1: Падающие тесты** `GammaPixelTests`. Для каждой записи `gamma` из `Assets/Wc3Fixtures/LayeredEffect/expected.json`:
  1. в линейный `RenderTexture` RGBAHalf заливается `lin(background)`;
  2. через `CommandBuffer.DrawMesh` полноэкранным квадом рисуется материал режима с однотонной 1×1-текстурой `s` и альфой `a`;
  3. `ReadPixels` → `LinearToSrgb` → ×255.

  Ожидания:
  - Opaque, AlphaKey, Modulate, Mod2X — расхождение ≤ 1 с `expected8`;
  - Additive при фоне = B — ≤ 1;
  - Blend и Additive на других фонах — ≤ `maxAbs8` из отчёта этого слоя + 1.

  Отдельный тест `Mod2XNeedsHdr`: формат RT `RGBAHalf`, результат > 1 перед конвертацией не обрезается.
- [ ] **Step 2: Запустить** — `unity test … --mode EditMode`: FAIL (шейдера нет).
- [ ] **Step 3: Реализовать шейдер.**
- [ ] **Step 4: Запустить** — PASS. Числа ошибок по режимам сохранить для отчёта задачи.
- [ ] **Step 5: Commit** — шейдер, hlsl, `Wc3LayerKeys.cs`, тесты, `.meta`; сообщение `Unity: Wc3/Layer shader with WC3 gamma blending emulation`.

### Task 11: Импортёр

**Files:**
- Create:
  - `Editor/Wc3EffectImporter.cs` (`[ScriptedImporter(1, "wc3fx")]`);
  - `Editor/Wc3PackagePostprocessor.cs` (`AssetPostprocessor`);
  - `Editor/Wc3EffectJson.cs` (DTO, `JsonUtility` или `Newtonsoft`, если он уже в зависимостях Unity 6);
  - `Runtime/Wc3EffectData.cs` (ScriptableObject).
- Test: `Tests/Editor/ImporterTests.cs`

**Interfaces:**
- `Wc3PackagePostprocessor`:
  - `OnPreprocessModel` для FBX с соседним `.wc3fx`:
    - `useFileScale = false`, `globalScale = json.unitScale`, `bakeAxisConversion = false`;
    - `importAnimation = false`, `materialImportMode = None`;
    - `importCameras = false`, `importLights = false`;
    - `animationType = Generic`, `optimizeGameObjects = false`.
  - `OnPreprocessTexture` для PNG в `textures/` пакета:
    - `sRGBTexture = true`, `alphaIsTransparency = false`;
    - mipmaps включены, filter Bilinear;
    - сжатие — по настройке импортёра, по умолчанию Uncompressed;
    - wrap — из `textures[i]`.
- `Wc3EffectImporter`:
  1. `ctx.DependsOnArtifact` на FBX и все PNG;
  2. экземпляр корня FBX;
  3. на слой — дочерний объект `L<j>_<geoset mesh>` с `MeshRenderer` или `SkinnedMeshRenderer`; меш и кости общие, из FBX;
  4. материал `Wc3/Layer` с состоянием из JSON; плюс вариант `promoted`, если слой `promotable`;
  5. `AnimationClip` на последовательность и глобальную последовательность через `AnimationUtility.SetEditorCurve`:
     - пути — от корня по именам узлов;
     - кривые материалов — `material.<prop>` на Renderer слоя;
  6. `Wc3EffectData`: последовательности (имя, длина, loop), слои (renderer path, normal/promoted material), billboard-узлы и режимы, камеры, отчёт;
  7. `Wc3EffectPlayer` и `Wc3Billboard` на корне и узлах;
  8. `ctx.AddObjectToAsset` для всего, главный объект — префаб;
  9. строки отчёта — в `ctx.LogImportWarning`.
- Настройки импортёра: `teamColor`, `gammaBackground` (по умолчанию из JSON), `textureCompression`.

- [ ] **Step 1: Падающие тесты** — `ImporterTests`; фикстуры из `Assets/Wc3Fixtures`, `AssetDatabase.ImportAsset` с `ForceSynchronousImport`:
  - `PrefabStructure`: у `LayeredEffect` число Renderer = число `layers`; у каждого материал `Wc3/Layer` и `_SrcBlend`/`_DstBlend`/`_ZWrite` = JSON; имена клипов = `sequences[*].name` + глобальные.
  - `BindPoseWorldPositions`: у `HierarchyEffect` мировые позиции узлов экземпляра префаба = `nodeWorld` из `expected.json` для bind pose, 1e-5. Этот тест ловит ошибки осей и масштаба FBX (§6.1, §7.3). Если он падает, поправить настройки постпроцессора или перевод в Task 2/3, а не тест.
  - `ReexportReimports`: перезаписать `.wc3fx` фикстуры с другим `unitScale` — после `Refresh` масштаб префаба обновился.
  - `missing texture falls back with a warning`: пакет с отсутствующим PNG импортируется; Renderer есть; в логе импорта есть предупреждение.
- [ ] **Step 2: Запустить** — FAIL.
- [ ] **Step 3: Реализовать.**
- [ ] **Step 4: Запустить** — PASS.
- [ ] **Step 5: Commit** — `Unity: wc3fx ScriptedImporter and package postprocessor`.

### Task 12: `Wc3EffectPlayer` и `Wc3Billboard`

**Files:**
- Create: `Runtime/Wc3EffectPlayer.cs`, `Runtime/Wc3Billboard.cs`
- Test: `Tests/Runtime/PlayerTests.cs`, `Tests/Runtime/BillboardTests.cs`

**Interfaces:**
- `Wc3EffectPlayer : MonoBehaviour`:
  - `[SerializeField] Wc3EffectData data`; `bool autoStand = true`; `float timeScale = 1`;
  - `void Play(string sequence)`, `void Release()`, `event Action<Wc3EffectPlayer> Released`;
  - `float Time { get; }`, `string Current { get; }`.
- Устройство:
  - `PlayableGraph` в `DirectorUpdateMode.Manual`;
  - `AnimationLayerMixerPlayable`: слой 0 — клип последовательности, слои 1.. — глобальные последовательности со своими временами;
  - `Update` двигает время на `Time.deltaTime·timeScale` и зовёт `graph.Evaluate()`.
- Поведение последовательностей:
  - non-loop держит последний кадр;
  - `Birth` по окончании переходит в `Stand`, если `autoStand` и `Stand` есть;
  - `Release()` → `Death`, если есть, и уничтожение после её окончания; если `Death` нет — уничтожение сразу. Ожидание частиц добавит этап 2.
- `LateUpdate`, порядок до `Wc3Billboard`: для `promotable`-слоёв читается `_GeosetAlpha·_LayerAlpha` из `GetPropertyBlock`, и при `< 0.99` материал Renderer меняется на `promoted`, иначе возвращается обычный.
- `Wc3Billboard : MonoBehaviour`:
  - поля `mode`, `cameraAnchored`, `Camera target` (по умолчанию `Camera.main`);
  - `[DefaultExecutionOrder(1000)] LateUpdate`;
  - переписывает мировое вращение узла по `BillboardStack` (`src/io/mdx_animation.cpp:273-387`) в пространстве Unity:
    - `toCam` = −forward камеры;
    - мировой up = up камеры;
    - free / lockX / lockY / lockZ и camera-anchored;
    - собственное локальное вращение узла применяется внутри базиса.

  Это единственная формула рендерера, которую приходится повторить на C#. Повтор оправдан тем, что она зависит от камеры (спека §5.3); эквивалентность доказывает тест ниже.

- [ ] **Step 1: Падающие тесты** (PlayMode)
  - `NodeWorldMatchesExpected`:
    - экземпляр `AnimatedEffect`;
    - для каждой записи `nodeWorld` — `Play(seq)`, выставить время, `Evaluate`;
    - позиция ≤ 1e-5, угол ≤ 0.05° (§7.3).
  - `BirthGoesToStand`: после `Birth.length + ε` `Current == "Stand"`.
  - `ReleasePlaysDeathThenDestroys`: после `Release()` `Current == "Death"`; через `Death.length + ε` объект уничтожен и `Released` вызван один раз.
  - `PromotionSwapsMaterial`: слой с альфой, анимированной через 0.99, меняет материал в нужные моменты.
  - `BillboardMatchesRenderer`: для каждой записи `billboard` (камера и время) мировое вращение узла ≤ 0.05° от `r`.
  - `CameraFovMatchesViewer`: для каждого `fovVertical` формула тестбеда даёт `rad` ±1e-6.
- [ ] **Step 2: Запустить** — `unity test … --mode PlayMode`: FAIL.
- [ ] **Step 3: Реализовать.**
- [ ] **Step 4: Запустить PlayMode и EditMode** — PASS.
- [ ] **Step 5: Commit** — `Unity: Wc3EffectPlayer (manual Playables clock, Release) and Wc3Billboard`.

### Task 13: Покадровое сравнение без частиц

**Files:**
- Create:
  - `unity/Wc3EffectsTestbed/Assets/Editor/Wc3CaptureRunner.cs`;
  - `scripts/unity_frame_compare.py`;
  - `scripts/unity_frame_compare.ini` (рецепт захвата вьюера).
- Test: сам скрипт сравнения с порогом; `tests/data` не используется.

**Interfaces:**
- Рецепт вьюера (`--export-recipe`), ключи из `tools/editor/capture/export_ini.cpp`:
  - `Export.CameraMode=preset`, `Export.CameraPreset=0`;
  - `Export.OverrideBackground=true`, `Export.Background=<packed rgb 0x282828>`;
  - `Export.HideOverlays=true`, `Export.Fps=30`;
  - `Export.Format` — PNG-кадры (токен сверить с `ParseExportFormat`);
  - `Export.Width=512`, `Export.Height=512`.
- `Wc3CaptureRunner.Capture()` (`-executeMethod`, без `-nographics`):
  - аргументы `-fixture <name> -seq <name> -fps 30 -out <dir>`;
  - сцена: префаб фикстуры, камера из `Wc3EffectData.cameras[0]` (FOV по формуле Task 7), фон `0x282828`;
  - пост-обработка выключена, MSAA выключен, 512×512;
  - время ставится вручную через `Wc3EffectPlayer`, кадр n при `t = n/30`;
  - PNG пишется через `RenderTexture` + `ReadPixels` в sRGB.
- `scripts/unity_frame_compare.py --viewer <dir> --unity <dir> --out <report.html> --min-psnr <dB>`:
  - пары кадров по номеру;
  - PSNR по кадру;
  - HTML: пары, разница ×4 и PSNR;
  - код выхода 1, если хоть один кадр ниже порога.

- [ ] **Step 1: Снять кадры вьюера**
  - Run: `<WhiteoutFlakes exe> /Volumes/Storage/Projects/WhiteoutFlakes/unity/Wc3EffectsTestbed/Assets/Wc3Fixtures/CompareEffect/CompareEffect.mdx --export-recipe /Volumes/Storage/Projects/WhiteoutFlakes/scripts/unity_frame_compare.ini --export-clip Stand --export-anim Stand 30 /private/tmp/claude-501/wc3fx-cmp/viewer`
  - Точную комбинацию флагов сверить с `--help` и cli_options.cpp ~715–830.
  - Expected: PNG-кадры на фоне 0x282828, картинка из камеры модели. Открыть 2–3 кадра и посмотреть на них.
- [ ] **Step 2: Снять кадры Unity.** `Wc3CaptureRunner.Capture` на тот же клип. Expected: то же число кадров. Открыть 2–3 кадра и посмотреть на них.
- [ ] **Step 3: Написать и прогнать `unity_frame_compare.py`.**
  - Порог по умолчанию — 35 dB. Это стартовое значение §7.4.
  - Если кадры не проходят, сначала найти причину: оси, FOV, порядок слоёв, гамма. Порог ради прохождения не снижать.
  - После калибровки зафиксировать порог в скрипте с комментарием, на каких данных он получен.
- [ ] **Step 4: Ручной просмотр.** Открыть HTML-отчёт в браузере (built-in browser, `file://`) и снять скриншот. Расхождения перечислить в отчёте задачи.
- [ ] **Step 5: Commit** — `Wc3CaptureRunner.cs` (+ `.meta`), `scripts/unity_frame_compare.py`, `scripts/unity_frame_compare.ini`; сообщение `Unity: frame comparison viewer vs Unity (no particles)`.

### Завершение этапа

- [ ] Все гейты зелёные: `unity_export_test "[unity]"`, Unity EditMode + PlayMode, сравнение кадров.
- [ ] `git push fork feature/unity-vfx-export`. Ветка и ссылка на неё — пользователю. PR не открывать: работа живёт в форке, а PR в апстрим запрещён.
- [ ] Сводка пользователю:
  - пары кадров;
  - числа гамма-ошибок по режимам;
  - что осталось этапам 2–4.
