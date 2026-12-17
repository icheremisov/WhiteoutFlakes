using System;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

namespace Wc3Effects
{
    /// <summary>
    /// The effect's clock: one sequence on layer 0 of a manually evaluated graph, each global
    /// sequence on a layer above it with its own looping time.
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

        Wc3EffectData.Sequence current;
        float[] globalTimes;
        PlayableGraph graph;
        AnimationLayerMixerPlayable mixer;
        AnimationClipPlayable sequencePlayable;
        AnimationClipPlayable[] globalPlayables;
        bool releasing, released;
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

        /// <summary>Plays Death, if there is one, then destroys the effect.</summary>
        public void Release()
        {
            if (releasing)
                return;
            releasing = true;
            var death = Find("Death");
            if (death == null)
                Finish();
            else
                Begin(death);
        }

        /// <summary>Moves the clock by <paramref name="seconds"/> and poses the effect. <see cref="Update"/> calls it each frame.</summary>
        public void Advance(float seconds)
        {
            if (released || !graph.IsValid())
                return;
            for (var g = 0; g < globalTimes.Length; ++g)
            {
                var length = data.globalSequences[g].length;
                globalTimes[g] = length > 0 ? (globalTimes[g] + seconds) % length : 0;
            }

            if (current == null)
            {
                Evaluate();
                return;
            }
            Time += seconds;
            while (Time > current.length)
            {
                if (releasing)
                {
                    Finish();
                    return;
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
            if (sequencePlayable.IsValid() && current != null)
            {
                // A looping clip wraps its own end frame to 0; the viewer shows the end frame there.
                var length = current.length;
                sequencePlayable.SetTime(current.loop && Time >= length && length > 0 ? length * (1 - 1e-6) : Time);
            }
            for (var g = 0; g < globalPlayables.Length; ++g)
                if (globalPlayables[g].IsValid())
                    globalPlayables[g].SetTime(globalTimes[g]);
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
