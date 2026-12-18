using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.VFX;
using Sprite = EffectKit.EffectData.SpriteEmitter;

namespace EffectKit.Editor
{
    internal static class SpriteLayout
    {
        internal static readonly string[] Modes = { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" };

        // Match the particle allocator's alignment and the exporter's 15% headroom.
        static int Capacity(int peak)
        {
            long need = Math.Max(1, (peak * 115L + 99) / 100);
            int alignment = need <= 64 ? 4 : 64;
            return (int)Math.Min(8193, (need + alignment - 1) / alignment * alignment);
        }

        static int Estimate(Sprite e)
        {
            var rate = e.sequences.Concat(e.globalSequences).SelectMany(c => c.rate.keys)
                .Select(k => k.value).DefaultIfEmpty().Max();
            return Mathf.CeilToInt(Mathf.Max(0, rate) * (e.lifeSpan + (e.squirt ? 1 : 0)));
        }

        static bool Compatible(Sprite a, Sprite b, Transform first, Transform next)
        {
            if (!a.texture || a.texture != b.texture || a.blend != b.blend || a.replaceable != b.replaceable ||
                a.priorityPlane != b.priorityPlane || a.sort != b.sort || a.rows != b.rows || a.cols != b.cols ||
                a.modelSpace != b.modelSpace || !(a.headOn || a.tailOn) || !(b.headOn || b.tailOn) ||
                a.lifeSpan <= 0 || b.lifeSpan <= 0)
                return false;
            return !a.modelSpace || (first.parent == next.parent && first.localPosition == next.localPosition &&
                first.localRotation == next.localRotation && first.localScale == next.localScale);
        }

        public static void Build(GameObject root, EffectData data, EmitterBinder[] binders, EffectJson fx,
            Action<string> warn)
        {
            var sprites = data.spriteEmitters;
            var used = new bool[sprites.Length];
            bool Fits(int a, int b) => Compatible(sprites[a], sprites[b], binders[a].transform, binders[b].transform);
            if (fx != null)
            {
                foreach (var group in fx.groups)
                {
                    var ids = group.sources;
                    if (ids.Length < 2 || group.peak <= 0 || Capacity(group.peak) > 8192 ||
                        ids.Distinct().Count() != ids.Length || ids.Any(i => i < 0 || i >= used.Length || used[i]) ||
                        ids.Any(i => !Fits(ids[0], i)))
                        continue;
                    Create(ids, group.peak);
                }
            }
            // Config-only edits and legacy exports have no timeline for arbitrary subsets.
            // Use a conservative per-source bound and start another pool at the supported limit.
            for (int i = 0; i < sprites.Length; i++)
            {
                if (used[i])
                    continue;
                var ids = new List<int> { i };
                int peak = Estimate(sprites[i]);
                for (int j = i + 1; j < sprites.Length; j++)
                {
                    if (used[j] || !Fits(i, j))
                        continue;
                    int next = Estimate(sprites[j]);
                    if ((long)peak + next <= 8192 && Capacity(peak + next) <= 8192)
                    {
                        peak += next;
                        ids.Add(j);
                    }
                }
                if (ids.Count > 1)
                    Create(ids.ToArray(), peak);
                else
                    Single(binders[i].gameObject, sprites[i], data, fx == null, warn);
            }

            void Create(int[] ids, int peak)
            {
                var first = sprites[ids[0]];
                bool head = ids.Any(i => sprites[i].headOn);
                bool tail = ids.Any(i => sprites[i].tailOn);
                var layout = head && tail ? "Dual" : head ? "Head" : "Tail";
                int capacity = Capacity(peak);
                var asset = EffectTemplates.Batch(layout, first.blend, first.modelSpace, capacity);
                if (!asset)
                    throw new InvalidDataException($"Missing batch template for {layout}");
                var go = new GameObject($"SpriteBatch_{ids[0] + 1:00}");
                var frame = binders[ids[0]].transform;
                go.transform.SetParent(first.modelSpace ? frame.parent : root.transform, false);
                if (first.modelSpace)
                {
                    go.transform.localPosition = frame.localPosition;
                    go.transform.localRotation = frame.localRotation;
                    go.transform.localScale = frame.localScale;
                }
                AddEffect(go, asset, first, data);
                using var serialized = new SerializedObject(go.AddComponent<SpriteBatch>());
                var sources = serialized.FindProperty("sources");
                sources.arraySize = ids.Length;
                for (int n = 0; n < ids.Length; n++)
                {
                    int i = ids[n];
                    sources.GetArrayElementAtIndex(n).objectReferenceValue = binders[i];
                    sprites[i].tier = capacity;
                    sprites[i].template = asset.name;
                    used[i] = true;
                }
                serialized.ApplyModifiedPropertiesWithoutUndo();

            }
        }

        static VisualEffect AddEffect(GameObject go, VisualEffectAsset asset, Sprite e, EffectData data)
        {
            var vfx = go.AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            if (e.texture)
                vfx.SetTexture("FxTexture", e.texture);
            vfx.SetVector2("FxFlipBook", new Vector2(e.cols, e.rows));
            vfx.SetFloat("FxGammaB", data.gammaBackground);
            vfx.SetFloat("FxUnitScale", data.unitScale);
            go.GetComponent<VFXRenderer>().sortingOrder = e.priorityPlane;
            return vfx;
        }

        static void Single(GameObject go, Sprite e, EffectData data, bool edited, Action<string> warn)
        {
            if (edited)
            {
                int need = Capacity(Estimate(e));
                e.tier = need <= 128 ? 128 : need <= 512 ? 512 : need <= 2048 ? 2048 : 8192;
                e.template = $"Sprite_{e.blend}_{(e.modelSpace ? "Local" : "World")}_{e.tier}";
            }
            var asset = EffectTemplates.Load(e.template, e.tier);
            if (!asset)
            {
                warn($"emitter {e.name}: VFX template {e.template} not found; the emitter has no VisualEffect");
                return;
            }
            var vfx = AddEffect(go, asset, e, data);
            vfx.SetVector4("FxColor0", e.color0);
            vfx.SetVector4("FxColor1", e.color1);
            vfx.SetVector4("FxColor2", e.color2);
            vfx.SetVector3("FxSize", e.size);
            vfx.SetFloat("FxMidTime", e.midTime);
            vfx.SetVector3("FxHeadLife", e.headLife);
            vfx.SetVector3("FxHeadDecay", e.headDecay);
            vfx.SetVector3("FxTailLife", e.tailLife);
            vfx.SetVector3("FxTailDecay", e.tailDecay);
            vfx.SetFloat("FxLifeSpan", e.lifeSpan);
            vfx.SetFloat("FxTailLength", e.tailLength);
            vfx.SetFloat("FxLongitude", e.longitude);
            vfx.SetBool("FxHeadOn", e.headOn);
            vfx.SetBool("FxTailOn", e.tailOn);
            vfx.SetBool("FxXYQuad", e.xyQuad);
            // source births a rate particle at a random point inside the frame (age = dt * rand), a squirt's at age 0.
            vfx.SetBool("FxAgeJitter", !e.squirt);

        }
    }
}
