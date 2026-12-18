using System;
using UnityEngine;
using UnityEngine.VFX;

namespace EffectKit
{
    /// <summary>
    /// Drives one sprite emitter's <see cref="VisualEffect"/> on its <see cref="EffectPlayer"/>'s clock:
    /// the effect stays paused and moves only by <see cref="Step"/>, which the player calls each frame.
    /// The importer fills in <see cref="data"/> and <see cref="index"/>.
    /// </summary>
    [DisallowMultipleComponent]
    public class EmitterBinder : MonoBehaviour
    {
        // The source renderer clamps a frame's time step to this (ClampToMax).
        internal const float MaxStep = 0.5f;
        // A squirt fires when the rate rises through it.
        const float SquirtEdgeRate = 0.02f;

        static readonly int RateId = Shader.PropertyToID("FxRate");
        static readonly int SpeedId = Shader.PropertyToID("FxSpeed");
        static readonly int VariationId = Shader.PropertyToID("FxVariation");
        static readonly int LatitudeId = Shader.PropertyToID("FxLatitude");
        static readonly int GravityId = Shader.PropertyToID("FxGravity");
        static readonly int WidthId = Shader.PropertyToID("FxWidth");
        static readonly int LengthId = Shader.PropertyToID("FxLength");
        static readonly int SquirtId = Shader.PropertyToID("FxSquirt");
        static readonly int SpawnCountId = Shader.PropertyToID("spawnCount");

        [SerializeField] EffectData data;
        [SerializeField] int index;

        public EffectData Data => data;
        public int Index => index;
        public EffectData.SpriteEmitter Emitter => data != null && index >= 0 && index < data.spriteEmitters.Length
            ? data.spriteEmitters[index]
            : null;
        SpriteBatch group;
        int channel;
        VisualEffect standalone;
        public VisualEffect Effect => group != null ? group.Effect : standalone;

        internal void Join(SpriteBatch owner, int slot)
        {
            group = owner;
            channel = slot;
        }

        /// <summary>Raised with the particle count of each squirt burst.</summary>
        public event Action<int> Squirted;

        /// <summary>
        /// Every particle it made has died: it has not emitted for a life span, which every particle lives at most.
        /// Known on the CPU at once, where <see cref="VisualEffect.aliveParticleCount"/> comes back from the GPU only
        /// every 60 frames or so.
        /// </summary>
        public bool Spent => Emitter == null || Effect == null || quiet >= Emitter.lifeSpan;

        EffectPlayer player;
        VFXEventAttribute squirt;
        // The squirt edge (particle_squirt.h SquirtEdge): last step's rate, and whether there was one. Kept across
        // sequences, as the actor keeps its sprite state.
        float lastRate;
        bool edgeValid;
        // Seconds of steps since the last one that could spawn.
        float quiet = float.PositiveInfinity;

        int boundSequence = int.MinValue;
        Track emission, visibility, speed, variation, latitude, gravity, width, length;
        float lastFlow;
        int batchRate, batchPose, batchShape, batchMotion;
        bool batched;

        void OnEnable()
        {
            boundSequence = int.MinValue;
            player = GetComponentInParent<EffectPlayer>();
            batched = player != null && player.TailBatch != null;
            standalone = batched ? player.TailBatch : GetComponent<VisualEffect>();
            if (batched)
            {
                batchRate = Shader.PropertyToID("FxRate" + index);
                batchPose = Shader.PropertyToID("FxPose" + index);
                batchShape = Shader.PropertyToID("FxShape" + index);
                batchMotion = Shader.PropertyToID("FxMotion" + index);
                var e = Emitter;
                var style = new Matrix4x4();
                style.SetRow(0, e.color0);
                style.SetRow(1, e.color1);
                style.SetRow(2, e.color2);
                style.SetRow(3, new Vector4(e.size.x, e.size.y, e.size.z, e.midTime));
                Effect.SetMatrix4x4(Shader.PropertyToID("FxStyle" + index), style);
            }
            if (Effect != null)
                Effect.pause = true;
        }

        void OnDisable()
        {
            if (batched && Effect != null)
                Effect.SetFloat(batchRate, 0);
        }

        /// <summary>Sets the live parameters at the player's time, fires a due squirt and simulates <paramref name="dt"/>.</summary>
        public void Step(float dt)
        {
            var emitter = Emitter;
            if (dt <= 0 || emitter == null || Effect == null || !isActiveAndEnabled)
                return;
            if (player == null && (player = GetComponentInParent<EffectPlayer>()) == null)
                return;
            dt = Mathf.Min(dt, MaxStep);

            var changed = boundSequence != player.SequenceIndex;
            if (changed)
            {
                boundSequence = player.SequenceIndex;
                emission = Resolve(emitter, p => p.rate);
                visibility = Resolve(emitter, p => p.visible, 1);
                speed = Resolve(emitter, p => p.speed);
                variation = Resolve(emitter, p => p.variation);
                latitude = Resolve(emitter, p => p.latitude);
                gravity = Resolve(emitter, p => p.gravity);
                width = Resolve(emitter, p => p.width);
                length = Resolve(emitter, p => p.length);
            }

            var rate = emission.Sample(player);
            var visible = visibility.Sample(player) > 0;
            var flow = visible && !emitter.squirt && player.Emitting ? rate : 0;
            if (group == null && batched)
            {
                if (flow > 0)
                    Effect.SetMatrix4x4(batchPose, transform.localToWorldMatrix);
                if (changed || width.Animated || length.Animated)
                    Effect.SetVector4(batchShape, new Vector4(width.Sample(player), length.Sample(player),
                        emitter.lifeSpan, emitter.tailLength));
                if (changed || speed.Animated || variation.Animated || latitude.Animated)
                    Effect.SetVector4(batchMotion, new Vector4(speed.Sample(player), variation.Sample(player),
                        latitude.Sample(player), emitter.longitude));
            }
            else if (group == null)
            {
                Apply(SpeedId, speed, changed);
                Apply(VariationId, variation, changed);
                Apply(LatitudeId, latitude, changed);
                Apply(GravityId, gravity, changed);
                Apply(WidthId, width, changed);
                Apply(LengthId, length, changed);
            }
            if (group == null && (changed || flow != lastFlow))
            {
                Effect.SetFloat(batched ? batchRate : RateId, flow);
                lastFlow = flow;
            }
            int burst = 0;

            if (emitter.squirt)
            {
                var fire = edgeValid && rate > SquirtEdgeRate && lastRate <= SquirtEdgeRate;
                lastRate = rate;
                edgeValid = true;
                var count = (int)rate;
                if (fire && count >= 1 && player.Emitting)
                {
                    burst = count;
                    if (group == null)
                    {
                        squirt ??= Effect.CreateVFXEventAttribute();
                        squirt.SetFloat(SpawnCountId, count);
                        Effect.SendEvent(SquirtId, squirt);
                    }
                    Squirted?.Invoke(count);
                }
            }

            if (group != null)
            {
                group.Submit(channel, dt, flow, burst,
                    new Vector4(width.Sample(player), length.Sample(player), emitter.lifeSpan, emitter.tailLength),
                    new Vector4(speed.Sample(player), variation.Sample(player), latitude.Sample(player), emitter.longitude),
                    gravity.Sample(player));
            }
            else if (!batched)
                Effect.Simulate(dt, 1);
            quiet = flow > 0 || burst > 0 ? 0 : quiet + dt;
        }

        void Apply(int id, Track track, bool changed)
        {
            if (changed || track.Animated)
                Effect.SetFloat(id, track.Sample(player));
        }

        Track Resolve(EffectData.SpriteEmitter emitter, Func<EffectData.SpriteEmitterParams, AnimationCurve> pick,
            float fallback = 0)
        {
            for (var g = 0; g < emitter.globalSequences.Length; ++g)
            {
                var curve = pick(emitter.globalSequences[g]);
                if (curve != null && curve.length > 0)
                    return new Track(curve, g, fallback);
            }
            var local = boundSequence >= 0 && boundSequence < emitter.sequences.Length
                ? pick(emitter.sequences[boundSequence])
                : null;
            return new Track(local, -1, fallback);
        }

        readonly struct Track
        {
            readonly AnimationCurve curve;
            readonly int global;
            readonly float constant;

            public Track(AnimationCurve source, int global, float fallback)
            {
                var count = source?.length ?? 0;
                curve = count > 1 ? source : null;
                this.global = global;
                constant = count == 1 ? source[0].value : fallback;
            }

            public bool Animated => curve != null;

            public float Sample(EffectPlayer owner) => Animated
                ? curve.Evaluate(Ms(global < 0 ? owner.Time : owner.GlobalTime(global)))
                : constant;
        }

        // The viewer runs on lround'ed whole ms, so 10/60 s (166.67 ms) reads as 167 ms and reaches a key at 0.167 s.
        internal static float Ms(float seconds) => Mathf.Round(seconds * 1000) / 1000;
    }
}
