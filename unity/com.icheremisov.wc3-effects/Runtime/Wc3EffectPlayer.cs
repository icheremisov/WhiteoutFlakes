using System;
using System.Linq;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

namespace Wc3Effects
{
    /// <summary>
    /// The effect's clock: one sequence on layer 0 of a manually evaluated graph, each global
    /// sequence on a layer above it with its own looping time. Steps its PE2 emitters and ribbons on the same clock.
    /// </summary>
    public class Wc3EffectPlayer : MonoBehaviour
    {
        // A fading Opaque/AlphaKey layer switches to its blended variant below this alpha.
        const float PromoteBelow = 0.99f;

        [SerializeField] Wc3EffectData data;
        public bool autoStand = true;
        public float timeScale = 1;

        /// <summary>Raised once, when <see cref="Release"/> destroys the effect.</summary>
        public event Action<Wc3EffectPlayer> Released;

        public Wc3EffectData Data => data;
        /// <summary>Seconds into <see cref="Current"/>.</summary>
        public float Time { get; private set; }
        /// <summary>The playing sequence's name; null before the first.</summary>
        public string Current => current?.name;
        /// <summary>The playing sequence's index in <see cref="Wc3EffectData.sequences"/>; -1 before the first.</summary>
        public int SequenceIndex { get; private set; } = -1;
        /// <summary>False once a release has stopped the emitters: after Death, or at once without one.</summary>
        public bool Emitting => !draining;

        /// <summary>Seconds into global sequence <paramref name="g"/>.</summary>
        public float GlobalTime(int g) => globalTimes != null && g >= 0 && g < globalTimes.Length ? globalTimes[g] : 0;

        Wc3EffectData.Sequence current;
        float[] globalTimes;
        PlayableGraph graph;
        AnimationLayerMixerPlayable mixer;
        AnimationClipPlayable sequencePlayable;
        AnimationClipPlayable[] globalPlayables;
        bool releasing, released;
        // After a release the emitters stop and the effect waits for their particles to die, at most drainLimit seconds.
        bool draining;
        float drained, drainLimit;
        Wc3EmitterBinder[] binders;
        Wc3RibbonSource[] ribbons;
        Renderer[] promotable;
        MaterialPropertyBlock block;

        void Start()
        {
            if (current != null || data == null)
                return;
            EnsureGraph();
            var first = Find("Birth") ?? Find("Stand") ?? (data.sequences.Length > 0 ? data.sequences[0] : null);
            if (first != null)
                Begin(first);
        }

        void Update() => Advance(UnityEngine.Time.deltaTime * timeScale);

        // Before Wc3Billboard (order 1000), after the animation of the frame.
        void LateUpdate()
        {
            if (!released)
                Promote();
        }

        void OnDestroy()
        {
            if (graph.IsValid())
                graph.Destroy();
        }

        /// <summary>Starts <paramref name="sequence"/> from its first frame. Ignored while releasing.</summary>
        public void Play(string sequence)
        {
            if (releasing)
                return;
            var seq = Find(sequence);
            if (seq == null)
            {
                Debug.LogWarning($"{name}: no sequence '{sequence}'", this);
                return;
            }
            Begin(seq);
        }

        /// <summary>Plays Death, if there is one, stops the emitters, then destroys the effect when their particles are gone.</summary>
        public void Release()
        {
            if (releasing)
                return;
            releasing = true;
            var death = Find("Death");
            if (death == null)
                Drain();
            else
                Begin(death);
        }

        /// <summary>
        /// Moves the clock by <paramref name="seconds"/>, poses the effect and steps its emitters. <see cref="Update"/>
        /// calls it each frame; call it at most once a frame, as each call is one <see cref="UnityEngine.VFX.VisualEffect.Simulate"/> step.
        /// </summary>
        public void Advance(float seconds)
        {
            if (released || !graph.IsValid())
                return;
            for (var g = 0; g < globalTimes.Length; ++g)
            {
                var length = data.globalSequences[g].length;
                globalTimes[g] = length > 0 ? (globalTimes[g] + seconds) % length : 0;
            }

            if (draining)
                drained += seconds;
            if (current == null)
            {
                Evaluate();
                StepEmitters(seconds);
                return;
            }
            Time += seconds;
            while (Time > current.length)
            {
                if (releasing && !draining)
                {
                    // Death has ended: its overshoot already counts towards the drain.
                    var over = Time - current.length;
                    Time = current.length;
                    Drain();
                    if (released)
                        return;
                    drained = over;
                    break;
                }
                Wc3EffectData.Sequence stand;
                if (autoStand && Is(current, "Birth") && (stand = Find("Stand")) != null)
                {
                    var over = Time - current.length;
                    SetSequence(stand);
                    Time = over;
                    continue;
                }
                // A loop wraps; anything else holds its last frame.
                Time = current.loop && current.length > 0 ? Time % current.length : current.length;
                break;
            }
            Evaluate();
            StepEmitters(seconds);
        }

        void StepEmitters(float seconds)
        {
            if (seconds <= 0)
                return;
            // A drained effect goes on the step after its last particle died, so the particles are gone first.
            if (draining && ((binders.All(b => b == null || b.Spent) && ribbons.All(r => r == null || r.Spent))
                             || drained >= drainLimit))
            {
                Finish();
                return;
            }
            foreach (var binder in binders)
                if (binder != null)
                    binder.Step(seconds);
            foreach (var ribbon in ribbons)
                if (ribbon != null)
                    ribbon.Step(seconds);
        }

        void Drain()
        {
            draining = true;
            drained = 0;
            EnsureGraph();
            drainLimit = 0;
            foreach (var binder in binders)
                if (binder != null && binder.Emitter != null)
                    drainLimit = Mathf.Max(drainLimit, binder.Emitter.lifeSpan);
            foreach (var ribbon in ribbons)
                if (ribbon != null && ribbon.Ribbon != null)
                    drainLimit = Mathf.Max(drainLimit, ribbon.Ribbon.lifeSpan);
            drainLimit += 0.5f;
            if (binders.Length == 0 && ribbons.Length == 0)
                Finish();
        }

        void Begin(Wc3EffectData.Sequence seq)
        {
            SetSequence(seq);
            Time = 0;
            Evaluate();
        }

        void SetSequence(Wc3EffectData.Sequence seq)
        {
            EnsureGraph();
            current = seq;
            SequenceIndex = Array.IndexOf(data.sequences, seq);
            if (sequencePlayable.IsValid() && current != null)
            {
                mixer.DisconnectInput(0);
                sequencePlayable.Destroy();
            }
            sequencePlayable = default;
            if (seq.clip != null)
            {
                sequencePlayable = AnimationClipPlayable.Create(graph, seq.clip);
                graph.Connect(sequencePlayable, 0, mixer, 0);
                mixer.SetInputWeight(0, 1);
            }
        }

        void EnsureGraph()
        {
            if (graph.IsValid())
                return;
            binders = GetComponentsInChildren<Wc3EmitterBinder>(true);
            ribbons = GetComponentsInChildren<Wc3RibbonSource>(true);
            graph = PlayableGraph.Create(name + ".Wc3EffectPlayer");
            graph.SetTimeUpdateMode(DirectorUpdateMode.Manual);
            if (!TryGetComponent(out Animator animator))
                animator = gameObject.AddComponent<Animator>();
            animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;

            var globals = data != null ? data.globalSequences : Array.Empty<Wc3EffectData.Sequence>();
            mixer = AnimationLayerMixerPlayable.Create(graph, 1 + globals.Length);
            AnimationPlayableOutput.Create(graph, "Wc3Effect", animator).SetSourcePlayable(mixer);
            globalTimes = new float[globals.Length];
            globalPlayables = new AnimationClipPlayable[globals.Length];
            for (var g = 0; g < globals.Length; ++g)
            {
                if (globals[g].clip == null)
                    continue;
                globalPlayables[g] = AnimationClipPlayable.Create(graph, globals[g].clip);
                graph.Connect(globalPlayables[g], 0, mixer, 1 + g);
                mixer.SetInputWeight(1 + g, 1);
            }
            graph.Play();
        }

        void Evaluate()
        {
            if (!graph.IsValid())
                return;
            // The nodes pose on the viewer's whole-ms clock, as the emitters' curves do.
            if (sequencePlayable.IsValid() && current != null)
            {
                // A looping clip wraps its own end frame to 0; the viewer shows the end frame there.
                var length = current.length;
                var time = Wc3EmitterBinder.Ms(Time);
                sequencePlayable.SetTime(current.loop && time >= length && length > 0 ? length * (1 - 1e-6) : time);
            }
            for (var g = 0; g < globalPlayables.Length; ++g)
                if (globalPlayables[g].IsValid())
                {
                    var time = Wc3EmitterBinder.Ms(globalTimes[g]);
                    globalPlayables[g].SetTime(time < data.globalSequences[g].length ? time : 0);
                }
            graph.Evaluate();
        }

        void Finish()
        {
            if (released)
                return;
            released = true;
            try
            {
                Released?.Invoke(this);
            }
            finally
            {
                Destroy(gameObject);
            }
        }

        // Swaps each promotable layer to its blended variant while its alpha is below opaque.
        void Promote()
        {
            if (data == null)
                return;
            promotable ??= ResolvePromotable();
            block ??= new MaterialPropertyBlock();
            for (var j = 0; j < promotable.Length; ++j)
            {
                var renderer = promotable[j];
                if (renderer == null)
                    continue;
                var layer = data.layers[j];
                renderer.GetPropertyBlock(block);
                var alpha = Read(layer.material, Wc3LayerKeys.GeosetAlpha) * Read(layer.material, Wc3LayerKeys.LayerAlpha);
                var want = alpha < PromoteBelow ? layer.promoted : layer.material;
                if (renderer.sharedMaterial != want)
                    renderer.sharedMaterial = want;
            }
        }

        // The animated value when the block has one, else the material's own.
        float Read(Material material, int id) =>
            block.HasFloat(id) ? block.GetFloat(id) : material.HasFloat(id) ? material.GetFloat(id) : 1;

        Renderer[] ResolvePromotable()
        {
            var result = new Renderer[data.layers.Length];
            for (var j = 0; j < result.Length; ++j)
            {
                // Placeholders of skipped layers have no material or path.
                var layer = data.layers[j];
                if (layer.material == null || layer.promoted == null || string.IsNullOrEmpty(layer.rendererPath))
                    continue;
                var node = transform.Find(layer.rendererPath);
                result[j] = node != null ? node.GetComponent<Renderer>() : null;
            }
            return result;
        }

        Wc3EffectData.Sequence Find(string sequence)
        {
            if (data == null)
                return null;
            foreach (var seq in data.sequences)
                if (Is(seq, sequence))
                    return seq;
            return null;
        }

        static bool Is(Wc3EffectData.Sequence seq, string name) =>
            string.Equals(seq.name, name, StringComparison.OrdinalIgnoreCase);
    }
}
