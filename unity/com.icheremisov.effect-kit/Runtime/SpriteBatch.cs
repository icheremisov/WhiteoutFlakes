using System;
using UnityEngine;
using UnityEngine.VFX;

namespace EffectKit
{
    /// <summary>One particle pool per compatible set. Binders supply their own clocks and transforms.</summary>
    [RequireComponent(typeof(VisualEffect)), DisallowMultipleComponent]
    public sealed class SpriteBatch : MonoBehaviour
    {
        // Four-float rows shared with FxBatch{Init,Update,Head,Tail}.hlsl.
        const int Rows = 14;
        static readonly int SourcesId = Shader.PropertyToID("FxSources");
        static readonly int CountId = Shader.PropertyToID("FxSourceCount");
        static readonly int SpawnId = Shader.PropertyToID("FxSpawn");
        static readonly int SpawnCountId = Shader.PropertyToID("spawnCount");

        [SerializeField] EmitterBinder[] sources = Array.Empty<EmitterBinder>();
        GraphicsBuffer buffer;
        VFXEventAttribute spawn;
        Vector4[] rows;
        double[] carry;
        int[] births;

        public VisualEffect Effect { get; private set; }
        public int SourceCount => sources.Length;

        void OnEnable()
        {
            if (sources.Length == 0 || !SystemInfo.supportsComputeShaders || SystemInfo.maxComputeBufferInputsVertex <= 0
                || SystemInfo.graphicsDeviceType == UnityEngine.Rendering.GraphicsDeviceType.OpenGLES3)
                return;
            Effect = GetComponent<VisualEffect>();
            if (!Effect.enabled)
                return;
            Effect.pause = true;
            if (carry == null || carry.Length != sources.Length)
            {
                rows = new Vector4[Rows * sources.Length];
                carry = new double[sources.Length];
                births = new int[sources.Length];
            }
            else
            {
                Array.Clear(rows, 0, rows.Length);
                Array.Clear(carry, 0, carry.Length);
                Array.Clear(births, 0, births.Length);
            }
            for (var i = 0; i < sources.Length; i++)
                if (sources[i] != null)
                    sources[i].Join(this, i);
            buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, rows.Length, 16);
            buffer.SetData(rows);
            Effect.SetGraphicsBuffer(SourcesId, buffer);
            Effect.SetUInt(CountId, (uint)sources.Length);
            spawn = Effect.CreateVFXEventAttribute();
        }

        void OnDisable()
        {
            if (buffer != null && Effect != null)
                Effect.SetUInt(CountId, 0);
            spawn?.Dispose();
            spawn = null;
            buffer?.Dispose();
            buffer = null;
        }

        internal void Submit(int channel, float dt, float rate, int burst, Vector4 shape, Vector4 motion, float gravity)
        {
            if (buffer == null)
                return;
            carry[channel] += Math.Max(0, rate) * (double)dt;
            int continuous = (int)carry[channel];
            carry[channel] -= continuous;
            births[channel] = continuous + burst;
            int offset = channel * Rows;
            rows[offset + 3] = shape;
            rows[offset + 4] = motion;
            rows[offset + 9].y = gravity;
        }

        internal void Step(float dt)
        {
            if (buffer == null || !Effect.isActiveAndEnabled)
                return;
            int total = 0;
            for (var i = 0; i < sources.Length; i++)
            {
                var source = sources[i];
                int offset = i * Rows;
                if (source != null && source.Emitter != null)
                {
                    var e = source.Emitter;
                    if (births[i] > 0 && source.isActiveAndEnabled)
                    {
                        var pose = e.modelSpace ? Matrix4x4.identity : source.transform.localToWorldMatrix;
                        rows[offset] = pose.GetRow(0);
                        rows[offset + 1] = pose.GetRow(1);
                        rows[offset + 2] = pose.GetRow(2);
                        total += births[i];
                    }
                    rows[offset + 5] = e.color0;
                    rows[offset + 6] = e.color1;
                    rows[offset + 7] = e.color2;
                    rows[offset + 8] = new Vector4(e.size.x, e.size.y, e.size.z, e.midTime);
                    rows[offset + 9].z = (e.headOn ? 1 : 0) | (e.tailOn ? 2 : 0) | (e.xyQuad ? 4 : 0);
                    rows[offset + 9].w = e.squirt ? 1 : 0;
                    rows[offset + 10] = e.headLife;
                    rows[offset + 11] = e.headDecay;
                    rows[offset + 12] = e.tailLife;
                    rows[offset + 13] = e.tailDecay;
                }
                rows[offset + 9].x = total;
                births[i] = 0;
            }
            buffer.SetData(rows);
            if (total > 0)
            {
                spawn.SetFloat(SpawnCountId, total);
                Effect.SendEvent(SpawnId, spawn);
            }
            Effect.Simulate(Mathf.Min(dt, EmitterBinder.MaxStep), 1);
        }
    }
}
