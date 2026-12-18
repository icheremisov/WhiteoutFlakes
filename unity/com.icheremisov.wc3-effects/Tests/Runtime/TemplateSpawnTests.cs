#if UNITY_EDITOR
using System.Collections;
using System.Collections.Generic;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.VFX;

namespace Wc3Effects.Tests
{
    // The gate for the PE2 templates' kernels: a template whose HLSL fails to compile imports
    // without complaint and only spawns nothing, so each mode and space is run for real.
    public class TemplateSpawnTests
    {
        const int MaxFrames = 300;

        static IEnumerable<string> OnePerModeAndSpace()
        {
            foreach (var m in new[] { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" })
            foreach (var s in new[] { "Local", "World" })
                yield return $"PE2_{m}_{s}_512";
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
            foreach (var vfx in Object.FindObjectsByType<VisualEffect>(FindObjectsInactive.Include,
                                                                        FindObjectsSortMode.None))
                Object.Destroy(vfx.gameObject);
            yield return null;
        }

        static VisualEffect Spawn(string name)
        {
            var path = $"Packages/com.icheremisov.wc3-effects/VFX/{name}.vfx";
            var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path);
            Assert.IsNotNull(asset, path);
            var vfx = new GameObject(name).AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            vfx.SetFloat("Wc3Speed", 1);
            vfx.SetFloat("Wc3LifeSpan", 10);
            vfx.SetVector3("Wc3Size", new Vector3(0.5f, 0.5f, 0.5f));
            vfx.SetBool("Wc3HeadOn", true);
            vfx.SetBool("Wc3TailOn", true);
            return vfx;
        }

        [UnityTest]
        public IEnumerator TemplateSpawns([ValueSource(nameof(OnePerModeAndSpace))] string name)
        {
            var vfx = Spawn(name);
            vfx.SetFloat("Wc3Rate", 100);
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
        public IEnumerator SquirtSpawnsItsCount()
        {
            const int count = 7;
            var vfx = Spawn("PE2_Blend_Local_512");
            vfx.SetFloat("Wc3Rate", 0);
            vfx.Play();
            yield return null;
            var squirt = vfx.CreateVFXEventAttribute();
            squirt.SetFloat("spawnCount", count);
            vfx.SendEvent("Wc3Squirt", squirt);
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
    }
}
#endif
