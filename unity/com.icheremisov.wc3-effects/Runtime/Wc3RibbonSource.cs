using System;
using UnityEngine;
using UnityEngine.VFX;

namespace Wc3Effects
{
    /// <summary>
    /// Drives one ribbon's <see cref="VisualEffect"/> (a Ribbon_* template) on its <see cref="Wc3EffectPlayer"/>'s
    /// clock. It is the CPU half of the renderer's RibbonEmitter tick (TickWc3: Prep and the emission gate), line
    /// for line with RibbonSourceMirror in tests/unity_ribbon_eval.h; Wc3RibbonInit.hlsl and Wc3RibbonUpdate.hlsl
    /// are the GPU half. The effect stays paused and moves only by <see cref="Step"/>. The importer fills in
    /// <see cref="data"/> and <see cref="index"/>.
    /// </summary>
    [DisallowMultipleComponent]
    public class Wc3RibbonSource : MonoBehaviour
    {
        // WC3 clamps a frame's time step to this (ClampToMax).
        const float MaxStep = 0.5f;
        // R15: the trail ticks at most this often; a faster frame rate adds its frames up into one tick.
        const float TickRate = 60f;
        // A frame a hair shorter than 1/60 s still ticks, so a 60 Hz player ticks every frame.
        const float TickSlack = 0.999f;

        static readonly int PrevPosId = Shader.PropertyToID("Wc3PrevPos");
        static readonly int CurrPosId = Shader.PropertyToID("Wc3CurrPos");
        static readonly int PrevDirId = Shader.PropertyToID("Wc3PrevDir");
        static readonly int CurrDirId = Shader.PropertyToID("Wc3CurrDir");
        static readonly int PrevUpId = Shader.PropertyToID("Wc3PrevUp");
        static readonly int CurrUpId = Shader.PropertyToID("Wc3CurrUp");
        static readonly int AboveId = Shader.PropertyToID("Wc3Above");
        static readonly int BelowId = Shader.PropertyToID("Wc3Below");
        static readonly int DtId = Shader.PropertyToID("Wc3Dt");
        static readonly int CarryAtEntryId = Shader.PropertyToID("Wc3CarryAtEntry");
        static readonly int OoSpanId = Shader.PropertyToID("Wc3OoSpan");
        static readonly int CountId = Shader.PropertyToID("Wc3Count");
        static readonly int StepId = Shader.PropertyToID("Wc3Step");
        static readonly int EpochId = Shader.PropertyToID("Wc3Epoch");
        static readonly int RgbId = Shader.PropertyToID("Wc3Rgb");
        static readonly int AlphaId = Shader.PropertyToID("Wc3Alpha");
        static readonly int CellId = Shader.PropertyToID("Wc3Cell");
        static readonly int EmitId = Shader.PropertyToID("Wc3Emit");
        static readonly int SpawnCountId = Shader.PropertyToID("spawnCount");

        [SerializeField] Wc3EffectData data;
        [SerializeField] int index;

        public Wc3EffectData Data => data;
        public int Index => index;
        public Wc3EffectData.Ribbon Ribbon => data != null && index >= 0 && index < data.ribbons.Length
            ? data.ribbons[index]
            : null;
        public VisualEffect Effect { get; private set; }

        /// <summary>
        /// Every edge it laid has died: it has not emitted for a life span, which every edge lives at most.
        /// </summary>
        public bool Spent => Ribbon == null || Effect == null || quiet >= Ribbon.lifeSpan;

        /// <summary>The ticks so far; an edge records the one it was born on.</summary>
        public int Ticks => step;
        /// <summary>Raised after each tick with the edges it spawned (0 when it did not emit).</summary>
        public event Action<int> Ticked;

        struct Pose
        {
            public Vector3 pos, dir, up;
        }

        Wc3EffectPlayer player;
        VFXEventAttribute burst;
        float pending;
        bool posSet;
        Pose prev, curr;
        float carry;
        int step, epoch;
        // Seconds of ticks since the last one that emitted.
        float quiet = float.PositiveInfinity;

        void OnEnable()
        {
            Effect = GetComponent<VisualEffect>();
            if (Effect != null)
                Effect.pause = true;
        }

        /// <summary>Adds <paramref name="seconds"/> to the clock and runs a tick once 1/60 s has gathered.</summary>
        public void Step(float seconds)
        {
            var ribbon = Ribbon;
            if (seconds <= 0 || ribbon == null || Effect == null || !isActiveAndEnabled)
                return;
            if (player == null && (player = GetComponentInParent<Wc3EffectPlayer>()) == null)
                return;
            pending += seconds;
            if (pending < TickSlack / TickRate)
                return;
            var frame = Mathf.Min(pending, MaxStep);
            pending = 0;
            Tick(ribbon, frame);
        }

        void Tick(Wc3EffectData.Ribbon ribbon, float frame)
        {
            // SetPose: the node's origin and its images of WC3 +Z and +Y (Unity +Y and -X), in world space.
            var t = transform;
            var pose = new Pose
            {
                pos = t.position,
                dir = t.TransformVector(Vector3.up).normalized,
                up = t.TransformVector(Vector3.left).normalized,
            };
            if (posSet)
            {
                prev = curr;
            }
            else
            {
                prev = pose;
                carry = 0;
                posSet = true;
            }
            curr = pose;

            // Prep: the clamp, then a step past the life span clears the trail (a new epoch) and moves nothing.
            var life = Mathf.Max(ribbon.lifeSpan, 0.25f);
            var dt = Mathf.Clamp(frame, 0, MaxStep);
            if (dt >= life)
            {
                ++epoch;
                prev = curr;
                carry = 0;
                dt = 0;
            }
            ++step;

            var visibility = Evaluate(ribbon, p => p.visible, 1);
            var above = Evaluate(ribbon, p => p.above, 0);
            var below = Evaluate(ribbon, p => p.below, 0);
            var emit = posSet && visibility > 0 && dt > 0 && ribbon.rate > 0 && player.Emitting;

            var count = 0;
            float carryAtEntry = 0, ooSpan = 1;
            if (emit)
            {
                // AdvanceEmissionCarry.
                carryAtEntry = carry;
                var end = carry + dt * ribbon.rate;
                var span = end - carry;
                count = Mathf.FloorToInt(end);
                ooSpan = span > 1e-6f ? 1 / span : 1;
                carry = end - Mathf.Floor(end);
            }

            Effect.SetVector3(PrevPosId, prev.pos);
            Effect.SetVector3(CurrPosId, curr.pos);
            Effect.SetVector3(PrevDirId, prev.dir);
            Effect.SetVector3(CurrDirId, curr.dir);
            Effect.SetVector3(PrevUpId, prev.up);
            Effect.SetVector3(CurrUpId, curr.up);
            Effect.SetFloat(AboveId, above);
            Effect.SetFloat(BelowId, below);
            Effect.SetFloat(DtId, dt);
            Effect.SetFloat(CarryAtEntryId, carryAtEntry);
            Effect.SetFloat(OoSpanId, ooSpan);
            Effect.SetInt(CountId, count);
            Effect.SetFloat(StepId, step);
            Effect.SetFloat(EpochId, epoch);

            // The look of the whole strip at this tick; an invisible ribbon draws nothing (R20).
            Effect.SetVector3(RgbId, new Vector3(
                Evaluate(ribbon, p => p.colorR, 1), Evaluate(ribbon, p => p.colorG, 1), Evaluate(ribbon, p => p.colorB, 1)));
            Effect.SetFloat(AlphaId, visibility > 0 ? Evaluate(ribbon, p => p.alpha, 1) : 0);
            Effect.SetFloat(CellId, Cell(Evaluate(ribbon, p => p.slot, 0), ribbon.rows, ribbon.cols));

            if (emit)
            {
                burst ??= Effect.CreateVFXEventAttribute();
                burst.SetFloat(SpawnCountId, count + 1);
                Effect.SendEvent(EmitId, burst);
            }

            // The graph runs on Wc3Dt; the VFX step only has to be positive for Update to run.
            Effect.Simulate(Mathf.Max(frame, 1e-4f), 1);
            quiet = emit ? 0 : quiet + frame;
            Ticked?.Invoke(emit ? count + 1 : 0);
        }

        /// <summary>
        /// The Wc3Particle cell of texture slot <paramref name="slot"/> on a ribbon, whose u runs along the strip:
        /// the flip book goes to the shader as (rows, cols), so the cell counts the slot's column first (R17).
        /// </summary>
        public static float Cell(float slot, int rows, int cols)
        {
            rows = Mathf.Max(rows, 1);
            cols = Mathf.Max(cols, 1);
            var s = Mathf.Max(Mathf.FloorToInt(slot), 0);
            return s % cols * rows + s / cols;
        }

        // A parameter driven by a global sequence takes that curve on its clock; the rest take the sequence's.
        float Evaluate(Wc3EffectData.Ribbon ribbon, Func<Wc3EffectData.RibbonParams, AnimationCurve> pick, float fallback)
        {
            for (var g = 0; g < ribbon.globalSequences.Length; ++g)
            {
                var curve = pick(ribbon.globalSequences[g]);
                if (curve != null && curve.length > 0)
                    return curve.Evaluate(Wc3EmitterBinder.Ms(player.GlobalTime(g)));
            }
            var q = player.SequenceIndex;
            if (q < 0 || q >= ribbon.sequences.Length)
                return fallback;
            var own = pick(ribbon.sequences[q]);
            return own != null && own.length > 0 ? own.Evaluate(Wc3EmitterBinder.Ms(player.Time)) : fallback;
        }
    }
}
