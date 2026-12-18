# WC3 Effects (stages 1-4)

Imports Warcraft III effect models exported by WhiteoutFlakes (`.wc3fx` + FBX + PNGs) as prefabs
with one URP renderer per WC3 layer, baked animation clips and a `Wc3EffectPlayer`.

Stage 1 limitations:

- Needs a Linear colour space and URP.
- Fog is not applied; UNFOGGED is exported but ignored.
- There is no DepthOnly/DepthNormals pass, so opaque layers do not reach the depth texture, SSAO or soft particles.
- Mod2X needs an HDR colour target (values > 1).
- Team colour is baked into the PNGs at export (viewer/CLI option); the importer cannot change it.
- Blending is emulated in gamma space and is inexact by design (spec 6.10); the per-layer error is in `report.txt`.
- `Wc3Billboard` faces `Camera.main` by default, so the Scene view shows the wrong orientation.
- `Wc3EffectPlayer.Release()` destroys the GameObject, so effects cannot be pooled.

## PE2 particles (Частицы PE2)

Stage 2 exports every ParticleEmitter2 of the model (`.wc3fx` schema 2) and imports each one as a child
GameObject of its node with a `VisualEffect` built from one of the package's VFX Graph templates and a
`Wc3EmitterBinder`. Needs the Visual Effect Graph package and a GPU that runs compute shaders.

What is supported:

- All five filter modes (Blend, Additive, Modulate, Mod2X, AlphaKey), head, tail and both, XY quads,
  line emitters, model space and world space, flipbook cells (head/tail intervals and decay, repeats,
  descending ranges), the three-key colour, alpha and size curves with their middle time, gravity,
  latitude and longitude, squirt bursts.
- Animated rate, speed, variation, latitude, gravity, width, length and visibility, baked per kept sequence
  and per global sequence. Visibility includes the bone-ancestor gate (geoset alpha through the bone).
- `Wc3EmitterBinder` runs on the `Wc3EffectPlayer` clock (`Advance`), so pause, speed and manual stepping
  apply to particles as to bones. A squirt's edge (rate rising above 0.02) carries across sequences, as in
  the viewer. `Release()` stops emission and destroys the effect once the last particle has died.
- `priorityPlane` becomes the `VFXRenderer.sortingOrder`.

Capacity tiers: each template exists in 4 capacities (`PE2_<mode>_<Local|World>_<128|512|2048|8192>`).
The exporter simulates the emitter (seed 0, step 1/60 s) over every kept sequence and picks the smallest
tier above the peak alive count x 1.15. A peak above 8192 is reported, and Unity drops the extra particles.

Budget: `report.txt` lists per emitter the tier and peak, then a total line of particles, emitters and
texture memory. Texture memory is an estimate: RGBA8, no mips, no compression. With the `reference`
option, `<stem>.reference.json` holds the alive counts of 8 seeds: the top-level `peak` is seed 0 (the
one the tiers use), the per-sequence and per-emitter `peak` values are the maximum over the 8 seeds.

Known limits:

- The random numbers are not the viewer's: particles match statistically (coverage, colour, luma
  histogram), not pixel by pixel. `scripts/unity_frame_compare.py --stats` measures that.
- Mod2X needs an HDR camera target, as for layers.
- Templates always sort by distance to the camera; an unsorted Blend emitter is reported as a loss.
- Draw order against the model's own transparent layers follows render queues, not the WC3 rule:
  particles draw at queue 3000 (AlphaKey at 2000), transparent layers at 3000 plus their rank, so the
  particles of an effect draw before (under) its later transparent layers.
- The squirt pool check in the report can miss a too-small pool when the life span is longer than twice
  the clip, when the rate runs on a global sequence, when the edge carries across sequences, or when
  visibility hides bursts.
- Blending of particles is emulated in gamma space like layers; the per-emitter error is in `report.txt`.
- An emitter named like another child of its node (a second emitter or an FBX node) gets a `_1` suffix,
  with a warning in the import log.

## Ribbons (Ленты)

Ribbon emitters come in `.wc3fx` schema 3 (schema 2 files still import, without ribbons). Each ribbon is a
child of its node with a `VisualEffect` on a `Ribbon_<mode>_<tier>` template (a particle strip) and a
`Wc3RibbonSource`, which the `Wc3EffectPlayer` steps on its clock.

- Modes: Opaque, AlphaKey, Blend, Add, Modulate, Mod2X, drawn by the `Wc3Particle` Shader Graph of PE2.
  Opaque draws like AlphaKey (cut at alpha 4/255); `report.txt` says so.
- Animated above, below, alpha, colour, texture slot and visibility, per kept sequence and per global
  sequence. Rate, life span, gravity, rows and columns are static, as in the viewer.
- The CPU half of the viewer's tick (pose, clamp, reset, emission carry) runs in `Wc3RibbonSource`; the
  GPU half (new edges along the swept arc, fall, ageing, retirement) runs in `Wc3RibbonInit.hlsl` and
  `Wc3RibbonUpdate.hlsl`. Both are checked against the viewer's `RibbonEmitter` by the C++ mirror in
  `tests/unity_ribbon_eval.h`.
- A ribbon ticks at most 60 times a second: faster frames add up into one tick, a slower frame is one tick
  (clamped to 0.5 s). A step longer than the life span clears the trail.
- `Release()` waits until every ribbon has been quiet for its life span.

Capacity tiers: `Ribbon_<mode>_<128|512|2048|8192>`, picked from the reference peak and
`(rate + 60) x life span`, with the same 1.15 margin as PE2. The budget is under `ribbonBudget`.

Known limits:

- The ribbon's width ignores the effect root's scale.
- Not yet run in Unity: see the status document for the open questions (strip compaction after a reset,
  the Custom texture coordinate, spawn and simulate in one step).

For developers:

- The templates and the `Wc3Particle` Shader Graph are generated in the testbed by
  `Wc3TemplateGen.GenerateAll` (menu Wc3 > Generate PE2 Templates), the ribbon templates by
  `Wc3TemplateGen.GenerateRibbons` (menu Wc3 > Generate Ribbon Templates). A rerun keeps the GUIDs in the
  `.meta` files but rewrites the `fileID`s inside the `.vfx` assets, so expect large diffs.
- The testbed fixtures (`Assets/Wc3Fixtures`, git-ignored) are written by the C++ tests:
  `WC3FX_FIXTURE_DIR=<testbed>/Assets/Wc3Fixtures unity_export_test "[.fixtures]"`.
- Frame comparison of particles: capture the viewer and Unity frames of `Pe2CompareEffect`, then
  `python3 scripts/unity_frame_compare.py --stats --viewer <dir> --unity <dir> --out report.html`.
  `Wc3CaptureRunner.Capture` enters Play Mode for effects with emitters, so run Unity with `-batchmode`
  but without `-nographics` or `-quit`; it exits by itself.

## PE1 model particles and events (Модельные частицы PE1 и события)

Stage 4 (`.wc3fx` schema 4) exports ParticleEmitter1 and event objects, and each model they spawn as a
child package of its own: `children/<Key>/<Key>.wc3fx` beside the root package, imported before it.

PE1 (`Wc3ModelSpawner`, one child GameObject per PE1 that names a model, on its node):

- Simulated on the CPU as the viewer's `ChildModelEmitter`, draw for draw: the same xorshift stream and
  seeds (`Wc3EffectPlayer.seed`, 0 by default, is the export reference's seed 0), the same emit, age and
  move order, the pool's capacity and its random reset. `Pe1Tests` hold the alive count to the reference
  step by step.
- Each live particle carries an instance of the child prefab at the scene root: at the particle's
  position, unrotated, scale 1, playing its first sequence (no Birth to Stand) on its owner's clock.
  The particle's death destroys it with everything it spawned.
- Caps, as in the viewer: an effect 3 levels deep spawns no models (its particles still run), and one
  root effect keeps at most 256 PE1 models alive (`Pe1Instances`). The viewer counts 256 per scene;
  here it is per root effect, so many effects in a scene can hold more in total.
- `Release()` stops emission and waits for the particles, at most their longest life + 0.5 s.
- The export's budget (`pe1Budget` in `.wc3fx`, lines in `report.txt`) reports a spawner above 64 live
  children and a tree that reaches either cap.

Events (`Wc3EffectPlayer.EventFired`, and `OnWc3Event(Wc3EffectEvent)` sent to the effect's GameObject):

- Fired when the clip's clock crosses a key, as the viewer's event pool counts them: whole ms, a loop's
  end is its start, the first step after a change of sequence takes a key at 0. An event on a global
  sequence runs on that clock. An SND fires once a step however many keys it crossed; an unknown kind
  never fires.
- SPN with a row in SpawnData.slk spawns its model's package where the event's node is (position and
  rotation, scale 1). It plays its first sequence on this effect's clock and goes after that sequence's
  length (1 s when it has none), as the viewer's `SpnSpawner` keeps it. It also goes with this effect:
  the viewer removes an actor's SPN spawns with the actor.
- SPL, UBR, FPT and SND are signals only: Unity draws no splat or footprint and plays no sound. The game
  does that from the event (`Kind`, `Id`, `Node`).

Known limits: a child spawned mid-step starts its clock at 0, where the viewer may already have moved it
by part of the step; a parent's visibility does not hide its PE1 children; the node's world scale applies
to the particles' velocity, which matters only if a node above them is scaled.

