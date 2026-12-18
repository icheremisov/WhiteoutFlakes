# Effect Kit

Build regular Unity prefabs from animated meshes, material layers, particles, ribbons and events.
Requires Unity 6000.6 with a linear colour space, URP and Visual Effect Graph 17.6.

## Emitter types

- **Sprite Emitter** (`spriteEmitters`) draws textured quads, animated flipbooks and optional tails on the GPU via VFX Graph.
- **Model Emitter** (`modelEmitters`) simulates particles on the CPU and spawns a child prefab per particle.
  Each child can play its own animation and effects.

Schema 5 uses these names. The builder still accepts exports from schemas 1 to 4.

## Build and edit an effect

1. Install `com.icheremisov.effect-kit`. Export into a folder for each effect, for example
   `Assets/Effects/Flash`. The exporter puts textures in `Assets/Effects/Textures`, shared by sibling effects.
   A standalone export outside Unity keeps `Textures` under the selected folder. A batch shares one
   `Textures` directory under its batch root. When copying an export, preserve these relative paths.
2. Export produces a plain FBX, PNGs and a temporary `<name>.effect.json`. Copy all three together.
   Unity consumes the JSON to create the prefab and its parts. After a successful build, Unity removes
   the marked transfer and its `.meta`. Keep the FBX, shared textures, generated assets and their metadata.
   A typical result looks like this.

   ```text
   Effects/
     Textures/Spark.png
     Flash/
       Flash.fbx
       Flash.prefab
       Flash_Config.asset
       Flash_Layer_01.mat
       Flash_Clip_01.anim
       Flash_Global_01.anim
   ```

   Flipbooks and child assets use the same prefix. Shared VFX templates stay in the package or
   generated graph cache. The builder accepts old exports with texture and child subfolders.
   Rebuilding migrates earlier `_Parts` assets with Unity's MoveAsset to keep GUIDs.
3. Place the prefab in a scene. Edit its materials, animation clips and config in the Inspector.
   Use `Assets > Create > Effect Kit > Effect Config` for a new config. The player starts Birth,
   Stand or the first available clip. Call `Play`, `PlayIndex`, `Advance` or `Release` to drive it.
4. Use a fresh destination to add an effect. Exporting over an existing effect changes the
   FBX immediately while the generated prefab, config, materials and clips retain manual edits.
   The importer skips existing prefabs. It leaves an unconsumed transfer for inspection.
   For a revised version, import to a new folder and compare before switching references.

A failed import keeps the input for inspection. A plain FBX alone cannot regenerate an effect.
Older FBXs with embedded data and unmarked legacy manifests remain readable. Ignore
`*.effect.json`, `*.effect.json.meta` and `*.effect.json~` in version control for new exports.
Keep any intentionally maintained legacy inputs.

The player uses Unity references to meshes, config, clips, materials, textures, child prefabs and graphs.
The exporter logs diagnostics. Use `--unity-report` for a text copy and `--unity-reference` for simulation
samples when needed. Both files are optional. Unity logs missing resources and invalid bindings.

## Shared textures

The exporter compares the encoded PNG including the sampler. The private PNG chunk `ekFX` records
the wrap modes so Unity can import each texture independently. Equal files reuse the existing path,
including files with different original names. Different contents or wrap settings get a unique name.
Exports leave shared textures in place when an effect stops using them. Review references before cleanup.
Keep the shared folder in place when re-exporting.

### Migrating legacy exports

Exports with a separate source JSON and prefixed PNGs still support manual sharing.

1. Select one or more `.effect.json` files after the first build. Include child manifests when applicable.
2. Run **Assets > Effect Kit > Share Textures...** and select a folder under Assets.
   The editor moves new prefixed PNGs there, preserving their GUIDs. Identical PNGs can reuse
   an existing texture with another name. The file bytes and Unity import settings must match.
   Distinct files with the same name get unique paths.
3. The editor updates the generated material, config and VFX references in place. Duplicate
   source files remain available for review in case other assets reference them. After checking
   those dependencies you can remove unused copies. Keep each source's `.meta` with it to retain
   the shared GUID mappings across rebuilds, even if the shared folder moves. A new local export
   with changed pixels or settings takes precedence. Run Share Textures again to share it.

Skinned models use Generic with no Avatar and no embedded animation. Setting Rig to None removes
skinning on import. Schema 5 static models can use None. The player drives separate clips on the
prefab hierarchy. Sharing PNGs keeps the original UVs, mipmaps and addressing. Sprite sheets
use the emitter's existing rows, columns and frame ranges. Packing unrelated textures into a
sheet would also require per-region UVs and filtering support in every consuming shader.

## Editing the config

Open Sprite Emitters to edit the three colour stops with the RGBA picker. Choose the blend mode,
simulation space, emission, orientation and output from the menus. Object, template and capacity
describe the generated prefab. Outside Play Mode, **Apply VFX to Prefab** rebuilds the sprite
systems and ribbon graphs from this config without reading the export or resetting edited colours.
Keep entries in binding order. Use a full rebuild for a different set of source nodes.

The builder names objects by role and ordinal, for example `Rig_01`, `SpriteAnchor_01`, `Sprite_01`,
`Layer_01` and `SpriteBatch_01`. The source label remains available for identification. The player
holds direct references to nodes and renderers. Unity animation clips still use relative paths,
which the builder calculates after naming the hierarchy. No path needs to be typed in the inspector.

## Graphs and capacity

The last number in a graph name is the fixed maximum number of live particles in that system,
or edges in a ribbon. VFX Graph 17.6 compiles that size into GPU buffers. Rate and burst counts
can change during playback. The builder derives variants from the 128 templates on demand in
`Assets/EffectKit.Generated` and reuses matching assets. Keep their metadata and treat this folder
as generated. Check serialized capacity and output settings on VFX Graph upgrades.

### Shared sprite systems

The exporter groups compatible sources across the effect, including non-adjacent entries.
Sources share texture, replacement mode, flipbook grid, blend, draw order, sorting and simulation
space. Local sources must also share a coordinate frame. Each source retains its own transform,
curves, bursts, lifetime and appearance. A shared graph uses a head output, a tail output or both.
The old TailBatch graph remains available to previously built prefabs.

For each group the exporter sums live counts at each simulation step across sources and takes
the largest simultaneous count over the clips (60 Hz, seed 0). `budget.groups` stores source
indices, peak, capacity and output count. Capacity includes 15% headroom and rounds up to multiples
of 4 through 64, then 64. A group that would exceed 8192 slots is split. A peak of 77 thus uses
128 slots once across all sources. Clip transitions and independent global phases can change the
actual peak. When compatibility changes or timing data is missing, Unity can regroup from a rate
and lifetime estimate. A legacy whole-effect peak is used only when all sources fit one group.

## Layer limitations

- Mesh layers, sprites and ribbons pass linear RGB and fragment world position to `FxApplyFog` in
  `Shaders/FxFog.hlsl`. The default returns RGB unchanged. When embedding the package, keep this file
  as a project adapter and preserve it when updating. Apply the project's fog without adding light
  to black additive pixels. Alpha stays unchanged. Multiply modes use the already fogged background.
  This hook is independent of the source model's UNFOGGED flag.
- There is no DepthOnly/DepthNormals pass, so opaque layers do not reach the depth texture, SSAO or soft particles.
- Mod2X needs an HDR colour target (values > 1).
- Team colour is baked into the PNGs at export (viewer/CLI option); the importer cannot change it.
- Blending is emulated in gamma space and is inexact by design (spec 6.10); the per-layer error is in `<name>_Report.txt`.
- `EffectBillboard` faces `Camera.main` by default, so the Scene view shows the wrong orientation.
- `EffectPlayer.Release()` destroys the GameObject. For a pooled one-shot with animated layers and
  batched sprites, enable `restartOnEnable`, deactivate the root on return and reinitialize the VFX
  graph on rent. This rewinds the current clip, global clocks and events. It does not reset spawned
  child models or ribbon histories.

## Sprite emitters

Outside shared batches the builder imports each sprite emitter (schema 2 and later) as a child
GameObject of its node with a `VisualEffect` built from one of the package's VFX Graph templates and an
`EmitterBinder`. Needs the Visual Effect Graph package and a GPU that runs compute shaders.

What is supported:

- All five filter modes (Blend, Additive, Modulate, Mod2X, AlphaKey), head, tail and both, XY quads,
  line emitters, model space and world space, flipbook cells (head/tail intervals and decay, repeats,
  descending ranges), the three-key colour, alpha and size curves with their middle time, gravity,
  latitude and longitude, squirt bursts.
- Animated rate, speed, variation, latitude, gravity, width, length and visibility, baked per kept sequence
  and per global sequence. Visibility includes the bone-ancestor gate (geoset alpha through the bone).
- `EmitterBinder` runs on the `EffectPlayer` clock (`Advance`), so pause, speed and manual stepping
  apply to particles as to bones. A squirt's edge (rate rising above 0.02) carries across sequences, as in
  the viewer. `Release()` stops emission and destroys the effect once the last particle has died.
- `priorityPlane` becomes the `VFXRenderer.sortingOrder`.

For standalone sources the exporter selects one of four capacities (`Sprite_<mode>_<Local|World>_<128|512|2048|8192>`).
The exporter simulates the emitter (seed 0, step 1/60 s) over every kept sequence and picks the smallest
tier above the peak alive count x 1.15. A peak above 8192 is reported, and Unity drops the extra particles.

Budget: `<name>_Report.txt` lists per emitter the tier and peak, then a total line of particles, emitters and
texture memory. Texture memory is an estimate: RGBA8, no mips, no compression. With the `reference`
option, `<stem>.reference.json` holds the alive counts of 8 seeds: the top-level `peak` is seed 0 (the
one the tiers use), the per-sequence and per-emitter `peak` values are the maximum over the 8 seeds.

Known limits:

- The random numbers are not the viewer's: particles match statistically (coverage, colour, luma
  histogram), not pixel by pixel. `scripts/unity_frame_compare.py --stats` measures that.
- Mod2X needs an HDR camera target, as for layers.
- Standalone templates sort by distance to the camera; an unsorted Blend emitter is reported as a loss.
- Draw order against the model's own transparent layers follows render queues, not the source rule:
  particles draw at queue 3000 (AlphaKey at 2000), transparent layers at 3000 plus their rank, so the
  particles of an effect draw before (under) its later transparent layers.
- The squirt pool check in the report can miss a too-small pool when the life span is longer than twice
  the clip, when the rate runs on a global sequence, when the edge carries across sequences, or when
  visibility hides bursts.
- Blending of particles is emulated in gamma space like layers; the per-emitter error is in `<name>_Report.txt`.

## Ribbons

Ribbon emitters come in the transfer schema 3 (schema 2 files still import, without ribbons). Each ribbon is a
child of its node with a `VisualEffect` on a `Ribbon_<mode>_<tier>` template (a particle strip) and a
`RibbonSource`, which the `EffectPlayer` steps on its clock.

- Modes: Opaque, AlphaKey, Blend, Add, Modulate, Mod2X, drawn by the `FxParticle` Shader Graph shared with sprite emitters.
  Opaque draws like AlphaKey (cut at alpha 4/255); `<name>_Report.txt` says so.
- Animated above, below, alpha, colour, texture slot and visibility, per kept sequence and per global
  sequence. Rate, life span, gravity, rows and columns are static, as in the viewer.
- The CPU half of the viewer's tick (pose, clamp, reset, emission carry) runs in `RibbonSource`; the
  GPU half (new edges along the swept arc, fall, ageing, retirement) runs in `FxRibbonInit.hlsl` and
  `FxRibbonUpdate.hlsl`. Both are checked against the viewer's `RibbonEmitter` by the C++ mirror in
  `tests/unity_ribbon_eval.h`.
- A ribbon ticks at most 60 times a second: faster frames add up into one tick, a slower frame is one tick
  (clamped to 0.5 s). A step longer than the life span clears the trail.
- `Release()` waits until every ribbon has been quiet for its life span.

Capacity tiers: `Ribbon_<mode>_<128|512|2048|8192>`, picked from the reference peak and
`(rate + 60) x life span`, with the same 1.15 margin as sprite emitters. The budget is under `ribbonBudget`.

Known limits:

- The ribbon's width ignores the effect root's scale.
- PlayMode checks that edges spawn. Strip compaction after a reset and exact texture coordinates still need visual checks.

For developers:

- The templates and the `FxParticle` Shader Graph are generated in the testbed by
  `EffectTemplateGen.GenerateAll` (menu EffectKit > Generate Sprite Templates), the ribbon templates by
  `EffectTemplateGen.GenerateRibbons` (menu EffectKit > Generate Ribbon Templates). A rerun keeps the GUIDs in the
  `.meta` files but rewrites the `fileID`s inside the `.vfx` assets, so expect large diffs.
- The testbed fixtures (`Assets/EffectFixtures`, git-ignored) are written by the C++ tests:
  `EFFECT_FIXTURE_DIR=<testbed>/Assets/EffectFixtures unity_export_test "[.fixtures]"`.
- Frame comparison of particles: capture the viewer and Unity frames of `SpriteCompareEffect`, then
  `python3 scripts/unity_frame_compare.py --stats --viewer <dir> --unity <dir> --out report.html`.
  `EffectCaptureRunner.Capture` enters Play Mode for effects with emitters, so run Unity with `-batchmode`
  but without `-nographics` or `-quit`; it exits by itself.

## Model emitters and events

Schema 4 introduced model emitters and event objects. Each model they spawn has a
sibling FBX and transfer named `<name>_Child_<key>.effect.json`. Unity imports each unique child before its parent.

Each model emitter with a model gets a child GameObject with a `ModelSpawner` on its node.

- Simulated on the CPU as the viewer's `ChildModelEmitter`, draw for draw: the same xorshift stream and
  seeds (`EffectPlayer.seed`, 0 by default, is the export reference's seed 0), the same emit, age and
  move order, the pool's capacity and its random reset. `ModelEmitterTests` hold the alive count to the reference
  step by step.
- Each live particle carries an instance of the child prefab at the scene root: at the particle's
  position, unrotated, scale 1, playing its first sequence (no Birth to Stand) on its owner's clock.
  The particle's death destroys it with everything it spawned.
- Caps, as in the viewer: an effect 3 levels deep spawns no models (its particles still run), and one
  root effect keeps at most 256 models alive (`ModelInstances`). The viewer counts 256 per scene;
  here it is per root effect, so many effects in a scene can hold more in total.
- `Release()` stops emission and waits for the particles, at most their longest life + 0.5 s.
- The export's budget (`modelEmitterBudget` in the transfer, lines in `<name>_Report.txt`) reports a spawner above 64 live
  children and a tree that reaches either cap.

### Using an event

Expand **Events** in the config. Each slot has an editable name such as `Sound_01`, a type,
a source ID and key times in milliseconds. Pick the current clip or a global clock and keep
keys in ascending order. The first step includes time zero. Sound fires once per step even when
several keys are crossed. Spawn creates the configured child prefab at the event node. Disabled
never fires. Sound, Decal, Large Decal, Footprint and Signal notify the game.

For an Inspector-only hookup, add **Effect Event Listener** alongside the player on a prefab
instance or variant. Pick an event from **Event**, then connect **On Triggered** to a target
such as an AudioSource with a clip and its Play() method. The listener stores the event slot,
so changing its label keeps the callback. After an export that reorders slots, check the selection.

Alternatively, subscribe on the instance before its first update. For example, this component
plays an assigned sound when the selected event fires.

```csharp
using EffectKit;
using UnityEngine;

public sealed class PlayEffectSound : MonoBehaviour
{
    [SerializeField] private EffectPlayer _player;
    [SerializeField] private AudioSource _audio;

    private void OnEnable() => _player.EventFired += HandleEvent;
    private void OnDisable() => _player.EventFired -= HandleEvent;

    private void HandleEvent(EffectEvent e)
    {
        if (e.Type == EffectEventType.Sound && e.Name == "Sound_01")
        {
            _audio.Play();
        }
    }
}
```

`EffectEvent` also provides `Index`, `Id`, `Node`, `Sequence`, `Global`, `Player` and `Spawned`.
Legacy receivers can still handle `OnEffectEvent(EffectEvent)` on the player GameObject.

A child spawned mid-step starts its clock at 0, where the viewer may already have moved it
by part of the step. A parent's visibility does not hide its spawned children. The node's world
scale applies to particle velocity when an ancestor is scaled.
