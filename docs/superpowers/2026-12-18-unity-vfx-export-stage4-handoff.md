# Unity VFX Export — этап 4: что сделано в облаке и что прогнать на Mac

Дата: 2026-12-18  
Ветка: `feature/unity-vfx-export` (только форк `icheremisov/WhiteoutFlakes`, без PR)  
План: [`plans/2026-12-18-unity-vfx-export-stage4.md`](plans/2026-12-18-unity-vfx-export-stage4.md) (решения R22–R31, уточнения по ходу — в конце плана)  
Общий статус и команды этапов 1–3: [`2026-12-18-unity-vfx-export-status.md`](2026-12-18-unity-vfx-export-status.md)

## 1. Что сделано (облако, без Unity и CASC/MPQ)

| Коммит | Что |
|---|---|
| `eaf4127` | План этапа 4 (R22–R31) |
| `51b82b2` | PE1 в `.wc3fx` (схема **4**): кривые по клипам и глобальным последовательностям, эталон `ChildModelEmitter` на 60 Гц, бюджет `pe1Budget` (пик, глубина, экземпляры, строки отчёта), C++-зеркало спаунера `tests/unity_pe1_eval.h` |
| `d29df6d` | События SPN/SPL/UBR/FPT/SND: ключи по клипам (мс от начала) и глобальным, SPN — модель из `SpawnData.slk`, строки отчёта |
| `5b007b6` | Дочерние пакеты `children/<Key>/<Key>.wc3fx` для PE1 и SPN, повторы — один пакет, циклы обрезаются со строкой отчёта |
| `148eee0`, `482a7fb` | Пакетный CLI: несколько моделей или `--export-unity-list <file>` → `<dir>/<stem>/`, сводка `[unity] N exported, M failed`, `--unity-reference` действует и на детей |
| `b2e0bbe` | Эталон сида 0 отдельно (`aliveSeed0`, `countSeed0`, `centroidSeed0`), раздел `events` в `expected.json`, фикстуры `Pe1Effect`, `EventEffect`, `Pe1DeepEffect`, `Pe1CapEffect` |
| `8f57eeb` | Unity runtime: `Wc3Random` (порт `rnd_seed.h`), `Wc3ModelSpawner`, `Wc3EffectEvent`; в `Wc3EffectPlayer` — `seed`, `Depth`, `Root`, `Driven`, `PlayIndex`, `Pe1Instances`, события (`EventFired`, `OnWc3Event`), SPN-дети, ожидание спаунеров в `Release()` |
| `d589171` | Импортёр: `SupportedSchema = 4`, версия импортёра **7**, спаунер на узле PE1, префабы детей (`GatherDependenciesFromSourceFile`), события с путями узлов |
| `2525f00` | Тесты Unity: EditMode `Pe1ImportTests`; PlayMode `Pe1Tests`, `EventTests` |

Проверено в контейнере: C++ `unity_export_test` **89/89** (3 589 642 проверки), `[.fixtures]` пишет все фикстуры (у `Pe1DeepEffect` бюджет показывает 1296 экземпляров и глубину 4 с обеими строками отчёта, у `Pe1CapEffect` пик 354). Синтаксис всех `.cs` пакета — tree-sitter, 0 ошибок. Золотые значения генератора сняты с `rnd_seed.h` вьюера.

**Не проверено** (нужна Unity): компиляция C#, импорт детей до родителя, все EditMode/PlayMode-тесты этапа 4, пакетный экспорт реальных эффектов, кадры.

Отличие от плана: SPN-дети живут на часах родителя, на глубине родителя + 1 и уничтожаются вместе с ним, потому что так делает вьюер (`SpawnChild`, `RemoveSpawnsOf`). Текст R28 и R30 в плане поправлен.

## 2. Что прогнать на Mac

Порядок: сначала то, что ещё не запускалось с этапов 2–3 (статус-документ §2.2, §2.4), потом это.

```bash
WF=/Volumes/Storage/Projects/WhiteoutFlakes
TB=$WF/unity/Wc3EffectsTestbed
cd $WF && git pull --rebase                       # ваши 2 локальных коммита лягут сверху
cmake --build $WF/build-tests --target unity_export_test
$WF/build-tests/tests/unity_export_test           # ожидается 89/89
WC3FX_FIXTURE_DIR=$TB/Assets/Wc3Fixtures $WF/build-tests/tests/unity_export_test "[.fixtures]"
#   новые папки: Pe1Effect, EventEffect, Pe1DeepEffect, Pe1CapEffect, у каждой children/
/Users/cheremisov/.unity/bin/unity test $TB --mode EditMode -o /tmp/editmode.xml
/Users/cheremisov/.unity/bin/unity test $TB --mode PlayMode -o /tmp/playmode.xml
```

Новые тесты:
- EditMode `Pe1ImportTests`: чтение схемы 4, пути детей (`children/…`, `../…`), спаунеры `Pe1Effect` с префабами `Child` и `Drop`, события `EventEffect`, цепочка `L1 → L4`. В `ImporterTests` ожидаемая схема теперь 4.
- PlayMode `Pe1Tests`: `AliveCountMatchesSeedZero` (Birth/Stand/Death; число частиц по шагам — ровно как у вьюера на сиде 0, допуск ±1 на ≤ 1 % шагов; центроид — 1 мм), `ModelsFollowTheirParticles`, `DeepChainStopsAtDepthThree`, `InstanceCapHoldsAt256`, `ReleaseTakesTheModelsWithIt`, `SeedsDrawTheReferenceStream`.
- PlayMode `EventTests`: `FiringsMatchTheViewer` (по шагам ровно как в `expected.json`), `CrossedKeysCountAsTheViewerCounts`, `SpnModelsLiveOneSequence`, `SoundFiresOncePerStep`.

Что смотреть, если упадёт:
1. **Импорт детей раньше родителя.** Если префаб ребёнка `null` при первом импорте и появляется после реимпорта корня — `GatherDependenciesFromSourceFile` не сработал; обход: `Reimport` папки или зависимость через `ctx.DependsOnArtifact` (уже стоит) плюс второй проход.
2. **Центроид PE1 сдвинут в 128 раз или повёрнут.** Скорость идёт через `TransformVector` узла: если `unitScale` сидит в `lossyScale` узла FBX, скорость (уже в метрах Unity) масштабируется второй раз. Тогда в `Wc3ModelSpawner.Step` заменить `TransformVector` на `TransformDirection × длину` или делить на масштаб корня.
3. **Число частиц расходится на шаг.** Сравнить порядок: в Unity `Advance` двигает часы, потом `Evaluate`, события и спаунеры; эталон берёт параметры на `elapsed = (k+1)/60`.
4. **События на шаг позже на петле.** Кадр петли — `WholeMs(Time) % length`; если плавающая сумма `Time` даёт 999 вместо 1000 мс, поправить округление в `FireEvents`.
5. **Вложенный `MonoBehaviour` `EventSink` в `EventTests`** — если Unity ругается на класс без файла, вынести его в отдельный файл.

## 3. Реальные эффекты и калибровка бюджета PE1 (Task 10)

Ассеты Blizzard не коммитить. Папку для них в тестбеде добавить в `.gitignore` (например `Assets/Wc3Real/`), или держать вне репозитория.

```bash
REAL=$TB/Assets/Wc3Real
mkdir -p $REAL && printf 'Assets/Wc3Real/\nAssets/Wc3Real.meta\n' >> $TB/.gitignore   # эти строки .gitignore можно закоммитить
# Список моделей: путь на строку, # — комментарий, относительные пути — от папки списка.
# Брать эффекты с PE1 и событиями (кровь, взрывы с обломками, снаряды со шлейфом, ауры, шаги юнитов).
cat > /tmp/wc3real.txt <<'LIST'
# <путь к извлечённой модели>.mdx
LIST
# Флаги сверить с --help: модели и текстуры читаются из извлечённой папки через --content-root.
<WhiteoutFlakes exe> --content-root <папка с извлечёнными данными WC3> \
  --export-unity $REAL --export-unity-list /tmp/wc3real.txt --unity-reference
#   в конце: [unity] N exported, M failed; код выхода 1, если хоть одна не вышла
grep -h "PE1\|event" $REAL/*/report.txt | sort | uniq -c | sort -rn | head -40
```

Что снять для калибровки (R29, пороги 64 стартовые):
- из `.wc3fx` каждой модели: `pe1Budget.peak`, `instances`, `depth`, пики по спаунерам;
- распределение пиков: если обычные эффекты укладываются в 64 с запасом — оставить; если частые эффекты выше — поднять порог до «худшее типичное × 1.25» и записать источник рядом с константой `kPe1PeakWarning` в `tools/editor/export/unity/unity_pe1_sim.h`;
- в тестбеде открыть 3–5 эффектов с PE1, проиграть Stand и Death, посмотреть `Pe1Instances` и время кадра (Profiler): 256 детей с аниматорами и своими VFX может быть дорого, тогда предел на корень — решение за вами (открытый вопрос 2 плана).

Сравнение кадров вьюер ↔ Unity на тех же эффектах — тем же путём, что в статус-документе §2.6, с текущими порогами `scripts/unity_frame_compare.py` (IoU 0.566, цвет 68.4, гистограмма 0.743); расхождения записать сюда, в §4.

## 4. Результаты на Mac

_(заполнить после прогона)_
