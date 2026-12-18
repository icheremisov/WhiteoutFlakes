using System;
using System.Collections.Generic;
using UnityEngine;

namespace Wc3Effects
{
    /// <summary>
    /// A PE1 emitter (stage 4, R22-R25): particles that are whole models, simulated on the CPU as the renderer's
    /// <c>ChildModelEmitter</c> does, step for step and draw for draw (<c>tests/unity_pe1_eval.h</c> is the same
    /// code in C++, held to the renderer). Each live particle carries an instance of the child package's prefab at
    /// the scene root: at the particle's position, unrotated, scale 1, playing its first sequence on its owner's
    /// clock. Its <see cref="Wc3EffectPlayer"/> steps it from <c>StepEmitters</c>; the importer fills in
    /// <see cref="data"/> and <see cref="index"/>.
    /// </summary>
    [DisallowMultipleComponent]
    public class Wc3ModelSpawner : MonoBehaviour
    {
        // WC3 clamps a frame's time step to this (ClampToMax); no sub-steps.
        const float MaxStep = 0.5f;
        // particle_constants.h: kPoolHeadroom, kCompactOdds, kCompactSeedSalt.
        const float PoolHeadroom = 1.15f;
        const uint CompactOdds = 32;
        const uint CompactSeedSalt = 0x5BF03635u;
        /// <summary>The reference's seed base; the player's seed 0 is the reference's seed 0 (R23).</summary>
        public const uint SeedBase = 0x1234567u;
        // rnd_seed.h kPe1SeedSalt: PE1 emitter i of an actor draws from MixSeed(actor, 0x8000 + i).
        const uint Pe1SeedSalt = 0x8000u;
        /// <summary>The viewer's kMaxChildModelDepth: a player this deep spawns no models (its particles still run).</summary>
        public const int MaxDepth = 3;
        /// <summary>The viewer's kMaxChildModelInstances, per scene there and per root effect here.</summary>
        public const int MaxInstances = 256;

        [SerializeField] Wc3EffectData data;
        [SerializeField] int index;

        public Wc3EffectData Data => data;
        public int Index => index;
        public Wc3EffectData.Pe1 Emitter => data != null && index >= 0 && index < data.pe1.Length ? data.pe1[index] : null;

        /// <summary>A live particle: its world position, velocity and age, and the model it carries, if any.</summary>
        public struct Particle
        {
            public Vector3 position, velocity;
            public float age;
            /// <summary>Null when its birth spawned no model: past the depth or instance cap, or no child prefab.</summary>
            public Wc3EffectPlayer model;
            internal bool born;
        }

        readonly List<Particle> alive = new();

        /// <summary>The live particles, in the order the renderer keeps them (a death swaps the last into its place).</summary>
        public IReadOnlyList<Particle> Alive => alive;
        /// <summary>The pool's room: it grows with the rate and life span, and empties now and then once all are dead.</summary>
        public uint Capacity => capacity;
        /// <summary>Nothing alive: after a release, the effect may go.</summary>
        public bool Spent => alive.Count == 0;
        /// <summary>The longest life a particle can have: the static one or the longest animated one.</summary>
        public float LongestLife
        {
            get
            {
                var e = Emitter;
                if (e == null)
                    return 0;
                var most = e.lifeSpan;
                foreach (var p in e.sequences)
                    most = Mathf.Max(most, MaxKey(p.lifeSpan));
                foreach (var p in e.globalSequences)
                    most = Mathf.Max(most, MaxKey(p.lifeSpan));
                return most;
            }
        }

        Wc3EffectPlayer player;
        Wc3Random rnd, compact;
        bool seeded;
        uint capacity;
        float numNew;

        /// <summary>
        /// One frame: the models alive since the last step move on by <paramref name="seconds"/>, then the particles
        /// are born and move by the clamped step, the dead take their models with them and the newborn get theirs.
        /// </summary>
        public void Step(float seconds)
        {
            var e = Emitter;
            if (e == null || !isActiveAndEnabled)
                return;
            if (player == null && (player = GetComponentInParent<Wc3EffectPlayer>()) == null)
                return;
            if (!seeded)
                Seed();

            // The viewer animates the child actors before it simulates the particles that move them.
            for (var i = 0; i < alive.Count; ++i)
                if (alive[i].model != null)
                    alive[i].model.Advance(seconds);

            var dt = Mathf.Clamp(seconds, 0, MaxStep);
            var rate = Evaluate(e, p => p.rate, 0);
            var speed = Evaluate(e, p => p.speed, 0);
            var latitude = Evaluate(e, p => p.latitude, 0);
            var longitude = Evaluate(e, p => p.longitude, 0);
            var gravity = Evaluate(e, p => p.gravity, 0);
            var animatedLife = Evaluate(e, p => p.lifeSpan, -1);
            var life = animatedLife >= 0 ? animatedLife : e.lifeSpan;
            // A released effect stops emitting, as its PE2 emitters do; what is alive lives on.
            var visible = Evaluate(e, p => p.visible, 1) > 0 && player.Emitting;

            // Sync: the pool only grows, and only while visible.
            if (visible && rate > 0 && life > 0)
            {
                var room = (uint)(PoolHeadroom * rate * life);
                if (room > capacity)
                    capacity = room;
            }

            // Emit: WC3 keeps what it could not serve (dropUnservedEmission = false).
            if (visible)
            {
                numNew += dt * rate;
                var planned = numNew >= 1 ? (uint)numNew : 0u;
                uint emitted = 0;
                while (planned > 0 && alive.Count < capacity)
                {
                    var p = new Particle { born = true };
                    // Four draws, in the renderer's order; PE1 has no speed variation, the fourth is spent all the same.
                    p.age = dt * rnd.Real();
                    var rotY = latitude * rnd.Reals();
                    var rotZ = longitude * rnd.Reals();
                    var s = speed * (1.0f + rnd.Reals() * 0.0f);
                    // ConeVelocity in the node's own axes (WC3: z along the cone), then through the node, its scale included.
                    var vx = s * Mathf.Sin(rotY);
                    var vz = s * Mathf.Cos(rotY);
                    var vy = vx * Mathf.Sin(rotZ);
                    vx *= Mathf.Cos(rotZ);
                    p.position = transform.position;
                    p.velocity = transform.TransformVector(FromWc3(vx, vy, vz));
                    alive.Add(p);
                    ++emitted;
                    --planned;
                }
                numNew -= emitted;
            }

            // Advance: the newborn age and move in their own step; death comes before the move.
            var g = new Vector3(0, -gravity, 0);
            for (var i = 0; i < alive.Count;)
            {
                var p = alive[i];
                p.age += dt;
                if (life <= p.age)
                {
                    Release(p.model);
                    var last = alive.Count - 1;
                    alive[i] = alive[last];
                    alive.RemoveAt(last);
                    continue;
                }
                p.position += p.velocity * dt + 0.5f * g * dt * dt;
                p.velocity += g * dt;
                alive[i] = p;
                ++i;
            }

            if (alive.Count == 0 && compact.Dice(CompactOdds) == 0)
                capacity = 0;

            // The models: the newborn's spawn now, past the caps nothing does; all follow their particles.
            for (var i = 0; i < alive.Count; ++i)
            {
                var p = alive[i];
                if (p.born)
                {
                    p.born = false;
                    p.model = Spawn(e, p.position);
                }
                if (p.model != null)
                    p.model.transform.position = p.position;
                alive[i] = p;
            }
        }

        /// <summary>Destroys every model the particles carry, their own children included; the particles stay.</summary>
        public void ReleaseModels()
        {
            for (var i = 0; i < alive.Count; ++i)
            {
                var p = alive[i];
                Release(p.model);
                p.model = null;
                alive[i] = p;
            }
        }

        void OnDestroy() => ReleaseModels();

        void Seed()
        {
            seeded = true;
            var actor = Wc3Random.MixSeed(SeedBase, unchecked((uint)player.seed));
            var seed = Wc3Random.MixSeed(actor, Pe1SeedSalt + (uint)index);
            rnd = new Wc3Random(Wc3Random.MixSeed(seed));
            compact = new Wc3Random(Wc3Random.MixSeed(seed ^ CompactSeedSalt));
        }

        Wc3EffectPlayer Spawn(Wc3EffectData.Pe1 e, Vector3 position)
        {
            var root = player.Root;
            if (e.child == null || player.Depth >= MaxDepth || root.pe1Instances >= MaxInstances)
                return null;
            // At the scene root: the child takes neither the effect's rotation nor its scale (R24).
            var go = Instantiate(e.child, position, Quaternion.identity);
            go.name = e.child.name;
            go.transform.localScale = Vector3.one;
            if (!go.TryGetComponent(out Wc3EffectPlayer model))
            {
                Wc3EffectPlayer.DestroyObject(go);
                return null;
            }
            model.AttachTo(player);
            ++root.pe1Instances;
            return model;
        }

        void Release(Wc3EffectPlayer model)
        {
            if (model == null)
                return;
            if (player != null)
                --player.Root.pe1Instances;
            model.DestroyTree();
        }

        // A parameter driven by a global sequence takes that curve on its clock; the rest take the sequence's.
        float Evaluate(Wc3EffectData.Pe1 e, Func<Wc3EffectData.Pe1Params, AnimationCurve> pick, float fallback)
        {
            for (var g = 0; g < e.globalSequences.Length; ++g)
            {
                var curve = pick(e.globalSequences[g]);
                if (curve != null && curve.length > 0)
                    return curve.Evaluate(Wc3EmitterBinder.Ms(player.GlobalTime(g)));
            }
            var q = player.SequenceIndex;
            if (q < 0 || q >= e.sequences.Length)
                return fallback;
            var own = pick(e.sequences[q]);
            if (own == null || own.length == 0)
                return fallback;
            // The viewer's PE1 state takes the loop frame as elapsed % length; the same whole-ms boundary as events.
            var time = Wc3EmitterBinder.Ms(player.Time);
            var seq = player.Data.sequences[q];
            var lengthMs = Wc3EffectPlayer.WholeMs(seq.length);
            if (seq.loop && lengthMs > 0)
                time = (Wc3EffectPlayer.WholeMs(time) % lengthMs) / 1000f;
            return own.Evaluate(time);
        }

        /// <summary>A WC3 direction in Unity axes: (x, y, z) to (-y, z, x), as the export maps every node.</summary>
        public static Vector3 FromWc3(float x, float y, float z) => new(-y, z, x);

        static float MaxKey(AnimationCurve curve)
        {
            var most = 0f;
            if (curve == null)
                return most;
            for (var i = 0; i < curve.length; ++i)
                most = Mathf.Max(most, curve[i].value);
            return most;
        }
    }
}
