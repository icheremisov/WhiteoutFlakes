# Unity VFX Export — текущий прогресс и что осталось сделать

Дата снимка: 2026-12-18  
Ветка: `feature/unity-vfx-export` (только форк `https://github.com/icheremisov/WhiteoutFlakes`, без PR в апстрим `FernandoS27/WhiteoutFlakes`)  
Дизайн-спецификация: [`docs/superpowers/specs/2026-12-17-unity-vfx-export-design.md`](specs/2026-12-17-unity-vfx-export-design.md)  
План этапа 1: [`docs/superpowers/plans/2026-12-17-unity-vfx-export-stage1.md`](plans/2026-12-17-unity-vfx-export-stage1.md)  
План этапа 2: [`docs/superpowers/plans/2026-12-17-unity-vfx-export-stage2.md`](plans/2026-12-17-unity-vfx-export-stage2.md)

---

## 1. Общий статус по этапам

| Этап | Содержание | Статус |
|---|---|---|
| **Этап 1** | Каркас и детерминированная часть: пакет `.wc3fx`, FBX, кости, клипы, слои материалов с гамма-эмуляцией, `Wc3EffectPlayer` и `Release()`, `ScriptedImporter`, тестбед с настройками allstars, C++/Unity тесты и покадровое сравнение (PSNR) | **Завершён** (до коммита `8786a42`) |
| **Этап 2** | Частицы **PE2** на VFX Graph: все режимы смешивания, head/tail/XYQuad, flipbook, squirt, ярусы ёмкости, эталонная симуляция и бюджет, `Wc3EmitterBinder`, пиксельные/траекторные тесты, статистическое сравнение кадров | **В работе: 8 из 9 задач выполнены** (`fc72324..c3e16e2`). Остались: Task 9, финальное ревью ветки и финализация этапа |
| **Этап 3** | Ленты (Ribbon emitters) | **Не начат** |
| **Этап 4** | PE1, события (SPN/SPL/UBR/SND как сигналы), пакетный экспорт CLI, прогон реальных эффектов WC3 в тестбеде, калибровка порогов сравнения и бюджета | **Не начат** |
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
   - Запушить в `fork` (`git push fork feature/unity-vfx-export`).

### 4.2. Следующие этапы (по спецификации)

- **Этап 3 — Ленты (Ribbon emitters)**: составить детальный план и реализовать экспорт + VFX Graph шаблон + тесты + покадровое сравнение.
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
