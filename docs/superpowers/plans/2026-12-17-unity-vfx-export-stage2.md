# Экспорт эффектов WC3 в Unity — план реализации, этап 2 (частицы PE2)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Эмиттеры ParticleEmitter2 классического MDX экспортируются в пакет эффекта и проигрываются в Unity на VFX Graph. Поддерживаются:
- все режимы смешивания;
- голова и хвост, flipbook;
- squirt;
- ярусы ёмкости.

Точность доказывают:
- C++-тесты;
- эталон CPU-симуляции рендерера (§7.2), с отчётом о бюджете (§6.11);
- Unity-тесты против эталона;
- статистическое сравнение кадров (§7.4).

**Architecture:**
- C++:
  - модуль `unity_emitters` пишет в `.wc3fx` массив `emitters`;
  - модуль `unity_particle_sim` прогоняет настоящий `particle::Emitter2` без GPU и пишет эталон `<stem>.reference.json` и строки бюджета;
  - параметры кадра берутся из `MdxModelAdapter::Evaluate`, а не из копии его формул.
- Unity:
  - шаблоны `PE2_<blend>_<space>_<tier>.vfx` и Shader Graph `Wc3Particle` создаёт dev-time генератор в тестбеде и коммитит в пакет;
  - импортёр вешает на узел `VisualEffect` с нужным шаблоном;
  - `Wc3EmitterBinder` каждый кадр выставляет живые параметры и шагает симуляцию на часах `Wc3EffectPlayer`.
- Формулы рождения, движения, кривых по возрасту и кадров flipbook живут в одном HLSL-файле. Его C++-зеркало в тестах сверяется с функциями рендерера.

**Tech Stack:**
- C++20, CMake, Catch2.
- Unity 6000.6.7f1, URP 17.6.0, VFX Graph 17.6.0, Shader Graph 17.6.0, Unity Test Framework 1.8.0.
- Python 3 с numpy и Pillow.

**Spec:** `docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`, §8 этап 2:
> «**PE2.** Все режимы смешивания, голова и хвост, flipbook, squirt, ярусы ёмкости, эталон §7.2, отчёт о бюджете, статистическое сравнение.»

Нужные разделы спецификации: §5.3, §6.5, §6.6, §6.9–§6.11, §7. Ленты — этап 3; PE1, события и пакетный CLI — этап 4.

## Global Constraints

- Все ограничения этапа 1 (`docs/superpowers/plans/2026-12-17-unity-vfx-export-stage1.md`, раздел Global Constraints) действуют, кроме пункта про внутренний API — его заменяет следующий пункт.
  - Коротко: форк, `git push fork`, никогда `origin`.
  - Коммиты без атрибуции, файлы добавляются явно по путям, `git diff --cached --stat` перед коммитом.
  - Новые файлы — в списки CMake, строки UI — во все 11 каталогов.
  - Модели только синтетические, allstars не трогается.
  - Тесты — в `build-tests`, Unity — через `unity test` без `-nographics`.
  - Пути абсолютные.
- **Внутренний API VFX Graph и Shader Graph** разрешён только в dev-time генераторе шаблонов (Task 5). Это решение плана, спецификация §9 оставляет способ сборки шаблонов исполнителю; пользователь уведомлён.
  - Генератор — сборка `Unity.VisualEffectGraph.EditorTests`, `includePlatforms: [Editor]`. Это имя-«друг», которому оба редакторских пакета открывают `internal`.
  - Сборка лежит в тестбеде, в пакет не входит.
  - Пакет `com.unity.visualeffectgraph` не добавляется в `testables`, иначе имя сборки столкнётся с тестами Unity.
  - Импортёр и рантайм пакета используют только публичный API: назначение ассета, `VisualEffect.Set*`, `SendEvent`, `Simulate`, `aliveParticleCount`.
- Рендерер не меняется. Единственный разрешённый вынос — правило фронта squirt (Task 1), без изменения поведения, с тестом эквивалентности.
- Параметры кадра эмиттера проверяются против `MdxModelAdapter::Evaluate(PoseRequest::OneClip(...)).particleStates[i]`, так же как слои на этапе 1 (`tests/unity_export_test.cpp:1600-1625`).
- Имена свойств шаблона фиксированы и общие для генератора, импортёра и binder'а.
  - Статические (импортёр ставит один раз):
    - `Wc3Texture` (Texture2D);
    - `Wc3FlipBook` (Vector2: столбцы, строки);
    - `Wc3Color0/1/2` (Vector4: RGB в гамма-значениях WC3, альфа 0..1);
    - `Wc3Size` (Vector3: полная ширина квада в метрах Unity для ключей 0/mid/1);
    - `Wc3MidTime`;
    - `Wc3HeadLife`, `Wc3HeadDecay`, `Wc3TailLife`, `Wc3TailDecay` (Vector3: start, end, repeat);
    - `Wc3LifeSpan`, `Wc3TailLength`, `Wc3Longitude`, `Wc3GammaB`, `Wc3UnitScale` (порог нулевой скорости рендерера 1e-6 в единицах WC3 — в шейдере `1e-6·unitScale²`);
    - `Wc3HeadOn`, `Wc3TailOn`, `Wc3XYQuad`, `Wc3AgeJitter` (bool).
  - Живые (binder ставит каждый шаг): `Wc3Rate`, `Wc3Speed`, `Wc3Variation`, `Wc3Latitude`, `Wc3Gravity`, `Wc3Width`, `Wc3Length`.
  - Событие `Wc3Squirt` с атрибутом `spawnCount`.
- Длины в JSON и свойствах уже в метрах Unity (·`unitScale`): скорость, гравитация, ширина, длина, размер. `tailLength` безразмерный. Угол широты — в радианах.
- WC3-оси внутри HLSL переводятся одной функцией `Wc3ToUnity(v) = float3(−v.y, v.z, v.x)`. Других переводов осей на стороне Unity нет.
- Допуски:
  - кривые и кадры flipbook (C++, 1000+ точек) — цвет 1/255, размер 1e-5, номер кадра точно;
  - число живых частиц (Unity против эталона) — `max(2, 3%)` от среднего по сидам;
  - движение одиночной частицы — 1e-4 м.
- Эталон: шаг `dt = 1/60`, 8 сидов: `MixSeed(0x1234567, k)`, `k = 0..7`.
- Ярусы ёмкости: 128 / 512 / 2048 / 8192.
- Пороги бюджета (§6.11): 1000 частиц, 8 систем.

## Review Focus

1. **Эмиттер, спрятанный предком.** Видимость в рендерере умножается на `gateByBoneAncestors` (`src/io/mdx_model_adapter.cpp:903`): узел скрыт, если у предка геосет-гейт с альфой ≤ 0. Ожидаемое поведение — эмиттер не рождает частиц в эти моменты, хотя собственный трек видимости равен 1. Тест — Task 2: `visibility includes the bone-ancestor gate`.
2. **Squirt в зацикленной последовательности.** Ожидаемое поведение — по залпу на каждый фронт скорости через 0.02 снизу, включая фронт на стыке петли, и ни одного залпа на первом кадре (`emissionValid` ещё ложь, `src/renderer/animation/actor_eval.cpp:169-177`). Тесты — Task 1 `squirt edge matches actor_eval` и Task 7 `SquirtBurstsMatchReference`.
3. **Скорость рождения выше яруса 8192.** Ожидаемое поведение — шаблон 8192, предупреждение в отчёте, Unity не падает, живых не больше 8192. Тест — Task 3: `capacity above the top tier warns and clamps`.
4. **Нулевая скорость или длина хвоста.** Рендерер пропускает хвост при `|v·tailLength|² < 1e-6` (`particle_geometry.cpp` ~288). Ожидаемое поведение — без NaN в ориентации и без вспышки на весь экран: хвост нулевой длины не виден. Тест — Task 8: `ZeroVelocityTailIsInvisible`.
5. **Режим ModelSpace под движущимся узлом.** Ожидаемое поведение:
   - частицы Local едут за узлом;
   - частицы World остаются там, где родились, но рождаются в текущей позиции узла.

   Тест — Task 8: `SpaceFollowsNodeOrNot` против центроида эталона.

---

## Структура файлов

C++ (`tools/editor/export/unity/`):

| Файл | Ответственность |
|---|---|
| `unity_emitters.h/.cpp` | Эмиттеры PE2: шаблон, статические свойства, кривые живых параметров по последовательностям, видимость |
| `unity_particle_sim.h/.cpp` | Эталон §7.2 на `particle::Emitter2`, пик частиц, строки бюджета §6.11 |

Рендерер: `src/renderer/particle/base/particle_squirt.h` — вынесенное правило фронта squirt.

Тесты:
- `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h` — фикстуры PE2;
- `tests/unity_pe2_eval.h` — C++-зеркало `Wc3Pe2.hlsl`.

Unity:
- Пакет:
  - `Shaders/Wc3Pe2.hlsl`;
  - `Shaders/Wc3Particle*.shadergraph` (сгенерированы);
  - `VFX/PE2_*.vfx` (сгенерированы);
  - `Runtime/Wc3EmitterBinder.cs`;
  - правки `Wc3EffectData`, `Wc3EffectPlayer`, `Wc3EffectJson`, `Wc3EffectImporter`.
- Тестбед: `Assets/Wc3TemplateGen/Editor/` (генератор, asmdef `Unity.VisualEffectGraph.EditorTests`).

Скрипты: `scripts/unity_frame_compare.py` (режим `--stats`).

---

### Task 1: Правило фронта squirt — вынос

**Files:**
- Create: `src/renderer/particle/base/particle_squirt.h`
- Modify:
  - `src/renderer/animation/actor_eval.cpp:169-177`;
  - тип `pe2State` у актёра: поля `lastEmissionRate`/`emissionValid` переходят в новую структуру.
- Test: `tests/particle_sim_test.cpp` (новый `TEST_CASE`, тег как у соседних)

**Interfaces:**
- Produces, `namespace whiteout::flakes::renderer::particle`:
  ```cpp
  struct SquirtEdgeState { f32 lastRate = 0.0f; bool valid = false; };
  // true, если в этом кадре нужен залп. Состояние обновляется всегда.
  bool SquirtEdge(f32 emissionRate, SquirtEdgeState& state);   // inline
  ```
  Порог 0.02 — в `particle_constants.h` как `kWc3SquirtEdgeRate`.

- [ ] **Step 1: Падающий тест** `squirt edge matches actor_eval`:
  - последовательность скоростей `{0, 5, 5, 0, 0.01, 3, 0, 7}`;
  - залпы ровно на индексах 1, 5, 7;
  - отдельный случай: первый вызов с `5` залпа не даёт.
- [ ] **Step 2: Собрать и запустить** — `cmake --build /Volumes/Storage/Projects/WhiteoutFlakes/build-tests --target particle_sim_test && /Volumes/Storage/Projects/WhiteoutFlakes/build-tests/tests/particle_sim_test "squirt edge*"`. Expected: ошибка компиляции, `SquirtEdge` не объявлен.
- [ ] **Step 3: Реализовать.** `actor_eval.cpp` вызывает `SquirtEdge`, поведение то же.
- [ ] **Step 4: Прогнать** `particle_sim_test` и `particle_trace_test` целиком — PASS. Трассы не сдвинулись.
- [ ] **Step 5: Commit** — `Particles: squirt edge rule as a pure function (no behaviour change)`.

### Task 2: Эмиттеры PE2 в `.wc3fx`

**Files:**
- Create: `tools/editor/export/unity/unity_emitters.h`, `unity_emitters.cpp`
- Modify:
  - `unity_export.cpp`: `doc.set("emitters", …)`, `schemaVersion` → 2, строка «PE2 … not exported» убирается;
  - `CMakeLists.txt` (~2241), `tests/CMakeLists.txt` (`WDX_CONVERT_HEADERS`).
- Test: `tests/unity_export_test.cpp`, `tests/unity_export_fixtures.h`, `tests/unity_pe2_eval.h`

**Interfaces:**
- Consumes: `BakeScalar`, `CurveToJson`, `SeqWindow` (unity_curves.h); `UnityNodeTable` (unity_nodes.h); текстуры слоёв и заменяемые id — та же функция разрешения, что у `unity_materials`; `particle::DescFromWc3Config` (particle_adapters.h:19); `MdxModelAdapter::GetParticleConfigs()`.
- Produces:
  ```cpp
  struct UnityEmitterParamCurves { UnityCurve rate, speed, variation, latitude, gravity, width, length, visible; };
  struct UnityEmitter {
      std::string name, node;          // node — итоговое имя узла из UnityNodeTable
      std::string blend;               // Blend | Additive | AlphaKey | Modulate | Mod2X
      bool modelSpace, squirt, headOn, tailOn, xyQuad, sort, lineEmitter;
      i32 texture; u32 rows, cols; i32 priorityPlane;
      UnityTrs local;                  // Pre2Frame относительно узла, в пространстве Unity
      f32 lifeSpan, tailLength, longitude, midTime;
      std::array<Vector4f, 3> color;   // rgb гамма WC3 после QuantColor, a = Quant8/255
      Vector3f size;                   // 2·scale·unitScale
      Vector3f headLife, headDecay, tailLife, tailDecay;
      u32 tier;                        // заполняет Task 3
      std::vector<UnityEmitterParamCurves> sequences, globalSequences;
  };
  std::vector<UnityEmitter> BuildEmitters(const io::MdxModelAdapter&, const UnityNodeTable&,
                                          const UnitySpace&, UnityReport&);
  json::Value EmittersJson(const std::vector<UnityEmitter>&);
  ```
- JSON: `emitters[k]` = поля выше; `template` = `PE2_<blend>_<Local|World>_<tier>`; кривые — `sequences[q].{rate,…,visible}` в формате `CurveToJson`.
- Решения:
  - `blend` берётся через `DescFromWc3Config(cfg).filter`, а не повторной таблицей.
  - Цвет, альфа и размер — из ключей `desc.curves` после `QuantColor`.
  - Кадры: life и decay из `cfg`, разобранные так, как их читает `CellAnimTrack`.
  - `visible` — ступенчатая кривая `visibility > 0`, собранная по сэмплам `adapter.Evaluate` каждую мс. Так в неё попадает гейт предков.
  - `rate` у squirt-эмиттера — ступенчатая (`stepped=true`, как `prop(..., squirting)`).
  - Широта — в радианах.
  - Трек с глобальной последовательностью попадает в `globalSequences[k]`, а у последовательности остаётся константа.
- `tests/unity_pe2_eval.h` — C++-зеркало функций `Wc3Pe2Lifetime` и `Wc3Pe2Cell` из `Wc3Pe2.hlsl` (Task 4). Оно пишется здесь, а HLSL повторяет его строка в строку:
  ```cpp
  Vector4f Pe2Lifetime(const UnityEmitter&, f32 u);  // rgb, a; смещение s·0.99+0.005; кусочно-линейно по 0/mid/1
  f32 Pe2Size(const UnityEmitter&, f32 u);
  i32 Pe2Cell(const Vector3f& life, const Vector3f& decay, f32 midTime, f32 u);
  ```

- [ ] **Step 1: Фикстуры** в `unity_export_fixtures.h`:
  - `Pe2BlendEffect` — 5 эмиттеров:
    - режимы MDX 0..4;
    - статические параметры, flipbook 2×2;
    - head/tail/both;
    - один `lineEmitter`.
  - `Pe2AnimatedEffect`:
    - треки rate (Linear), speed (Hermite), gravity, latitude, width/length, visibility с нулём посередине;
    - узел с трансляцией;
    - эмиттеры ModelSpace и World;
    - один эмиттер под костью с геосет-гейтом;
    - трек rate на глобальной последовательности.
  - `Pe2SquirtEffect` — squirt, ступенчатый трек rate 0→12→0→8 в зацикленной `Stand`.

  `QuadEffectWithEmitters` остаётся. Счётчик в `unity_export_test.cpp:2237` поправить, если меняется набор фикстур.
- [ ] **Step 2: Падающие тесты**:
  - `pe2 blend maps through DescFromWc3Config` — 5 режимов;
  - `pe2 lifetime curves match ParticleCurve` — `Pe2Lifetime`/`Pe2Size` против `desc.curves.{color,alpha,size}.Evaluate(ApplyBias(u))` в 1000 точках `u∈[0,1)`; цвет ≤ 1/255 после `FromUnitFloat`, размер ≤ 1e-5;
  - `pe2 cells match CellAnimTrack` — `Pe2Cell` против `desc.curves.headCells/tailCells` в 1000 точках, точно; случаи `repeat` 1 и 3, `end < start`;
  - `pe2 param curves match Evaluate` — каждая кривая против `adapter.Evaluate(PoseRequest::OneClip({q, ms})).particleStates[i]` во всех мс окна (`latitude` против `coneAngle`, длины ·unitScale, допуск 1e-5 относительный);
  - `visibility includes the bone-ancestor gate` (Review Focus 1);
  - `pe2 local transform is Pre2Frame` — `local` · мир узла (Unity) = `ToUnity(ps.transform)` ≤ 1e-5;
  - `report no longer lists PE2 as unexported` — заменяет `unity_export_test.cpp:304-314` для PE2; ленты и PE1 по-прежнему в отчёте.
- [ ] **Step 3: Запустить** — `cmake --build … --target unity_export_test && …/unity_export_test "[unity]"`. Expected: FAIL (нет `BuildEmitters`).
- [ ] **Step 4: Реализовать.**
- [ ] **Step 5: Прогнать `[unity]` целиком** — PASS.
- [ ] **Step 6: Commit** — `Unity export: PE2 emitters in .wc3fx (schema 2)`.

### Task 3: Эталон, ярусы ёмкости и бюджет

**Files:**
- Create: `tools/editor/export/unity/unity_particle_sim.h`, `unity_particle_sim.cpp`
- Modify:
  - `unity_export.cpp`;
  - `tools/editor/export/export_options.h:545` (комментарий у `reference`);
  - диалог экспорта: флажок `reference`, ключ `dialog.unity.reference` во все 11 каталогов;
  - CMake-списки.
- Test: `tests/unity_export_test.cpp`

**Interfaces:**
- Consumes: `particle::ParticleService`, `Emitter2`, `DescFromWc3Config`, `SquirtEdge` (Task 1), `edit::Pre2Frame` не нужен — `ps.transform` уже содержит поворот. Схема прогона — как `Sim` в `tests/effect_gizmo_test.cpp:88-130`; на каждом шаге `em->ApplyState(adapter.Evaluate(...).particleStates[i])`, затем `SquirtEdge`, затем `Simulate(1/60)`.
- Produces:
  ```cpp
  struct EmitterReference {            // на эмиттер × последовательность
      std::vector<f32> aliveMean, aliveMin, aliveMax;   // каждый шаг
      std::vector<f32> squirtTimes;                     // секунды
      // каждые 6 шагов: центроид, перцентили 5/95 по осям (Unity), средние размер/цвет/альфа по 10 корзинам возраста
      std::vector<ReferenceSample> samples;
      u32 peak;
  };
  ReferenceSet SimulateReference(const io::MdxModelAdapter&, const std::vector<UnityEmitter>&,
                                 const UnitySpace&, u32 seeds);
  void AssignTiers(std::vector<UnityEmitter>&, const ReferenceSet&, UnityReport&);
  void ReportBudget(const std::vector<UnityEmitter>&, const ReferenceSet&, UnityReport&, json::Value& doc);
  ```
- Решения:
  - Длина прогона: зацикленная последовательность — 2 её длины; незацикленная — длина + `lifeSpan`, время держится на конце.
  - Сид — `MixSeed(0x1234567, k)`.
  - Без флага `reference` прогон идёт с 1 сидом только ради пика и яруса. С флагом — 8 сидов и файл `<stem>.reference.json` рядом с пакетом.
  - Ярус: наименьший из 128/512/2048/8192, не меньше `1.15·max(peak, max(rate)·lifeSpan + maxSquirt)`. 1.15 — запас пула рендерера (`particle2_emitter.cpp:330-359`). Выше 8192 — ярус 8192 и строка отчёта.
  - Бюджет (`report` area `budget`, плюс `doc["budget"]`):
    - пик на эмиттер и суммарный;
    - число систем;
    - число выходов: голова и хвост — по выходу;
    - ярусы;
    - память текстур эмиттеров;
    - предупреждения выше 1000 частиц / 8 систем.

- [ ] **Step 1: Падающие тесты**:
  - `reference alive count equals a hand-driven Emitter2` — для `Pe2BlendEffect`, 1 сид, совпадение по шагам точное;
  - `reference squirt times follow the rate track` — `Pe2SquirtEffect`: залпы на фронтах, включая стык петли;
  - `tier covers the peak`;
  - `capacity above the top tier warns and clamps` (Review Focus 3, фикстура `Pe2FloodEffect`: rate 20000, lifeSpan 1);
  - `budget lines and thresholds`;
  - `reference file only with the flag`.
- [ ] **Step 2: Запустить** — FAIL.
- [ ] **Step 3: Реализовать**, включая флажок в диалоге и ключ в 11 каталогах. Проверить паритет ключей тем же тестом/скриптом, что на этапе 1.
- [ ] **Step 4: `[unity]` целиком** — PASS. Фикстуры для Unity пишутся `[.fixtures]` вместе с `reference.json` (флаг включён).
- [ ] **Step 5: Commit** — `Unity export: PE2 reference simulation, capacity tiers and budget report`.

### Task 4: HLSL частиц и Shader Graph `Wc3Particle`

**Files:**
- Create: `unity/com.icheremisov.wc3-effects/Shaders/Wc3Pe2.hlsl`
- Reuse: `Shaders/Wc3Gamma.hlsl` (без изменения формул)
- Shader Graph создаёт генератор в Task 5; здесь — только HLSL.

**Interfaces:**
- `Wc3Pe2.hlsl` (функции для Custom HLSL-блоков VFX и Custom Function-узла Shader Graph):
  - `float4 Wc3Pe2Lifetime(float u, float4 c0, float4 c1, float4 c2, float mid)` — строка в строку с `Pe2Lifetime` (Task 2);
  - `float Wc3Pe2Size(float u, float3 s, float mid)`;
  - `float Wc3Pe2Cell(float u, float3 life, float3 decay, float mid)`;
  - `void Wc3Pe2Birth(inout VFXAttributes a, float speed, float variation, float latitude, float longitude, float width, float length, bool ageJitter)`:
    - позиция `(w·r, l·r, 0)` — порядок осей как `PlaneShape::Sample`;
    - скорость — `ConeVelocity`;
    - `age = ageJitter ? dt·rand01 : 0`;
    - перевод через `Wc3ToUnity`;
    - кинематического сдвига при рождении нет: рендерер рождает частицу и тем же шагом двигает её на полный `dt` (`StepOnce` → `EmitStep` → `AdvanceStep`).
  - `void Wc3Pe2Integrate(inout VFXAttributes a, float gravity)`: `p += v·dt + ½g·dt²; v += g·dt`, `g = (0,−gravity,0)` в пространстве системы (`IntegrateWc3`, `particle_motion.h:34-42`).
- Порядок «возраст → смерть → движение» (`particle2_emitter.cpp` AdvanceStep) обеспечивает генератор в Task 5, а проверяет Task 8 `SingleParticleTrajectory`.

- [ ] **Step 1:** Написать `Wc3Pe2.hlsl`. В шапке комментарий: какая функция рендерера каждой соответствует и что зеркало — `tests/unity_pe2_eval.h`.
- [ ] **Step 2:** Сверить построчно с `tests/unity_pe2_eval.h`, расхождений нет. Компилируемость проверит Task 5.
- [ ] **Step 3: Commit** — `Unity package: Wc3Pe2.hlsl (birth, motion, lifetime, flipbook cells)`.

### Task 5: Генератор шаблонов VFX и Shader Graph

**Files:**
- Create:
  - `unity/Wc3EffectsTestbed/Assets/Wc3TemplateGen/Editor/Unity.VisualEffectGraph.EditorTests.asmdef`;
  - `Wc3TemplateGen.cs`;
  - сгенерированные `unity/com.icheremisov.wc3-effects/VFX/PE2_<Blend|Additive|AlphaKey|Modulate|Mod2X>_<Local|World>_<128|512|2048|8192>.vfx` (40 шт.) и `Shaders/Wc3Particle*.shadergraph`, все с `.meta`.
- Test: `unity/com.icheremisov.wc3-effects/Tests/Editor/TemplateTests.cs`

**Interfaces:**
- `Wc3TemplateGen.GenerateAll()` — пункт меню `Wc3/Generate PE2 Templates` и `-executeMethod`.
- Повторный запуск перезаписывает ассеты на месте, GUID в `.meta` сохраняются.
- Устройство шаблона:
  - **Spawn:** Constant Spawn Rate = `Wc3Rate`.
  - **Initialize:**
    - capacity = ярус, space = Local|World;
    - блок Custom HLSL → `Wc3Pe2Birth`; блок задан в Local-пространстве, чтобы World-система брала трансформ компонента при рождении;
    - `lifetime = Wc3LifeSpan`;
    - событие `Wc3Squirt` подключено прямо к Initialize, число частиц из `spawnCount`.
  - **Update:** Euler integration выключена; Custom HLSL → `Wc3Pe2Integrate(Wc3Gravity)`.
  - **Выход головы** (Shader Graph Quad):
    - активность `Wc3HeadOn`;
    - ориентация Face Camera Plane либо, при `Wc3XYQuad`, Advanced: нормаль — вверх (Unity Y), up — `normalize(velocity.xz)`;
    - `size = Wc3Pe2Size`, `texIndex = Wc3Pe2Cell(head…)`, flipbook `Wc3FlipBook`;
    - сортировка по глубине камеры — из флага `sort` (свойство `Wc3Sort`, если генератор не может сделать её переключаемой — решение фиксируется в отчёте задачи и в ledger).
  - **Выход хвоста:**
    - активность `Wc3TailOn`;
    - ориентация Along Velocity;
    - `scaleY = |v|·Wc3TailLength`, `scaleX = size`, pivot у головы;
    - `texIndex` из tail-полей.
  - **Цвет и альфа:** `Wc3Pe2Lifetime` в атрибуты `color`/`alpha`.
  - **Shader Graph:**
    - режим смешивания по `blend`: Alpha / Additive / Multiply / Opaque + clip 192/255;
    - Mod2X = Multiply с HDR-выходом `lin(2s)`;
    - гамма-эмуляция — функции `Wc3Gamma.hlsl`, как в `Wc3Layer.shader`, с `Wc3GammaB`;
    - alpha clip 4/255 у Blend/Additive/Modulate/Mod2X;
    - двусторонний;
    - ZWrite только у AlphaKey (`bls_mat_params.cpp:67-126`, `bls_pso_builder.cpp:348-417`).
    - Один граф с Allow Material Override, режим ставится в выходе. Если override не даёт Multiply — пять графов `Wc3Particle_<Blend>`.
- Почему не Gradient/AnimationCurve: VFX запекает их в текстуру низкого разрешения и переводит цвет Gradient в линейное пространство. Три ключа WC3 вычисляются в HLSL точно.

- [ ] **Step 1: Спайк на одном шаблоне** `PE2_Blend_Local_512`:
  - сгенерировать;
  - открыть в тестбеде без ошибок компиляции в консоли;
  - в PlayMode `aliveParticleCount > 0`.

  Если внутренний API не даёт собрать граф (нет нужных блоков, ассет не компилируется) — остановиться и записать в отчёт BLOCKED с выводом консоли. Запасной путь — один шаблон, собранный руками в редакторе, с правкой ёмкости и пространства генератором по YAML. Решение о нём принимает контроллер, не исполнитель.
- [ ] **Step 2: Падающие тесты** (EditMode):
  - `EveryTemplateExists` — 40 путей;
  - `TemplatesExposeTheContract` — `VisualEffectAsset.GetExposedProperties` содержит все имена и типы из Global Constraints;
  - `TemplatesHaveSquirtEvent` — `GetEvents` содержит `Wc3Squirt`.
- [ ] **Step 3: Сгенерировать все** — `unity -executeMethod Wc3TemplateGen.GenerateAll` (точную команду — по скиллу unity-cli). В консоли нет ошибок компиляции шейдеров.
- [ ] **Step 4: EditMode целиком** — PASS.
- [ ] **Step 5: Commit** — генератор, asmdef, 40 `.vfx`, shader graph(ы), все `.meta`; сообщение `Unity: PE2 VFX templates and Wc3Particle shader graph (dev-time generator)`.

### Task 6: Импорт эмиттеров

**Files:**
- Modify: `Editor/Wc3EffectJson.cs` (`schemaVersion` 2, разбор `emitters`), `Editor/Wc3EffectImporter.cs`, `Runtime/Wc3EffectData.cs`
- Create: `Runtime/Wc3EmitterBinder.cs` (здесь только данные и `OnEnable`; шаги — Task 7)
- Test: `Tests/Editor/ImporterTests.cs`

**Interfaces:**
- `Wc3EffectData.emitters[]`: имя, путь к GameObject, статические свойства, для каждой последовательности и глобальной последовательности `AnimationCurve` живых параметров и `visible`, `squirt`, `lifeSpan`.
- Импортёр для каждого эмиттера:
  - под узлом `node` создаёт дочерний `<name>`, локальный TRS = `local`;
  - вешает `VisualEffect` с ассетом `Packages/com.icheremisov.wc3-effects/VFX/<template>.vfx`;
  - `VFXRenderer.sortingOrder = priorityPlane`;
  - выставляет статические свойства, `Wc3Texture` — та же текстура (и fallback), что у слоёв;
  - вешает `Wc3EmitterBinder`.
- Шаблон не найден → предупреждение импорта и эмиттер без `VisualEffect`.
- `schemaVersion` 1 по-прежнему читается: эмиттеров нет.

- [ ] **Step 1: Падающие тесты:**
  - `EmittersBecomeVisualEffects` — `Pe2BlendEffect`: 5 дочерних объектов, нужные шаблоны, статические свойства равны JSON;
  - `EmitterLocalTransform` — мировой трансформ равен ожидаемому из фикстуры ≤ 1e-5;
  - `SchemaOneStillImports`;
  - `MissingTemplateWarns`.
- [ ] **Step 2: Запустить EditMode** — FAIL.
- [ ] **Step 3: Реализовать.**
- [ ] **Step 4: EditMode** — PASS.
- [ ] **Step 5: Commit** — `Unity importer: PE2 emitters as VisualEffect children`.

### Task 7: `Wc3EmitterBinder` на часах плеера

**Files:**
- Modify: `Runtime/Wc3EmitterBinder.cs`, `Runtime/Wc3EffectPlayer.cs`
- Test: `Tests/Runtime/EmitterTests.cs`

**Interfaces:**
- `VisualEffect.pause = true`. Симуляцию шагает только binder: `Step(float dt)` вызывается из `Wc3EffectPlayer.Update` с тем же `dt·timeScale`, затем `vfx.Simulate(dt, 1)`.
  - `dt` режется до 0.5 с — это `ClampToMax` WC3.
- Перед `Simulate` binder:
  - читает кривые текущей последовательности (и глобальных) на времени плеера;
  - ставит живые свойства;
  - `Wc3Rate = visible && !squirt ? rate : 0`.
- Squirt: C#-повтор `SquirtEdge` (Task 1) → `SendEvent("Wc3Squirt", attr)`, `spawnCount = (int)rate`. Повтор оправдан: правило живёт в памяти актёра; эквивалентность доказывает тест ниже по `squirtTimes` эталона.
- Смена последовательности — состояние фронта сбрасывается, как у актёра.
- `Wc3EffectPlayer.Release()`:
  - после `Death` (или сразу) binder'ы перестают рождать;
  - объект уничтожается, когда у всех `aliveParticleCount == 0`, но не позже чем через `max(lifeSpan) + 0.5` с.

- [ ] **Step 1: Падающие тесты** (PlayMode; эталон — `reference.json` фикстуры):
  - `AliveCountMatchesReference` — для каждого эмиттера `Pe2BlendEffect`/`Pe2AnimatedEffect`, шаг 1/60, в точках эталона число живых в допуске `max(2, 3%)`. Перед чтением `aliveParticleCount` на паузе подождать кадры, пока значение не перестанет меняться: оно обновляется асинхронно;
  - `SquirtBurstsMatchReference` — моменты `SendEvent` равны `squirtTimes` (Review Focus 2);
  - `ReleaseWaitsForParticles`.
- [ ] **Step 2: Запустить** — FAIL.
- [ ] **Step 3: Реализовать.**
- [ ] **Step 4: PlayMode и EditMode** — PASS.
- [ ] **Step 5: Commit** — `Unity: Wc3EmitterBinder drives PE2 on the player clock; Release waits for particles`.

### Task 8: Пиксельные и траекторные тесты частиц

**Files:**
- Test: `Tests/Runtime/ParticlePixelTests.cs`, `Tests/Runtime/ParticleMotionTests.cs`
- Modify: `tests/unity_export_fixtures.h` — фикстуры `Pe2PixelEffect` (одна частица на squirt, скорость 0, гравитация 0, размер на весь кадр, flipbook 2×2 с четырьмя чистыми цветами) и `Pe2SingleEffect` (одна частица со скоростью и гравитацией).

- [ ] **Step 1: Тесты:**
  - `ParticleGammaPerBlendMode` — каждый режим поверх однотонных фонов этапа 1; пиксель против формулы WC3 с допусками пиксельных тестов этапа 1 (Task 10);
  - `FlipbookCellOrder` — в каждом окне возраста цвет пикселя совпадает с ожидаемым кадром;
  - `SingleParticleTrajectory` — позиция в моменты эталона ≤ 1e-4 м. Позиция читается через `Wc3Pe2Integrate` в замкнутой форме из теста или через центроид эталона при одной частице;
  - `SpaceFollowsNodeOrNot` (Review Focus 5) — центроид против эталона;
  - `ZeroVelocityTailIsInvisible` (Review Focus 4);
  - `AlphaKeyWritesDepth`.
- [ ] **Step 2: Запустить.** Падения разбирать по причине: оси, порядок блоков в Update, цвет в Gradient, `dt` первого кадра. Шаблоны чинятся через генератор (Task 5), не руками.
- [ ] **Step 3: PlayMode и EditMode** — PASS.
- [ ] **Step 4: Commit** — `Unity: particle pixel, flipbook and trajectory tests`.

### Task 9: Статистическое сравнение кадров

**Files:**
- Modify:
  - `scripts/unity_frame_compare.py`: режим `--stats`;
  - `unity/Wc3EffectsTestbed/Assets/Editor/Wc3CaptureRunner.cs`: шаг через binder, фикстура `Pe2CompareEffect`.
- Modify: `tests/unity_export_fixtures.h` — фикстура `Pe2CompareEffect`: камера, эмиттеры Blend + Additive + head/tail с flipbook, движущийся узел.

**Interfaces:**
- `unity_frame_compare.py --stats --viewer <dir> --unity <dir> --out <report.html> [--min-iou X --max-color Y --max-hist Z]`:
  - маска покрытия — отличие от фона `0x282828` больше 6/255 по любому каналу; метрика — IoU масок;
  - средний цвет по сетке 4×4 внутри объединения масок — максимальное отличие канала;
  - расстояние гистограмм яркости — 32 корзины, L1 нормированных гистограмм;
  - HTML: пары кадров, маски, метрики по кадру; код выхода 1 при нарушении любого порога.
- Режим без `--stats` (PSNR этапа 1) не меняется.

- [ ] **Step 1:** Снять кадры вьюера и Unity для `Pe2CompareEffect` тем же рецептом, что на этапе 1. Открыть 2–3 кадра каждого и посмотреть на них.
- [ ] **Step 2:** Прогнать `--stats`. Первые расхождения разобрать по причине. Пороги ради прохождения не ослаблять.
- [ ] **Step 3:** Зафиксировать пороги в скрипте с комментарием, на каких кадрах они получены: худшее значение ×1.25 после исправления причин.
- [ ] **Step 4:** Если на Mac есть данные игры WC3 (путь из настроек CASC/MPQ вьюера), прогнать 3 реальных эффекта (снаряд, аура, взрыв). Ассеты не коммитятся. Если данных нет — так и написать в отчёте.
- [ ] **Step 5:** Открыть HTML-отчёт во встроенном браузере (`file://`), снять скриншот, перечислить расхождения в отчёте задачи.
- [ ] **Step 6: Commit** — `Unity: statistical frame comparison for particles`.

### Завершение этапа

- [ ] Все гейты зелёные:
  - `unity_export_test "[unity]"`;
  - `particle_sim_test`, `particle_trace_test`;
  - Unity EditMode + PlayMode;
  - PSNR этапа 1 на `CompareEffect` не упал;
  - `--stats` на `Pe2CompareEffect`.
- [ ] `README.md` пакета: раздел «Частицы PE2» — что поддержано, ярусы, бюджет, известные ограничения:
  - ГСЧ не побитовый;
  - Mod2X требует HDR-камеру.
- [ ] `git push fork feature/unity-vfx-export`. PR не открывать.
- [ ] Сводка пользователю:
  - метрики сравнения;
  - числа бюджета на фикстурах;
  - что осталось этапам 3–4.
