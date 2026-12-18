#if UNITY_EDITOR
using System.Collections;
using System.Collections.Generic;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.VFX;

namespace EffectKit.Tests
{
    // The gate for the sprite templates' kernels: a template whose HLSL fails to compile imports
    // without complaint and only spawns nothing, so each mode and space is run for real.
    public class TemplateSpawnTests
    {
        const int MaxFrames = 300;

        static IEnumerable<string> OnePerModeAndSpace()
        {
            foreach (var m in new[] { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" })
            foreach (var s in new[] { "Local", "World" })
                yield return $"Sprite_{m}_{s}_128";
        }

        Camera m_Camera;

        [SetUp]
        public void SetUp()
        {
            m_Camera = new GameObject("camera").AddComponent<Camera>();
            m_Camera.transform.position = new Vector3(0, 0, -5);
        }

        // Also on a failed assert: a leaked effect keeps spawning into the next test's count.
        [UnityTearDown]
        public IEnumerator TearDown()
        {
            Object.Destroy(m_Camera.gameObject);
            foreach (var vfx in Object.FindObjectsByType<VisualEffect>(FindObjectsInactive.Include))
                Object.Destroy(vfx.gameObject);
            yield return null;
        }

        static VisualEffect Spawn(string name)
        {
            var path = $"Packages/com.icheremisov.effect-kit/VFX/{name}.vfx";
            var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path);
            Assert.IsNotNull(asset, path);
            var vfx = new GameObject(name).AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            vfx.SetFloat("FxSpeed", 1);
            vfx.SetFloat("FxLifeSpan", 10);
            vfx.SetVector3("FxSize", new Vector3(0.5f, 0.5f, 0.5f));
            vfx.SetBool("FxHeadOn", true);
            vfx.SetBool("FxTailOn", true);
            return vfx;
        }

        [UnityTest]
        public IEnumerator TemplateSpawns([ValueSource(nameof(OnePerModeAndSpace))] string name)
        {
            var vfx = Spawn(name);
            vfx.SetFloat("FxRate", 100);
            vfx.Play();
            // A fresh import compiles the shaders asynchronously, and the effect waits for them.
            var alive = 0;
            for (var i = 0; i < MaxFrames && alive == 0; i++)
            {
                yield return null;
                m_Camera.Render();
                alive = vfx.aliveParticleCount;
            }
            Assert.Greater(alive, 0, name + " spawned nothing");
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator Ribbon_SteppedWithEmitter_SpawnsEdges()
        {
            var player = RuntimeFixtures.Spawn("RibbonEffect");
            player.Play("Stand");
            var source = player.GetComponentInChildren<RibbonSource>();
            try
            {
                for (var i = 0; i < MaxFrames && source.Effect.aliveParticleCount == 0; ++i)
                {
                    player.Advance(1f / 60);
                    yield return null;
                    m_Camera.Render();
                }
                Assert.Greater(source.Effect.aliveParticleCount, 0);
            }
            finally
            {
                Object.Destroy(player.gameObject);
            }
        }

        [UnityTest]
        public IEnumerator SquirtSpawnsItsCount()
        {
            const int count = 7;
            var vfx = Spawn("Sprite_Blend_Local_128");
            vfx.SetFloat("FxRate", 0);
            vfx.Play();
            yield return null;
            var squirt = vfx.CreateVFXEventAttribute();
            squirt.SetFloat("spawnCount", count);
            vfx.SendEvent("FxSquirt", squirt);
            // The alive count is read back from the GPU a few frames late.
            var alive = 0;
            for (var i = 0; i < MaxFrames && alive != count; i++)
            {
                yield return null;
                m_Camera.Render();
                alive = vfx.aliveParticleCount;
            }
            Assert.AreEqual(count, alive);
            // And no more come: the rate is zero.
            for (var i = 0; i < 5; i++)
            {
                yield return null;
                m_Camera.Render();
            }
            Assert.AreEqual(count, vfx.aliveParticleCount);
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator SharedTails_ThreeSources_UseOnePoolAndIndependentLifetimes()
        {
            var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(
                "Packages/com.icheremisov.effect-kit/VFX/TailBatch_Additive_World_128.vfx");
            var vfx = new GameObject("Shared Tails").AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            var systems = new List<string>();
            vfx.GetParticleSystemNames(systems);
            Assert.AreEqual(1, systems.Count);
            Assert.AreEqual(128, vfx.GetParticleSystemInfo(systems[0]).capacity);
            for (var i = 0; i < 3; ++i)
            {
                vfx.SetFloat("FxRate" + i, 20);
                vfx.SetVector4("FxMotion" + i, new Vector4(1, 0, 0, 0));
                vfx.SetVector4("FxShape" + i, new Vector4(0, 0, (i + 1) * 0.5f, 1));
            }
            vfx.pause = true;
            // The three streams settle at 10, 20 and 30 alive. A lost source ID gives 30 or 90.
            for (var i = 0; i < MaxFrames; ++i)
            {
                vfx.Simulate(1f / 60, 1);
                yield return null;
                m_Camera.Render();
                if (i > 120 && vfx.aliveParticleCount >= 57 && vfx.aliveParticleCount <= 63)
                    break;
            }
            Assert.That(vfx.aliveParticleCount, Is.InRange(57, 63));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator Batch_FiveDifferentLifetimes_UsesEverySourceChannel()
        {
            var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(
                "Packages/com.icheremisov.effect-kit/VFX/BatchDual_Additive_World_128.vfx");
            var vfx = new GameObject("Five sources").AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            vfx.pause = true;
            var names = new List<string>();
            vfx.GetParticleSystemNames(names);
            Assert.AreEqual(1, names.Count);
            var rows = new Vector4[5 * 14];
            for (int i = 0; i < 5; i++)
            {
                int slot = 14 * i;
                for (int k = 0; k < 3; k++)
                    rows[slot + k] = Matrix4x4.identity.GetRow(k);
                rows[slot + 3] = new Vector4(0, 0, 0.125f * (i + 1), 1);
                rows[slot + 4] = new Vector4(1, 0, 0, 0);
                rows[slot + 9] = new Vector4(i + 1, 1, 3, 1);
            }
            using var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, rows.Length, 16);
            buffer.SetData(rows);
            vfx.SetGraphicsBuffer("FxSources", buffer);
            vfx.SetUInt("FxSourceCount", 5);
            using var spawn = vfx.CreateVFXEventAttribute();
            spawn.SetFloat("spawnCount", 5);
            // Each step spawns one particle per channel. The lifetimes span 2, 4, 6, 8 and 10 steps.
            // Update also runs on birth, leaving 1 + 3 + 5 + 7 + 9 live particles at steady state.
            for (int frame = 0; frame < MaxFrames; ++frame)
            {
                vfx.SendEvent("FxSpawn", spawn);
                vfx.Simulate(0.0625f, 1);
                yield return null;
                m_Camera.Render();
                if (frame > 70 && vfx.aliveParticleCount == 25)
                    break;
            }
            Assert.AreEqual(25, vfx.aliveParticleCount);
            LogAssert.NoUnexpectedReceived();
        }
    }
}
#endif
