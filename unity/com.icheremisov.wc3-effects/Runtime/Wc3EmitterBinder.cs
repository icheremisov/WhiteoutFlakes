using System;
using UnityEngine;
using UnityEngine.VFX;

namespace Wc3Effects
{
    /// <summary>
    /// Drives one PE2 emitter's <see cref="VisualEffect"/> on its <see cref="Wc3EffectPlayer"/>'s clock:
    /// the effect stays paused and moves only by <see cref="Step"/>, which the player calls each frame.
    /// The importer fills in <see cref="data"/> and <see cref="index"/>.
    /// </summary>
    [DisallowMultipleComponent]
    public class Wc3EmitterBinder : MonoBehaviour
    {
        // WC3 clamps a frame's time step to this (ClampToMax).
        const float MaxStep = 0.5f;
        // kWc3SquirtEdgeRate (particle_constants.h): a squirt fires when the rate rises through it.
        const float SquirtEdgeRate = 0.02f;

        static readonly int RateId = Shader.PropertyToID("Wc3Rate");
        static readonly int SpeedId = Shader.PropertyToID("Wc3Speed");
        static readonly int VariationId = Shader.PropertyToID("Wc3Variation");
        static readonly int LatitudeId = Shader.PropertyToID("Wc3Latitude");
        static readonly int GravityId = Shader.PropertyToID("Wc3Gravity");
        static readonly int WidthId = Shader.PropertyToID("Wc3Width");
        static readonly int LengthId = Shader.PropertyToID("Wc3Length");
        static readonly int SquirtId = Shader.PropertyToID("Wc3Squirt");
        static readonly int SpawnCountId = Shader.PropertyToID("spawnCount");

        [SerializeField] Wc3EffectData data;
        [SerializeField] int index;

        public Wc3EffectData Data => data;
        public int Index => index;
        public Wc3EffectData.Emitter Emitter => data != null && index >= 0 && index < data.emitters.Length
            ? data.emitters[index]
            : null;
        public VisualEffect Effect { get; private set; }

        /// <summary>Raised with the particle count of each squirt burst.</summary>
        public event Action<int> Squirted;

        /// <summary>
        /// Every particle it made has died: it has not emitted for a life span, which every particle lives at most.
        /// Known on the CPU at once, where <see cref="VisualEffect.aliveParticleCount"/> comes back from the GPU only
        /// every 60 frames or so.
        /// </summary>
        public bool Spent => Emitter == null || Effect == null || quiet >= Emitter.lifeSpan;

        Wc3EffectPlayer player;
        VFXEventAttribute squirt;
        // The squirt edge (particle_squirt.h SquirtEdge): last step's rate, and whether there was one.
        float lastRate;
        bool edgeValid;
        int sequenceSerial = -1;
        // Seconds of steps since the last one that could spawn.
        float quiet = float.PositiveInfinity;

        void OnEnable()
        {
            Effect = GetComponent<VisualEffect>();
            if (Effect != null)
                Effect.pause = true;
        }

        /// <summary>Sets the live parameters at the player's time, fires a due squirt and simulates <paramref name="dt"/>.</summary>
        public void Step(float dt)
        {
            var emitter = Emitter;
            if (dt <= 0 || emitter == null || Effect == null || !isActiveAndEnabled)
                return;
            if (player == null && (player = GetComponentInParent<Wc3EffectPlayer>()) == null)
                return;
            dt = Mathf.Min(dt, MaxStep);

            // As the actor: a new sequence starts the edge afresh.
            if (sequenceSerial != player.SequenceSerial)
            {
                sequenceSerial = player.SequenceSerial;
                edgeValid = false;
                lastRate = 0;
            }

            var rate = Evaluate(emitter, p => p.rate, 0);
            var visible = Evaluate(emitter, p => p.visible, 1) > 0;
            Effect.SetFloat(SpeedId, Evaluate(emitter, p => p.speed, 0));
            Effect.SetFloat(VariationId, Evaluate(emitter, p => p.variation, 0));
            Effect.SetFloat(LatitudeId, Evaluate(emitter, p => p.latitude, 0));
            Effect.SetFloat(GravityId, Evaluate(emitter, p => p.gravity, 0));
            Effect.SetFloat(WidthId, Evaluate(emitter, p => p.width, 0));
            Effect.SetFloat(LengthId, Evaluate(emitter, p => p.length, 0));
            var flow = visible && !emitter.squirt && player.Emitting ? rate : 0;
            Effect.SetFloat(RateId, flow);
            var spawns = flow > 0;

            if (emitter.squirt)
            {
                var fire = edgeValid && rate > SquirtEdgeRate && lastRate <= SquirtEdgeRate;
                lastRate = rate;
                edgeValid = true;
                var count = (int)rate;
                if (fire && count >= 1 && player.Emitting)
                {
                    squirt ??= Effect.CreateVFXEventAttribute();
                    squirt.SetFloat(SpawnCountId, count);
                    Effect.SendEvent(SquirtId, squirt);
                    spawns = true;
                    Squirted?.Invoke(count);
                }
            }

            Effect.Simulate(dt, 1);
            quiet = spawns ? 0 : quiet + dt;
        }

        // A parameter driven by a global sequence takes that curve on its clock; the rest take the sequence's.
        float Evaluate(Wc3EffectData.Emitter emitter, Func<Wc3EffectData.EmitterParams, AnimationCurve> pick, float fallback)
        {
            for (var g = 0; g < emitter.globalSequences.Length; ++g)
            {
                var curve = pick(emitter.globalSequences[g]);
                if (curve != null && curve.length > 0)
                    return curve.Evaluate(Ms(player.GlobalTime(g)));
            }
            var q = player.SequenceIndex;
            if (q < 0 || q >= emitter.sequences.Length)
                return fallback;
            var own = pick(emitter.sequences[q]);
            return own != null && own.length > 0 ? own.Evaluate(Ms(player.Time)) : fallback;
        }

        // The viewer's clock counts whole milliseconds, as the keys do: a stepped key at 0.167 s is reached
        // on the frame whose clock reads 167 ms, where 10/60 s falls just short of it.
        static float Ms(float seconds) => Mathf.Round(seconds * 1000) / 1000;
    }
}
