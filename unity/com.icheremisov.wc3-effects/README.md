# WC3 Effects (stage 1)

Imports Warcraft III effect models exported by WhiteoutFlakes (`.wc3fx` + FBX + PNGs) as prefabs
with one URP renderer per WC3 layer, baked animation clips and a `Wc3EffectPlayer`.

Stage 1 limitations:

- Needs a Linear colour space and URP.
- No particles or emitters yet. They are listed in `report.txt` and planned on VFX Graph.
- Fog is not applied; UNFOGGED is exported but ignored.
- There is no DepthOnly/DepthNormals pass, so opaque layers do not reach the depth texture, SSAO or soft particles.
- Mod2X needs an HDR colour target (values > 1).
- Team colour is baked into the PNGs at export (viewer/CLI option); the importer cannot change it.
- Blending is emulated in gamma space and is inexact by design (spec 6.10); the per-layer error is in `report.txt`.
- `Wc3Billboard` faces `Camera.main` by default, so the Scene view shows the wrong orientation.
- `Wc3EffectPlayer.Release()` destroys the GameObject, so effects cannot be pooled.
