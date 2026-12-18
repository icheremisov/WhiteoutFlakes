using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;
using UnityEngine.VFX;

namespace EffectKit
{
    /// <summary>
    /// The effect's clock: one sequence on layer 0 of a manually evaluated graph, each global
    /// sequence on a layer above it with its own looping time. Steps its sprite emitters, ribbons and model spawners on
    /// the same clock, fires its events (R27) and drives the models its model particles and SPN events spawned.
    /// </summary>
    public class EffectPlayer : MonoBehaviour
    {
        // A fading Opaque/AlphaKey layer switches to its blended variant below this alpha.
        const float PromoteBelow = 0.99f;

        [SerializeField] EffectData data;
        [SerializeField, HideInInspector] Transform[] nodes = Array.Empty<Transform>();
        [SerializeField, HideInInspector] Renderer[] layerRenderers = Array.Empty<Renderer>();

        /// <summary>Direct instance reference in the same order as the exported animation targets.</summary>
        public Transform NodeAt(int index) => index >= 0 && index < nodes.Length ? nodes[index] : null;

        [SerializeField] VisualEffect tailBatch;
        internal VisualEffect TailBatch => tailBatch;
        public bool autoStand = true;
        [Tooltip("Restart the sequence and global clocks when a pooled effect is activated again.")]
        public bool restartOnEnable;
        public float timeScale = 1;
        [Tooltip("The seed of the model particle streams; 0 is the export's reference. Spawned models take their owner's.")]
        public int seed;

        /// <summary>Raised once, when <see cref="Release"/> destroys the effect.</summary>
        public event Action<EffectPlayer> Released;

        /// <summary>
        /// Raised for each key an event object crosses (an SND once a step however many); the GameObject also gets
        /// <c>OnEffectEvent(EffectEvent)</c>. Events of an unknown kind never fire.
        /// </summary>
        public event Action<EffectEvent> EventFired;

        public EffectData Data => data;
        /// <summary>Seconds into <see cref="Current"/>.</summary>
        public float Time { get; private set; }
        /// <summary>The playing sequence's name; null before the first.</summary>
        public string Current => current?.name;
        /// <summary>The playing sequence's index in <see cref="EffectData.sequences"/>; -1 before the first.</summary>
        public int SequenceIndex { get; private set; } = -1;
        /// <summary>False once a release has stopped the emitters: after Death, or at once without one.</summary>
        public bool Emitting => !draining;

        /// <summary>0 for an effect of its own; its owner's plus one for a model a model particle or an SPN spawned.</summary>
        public int Depth { get; private set; }
        /// <summary>The effect at the top of the tree of spawned models; this one for an effect of its own.</summary>
        public EffectPlayer Root => (object)root != null ? root : this;
        /// <summary>A spawned model: its owner moves its clock, its own Update does not.</summary>
        public bool Driven { get; private set; }
        /// <summary>The models alive in this tree, at most <see cref="ModelSpawner.MaxInstances"/>.</summary>
        public int ModelInstances => Root.modelInstances;
        /// <summary>The models its SPN events spawned and that have not expired.</summary>
        public IReadOnlyList<EffectPlayer> SpawnedModels => spawned.Where(s => s.model != null).Select(s => s.model).ToList();
        /// <summary>Its model spawners, one per model emitter that spawns a model.</summary>
        public ModelSpawner[] Spawners
        {
            get
            {
                EnsureGraph();
                return spawners;
            }
        }

        /// <summary>Seconds into global sequence <paramref name="g"/>.</summary>
        public float GlobalTime(int g) => globalTimes != null && g >= 0 && g < globalTimes.Length ? globalTimes[g] : 0;

        EffectData.Sequence current;
        float[] globalTimes;
        PlayableGraph graph;
        AnimationLayerMixerPlayable mixer;
        AnimationClipPlayable sequencePlayable;
        AnimationClipPlayable[] globalPlayables;
        bool releasing, released;
        // After a release the emitters stop and the effect waits for their particles to die, at most drainLimit seconds.
        bool draining;
        float drained, drainLimit;
        EmitterBinder[] binders;
        SpriteBatch[] batches;
        RibbonSource[] ribbons;
        ModelSpawner[] spawners;
        Renderer[] promotable;
        MaterialPropertyBlock block;

        EffectPlayer root;
        internal int modelInstances;
        // The events' cursors in whole ms (R27): -1 after a sequence change, seeded to the window's start less one.
        int[] eventCursors;
        Transform[] eventNodes;
        int eventSequence = int.MinValue;
        bool restartEvents;

        struct Spawn
        {
            public EffectPlayer model;
            public float age, life;
        }

        // SPN models: posed once where the event's node was, on this clock, gone after their first sequence (R28).
        readonly List<Spawn> spawned = new();

        void OnEnable()
        {
            if (!restartOnEnable || Driven || releasing || released || current == null || !graph.IsValid())
                return;
            Array.Clear(globalTimes, 0, globalTimes.Length);
            Rewind();
        }

        void Start()
        {
            if (current != null || data == null || Driven)
                return;
            EnsureGraph();
            var first = Find("Birth") ?? Find("Stand") ?? (data.sequences.Length > 0 ? data.sequences[0] : null);
            if (first != null)
                Begin(first);
        }

        void Update()
        {
            if (!Driven)
                Advance(UnityEngine.Time.deltaTime * timeScale);
        }

        // Before EffectBillboard (order 1000), after the animation of the frame.
        void LateUpdate()
        {
            if (!released)
                Promote();
        }

        void OnDestroy()
        {
            ReleaseSpawned();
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

        /// <summary>Starts sequence <paramref name="index"/> of <see cref="EffectData.sequences"/> from its first frame. Ignored while releasing.</summary>
        public void PlayIndex(int index)
        {
            if (releasing)
                return;
            if (data == null || index < 0 || index >= data.sequences.Length)
            {
                Debug.LogWarning($"{name}: no sequence {index}", this);
                return;
            }
            Begin(data.sequences[index]);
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
            StepSpawned(seconds);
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
                FireEvents();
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
                EffectData.Sequence stand;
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
            FireEvents();
            StepEmitters(seconds);
        }

        void StepEmitters(float seconds)
        {
            if (seconds <= 0)
                return;
            // A drained effect goes on the step after its last particle died, so the particles are gone first.
            if (draining && ((binders.All(b => b == null || b.Spent) && ribbons.All(r => r == null || r.Spent) &&
                              spawners.All(m => m == null || m.Spent))
                             || drained >= drainLimit))
            {
                Finish();
                return;
            }
            foreach (var binder in binders)
                if (binder != null)
                    binder.Step(seconds);
            foreach (var batch in batches)
                if (batch != null && batch.isActiveAndEnabled)
                    batch.Step(seconds);
            // Compatibility for prefabs built by the original three-input graph.
            // All sources must have supplied this frame's pose and rate before the shared simulation runs.
            if (tailBatch != null && tailBatch.isActiveAndEnabled)
                tailBatch.Simulate(Mathf.Min(seconds, EmitterBinder.MaxStep), 1);
            foreach (var ribbon in ribbons)
                if (ribbon != null)
                    ribbon.Step(seconds);
            foreach (var spawner in spawners)
                if (spawner != null)
                    spawner.Step(seconds);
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
            foreach (var spawner in spawners)
                if (spawner != null)
                    drainLimit = Mathf.Max(drainLimit, spawner.LongestLife);
            drainLimit += 0.5f;
            if (binders.Length == 0 && ribbons.Length == 0 && spawners.Length == 0)
                Finish();
        }

        void Begin(EffectData.Sequence seq)
        {
            SetSequence(seq);
            Rewind();
        }

        void Rewind()
        {
            Time = 0;
            // A restart is a change of sequence to the events, even of the one playing.
            restartEvents = true;
            Evaluate();
        }

        void SetSequence(EffectData.Sequence seq)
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
            binders = GetComponentsInChildren<EmitterBinder>(true);
            batches = GetComponentsInChildren<SpriteBatch>(true);
            ribbons = GetComponentsInChildren<RibbonSource>(true);
            spawners = GetComponentsInChildren<ModelSpawner>(true);
            graph = PlayableGraph.Create(name + ".EffectPlayer");
            graph.SetTimeUpdateMode(DirectorUpdateMode.Manual);
            if (!TryGetComponent(out Animator animator))
                animator = gameObject.AddComponent<Animator>();
            animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;

            var globals = data != null ? data.globalSequences : Array.Empty<EffectData.Sequence>();
            mixer = AnimationLayerMixerPlayable.Create(graph, 1 + globals.Length);
            AnimationPlayableOutput.Create(graph, "Effect", animator).SetSourcePlayable(mixer);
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
                var time = EmitterBinder.Ms(Time);
                sequencePlayable.SetTime(current.loop && time >= length && length > 0 ? length * (1 - 1e-6) : time);
            }
            for (var g = 0; g < globalPlayables.Length; ++g)
                if (globalPlayables[g].IsValid())
                {
                    var time = EmitterBinder.Ms(globalTimes[g]);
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
                DestroyTree();
            }
        }

        /// <summary>
        /// Makes this a model that <paramref name="owner"/> spawned: one deeper in its tree, on its clock and seed,
        /// playing its first sequence without going on to Stand (R24, R28).
        /// </summary>
        internal void AttachTo(EffectPlayer owner)
        {
            root = owner.Root;
            Depth = owner.Depth + 1;
            seed = owner.seed;
            Driven = true;
            autoStand = false;
            timeScale = owner.timeScale;
            EnsureGraph();
            if (data != null && data.sequences.Length > 0)
                Begin(data.sequences[0]);
        }

        /// <summary>Destroys this effect with every model it spawned, as the viewer's DestroyActor takes its children.</summary>
        internal void DestroyTree()
        {
            ReleaseSpawned();
            released = true;
            DestroyInstance(gameObject);
        }

        void ReleaseSpawned()
        {
            foreach (var spawner in GetComponentsInChildren<ModelSpawner>(true))
                spawner.ReleaseModels();
            foreach (var s in spawned)
                if (s.model != null)
                    s.model.DestroyTree();
            spawned.Clear();
        }

        /// <summary><c>Destroy</c> in play mode, <c>DestroyImmediate</c> in the editor's, where tests step effects by hand.</summary>
        internal static void DestroyInstance(UnityEngine.Object o)
        {
            if (Application.isPlaying)
                Destroy(o);
            else
                DestroyImmediate(o);
        }

        // The SPN models move on with this clock, and go once their first sequence has played (SpnSpawner::Tick).
        void StepSpawned(float seconds)
        {
            for (var i = spawned.Count - 1; i >= 0; --i)
            {
                var s = spawned[i];
                if (s.model == null)
                {
                    spawned.RemoveAt(i);
                    continue;
                }
                s.age += seconds;
                if (s.age >= s.life)
                {
                    s.model.DestroyTree();
                    spawned.RemoveAt(i);
                    continue;
                }
                s.model.Advance(seconds);
                spawned[i] = s;
            }
        }

        // The renderer's CrossedKeyCount over EventEmitterPool::Tick's windows: a key fires when the cursor passes it,
        // prev < key <= now; a cursor that went back is a loop, its tail then its head.
        void FireEvents()
        {
            if (data == null || data.events.Length == 0)
                return;
            if (eventCursors == null || eventCursors.Length != data.events.Length)
            {
                eventCursors = new int[data.events.Length];
                eventNodes = new Transform[data.events.Length];
                for (var i = 0; i < eventNodes.Length; ++i)
                {
                    var ev = data.events[i];
                    eventNodes[i] = NodeAt(ev.nodeIndex);
                    // Prefabs built before direct bindings stored a full relative path.
                    if (nodes.Length == 0 && !string.IsNullOrEmpty(ev.binding))
                        eventNodes[i] = transform.Find(ev.binding);
                }
                eventSequence = int.MinValue;
            }
            var sequence = current != null ? SequenceIndex : -1;
            if (sequence != eventSequence || restartEvents)
            {
                for (var i = 0; i < eventCursors.Length; ++i)
                    eventCursors[i] = -1;
                eventSequence = sequence;
                restartEvents = false;
            }
            for (var i = 0; i < data.events.Length; ++i)
            {
                var ev = data.events[i];
                if (ev.Type == EffectEventType.Disabled)
                    continue;
                int[] keys;
                int frame, lo, hi;
                if (ev.global >= 0)
                {
                    if (ev.global >= globalTimes.Length)
                        continue;
                    var dur = WholeMs(data.globalSequences[ev.global].length);
                    if (dur <= 0)
                        continue;
                    keys = ev.globalKeys;
                    frame = WholeMs(globalTimes[ev.global]) % dur;
                    lo = 0;
                    hi = dur - 1;
                }
                else
                {
                    if (current == null || sequence < 0 || sequence >= ev.sequences.Length)
                        continue;
                    keys = ev.sequences[sequence].ms;
                    lo = 0;
                    hi = WholeMs(current.length);
                    // The viewer's clip frame is elapsed % length on a loop: the loop's end is its start.
                    frame = WholeMs(Time);
                    if (current.loop && hi > 0)
                        frame %= hi;
                }
                if (keys == null || keys.Length == 0)
                    continue;
                if (eventCursors[i] < 0)
                    eventCursors[i] = lo - 1;
                var count = CrossedKeyCount(keys, eventCursors[i], frame, lo, hi);
                eventCursors[i] = frame;
                if (count <= 0)
                    continue;
                // The viewer plays a sound once a tick, however many keys it crossed.
                if (ev.Type == EffectEventType.Sound)
                    count = 1;
                var node = eventNodes[i] != null ? eventNodes[i] : transform;
                for (var k = 0; k < count && !released; ++k)
                {
                    EffectPlayer model = null;
                    if (ev.child != null && ev.Type == EffectEventType.Spawn)
                        model = SpawnModel(ev.child, node);
                    var fired = new EffectEvent(this, ev.name, ev.kind, ev.id, node, Current, ev.global, model, i);
                    EventFired?.Invoke(fired);
                    if (gameObject.activeInHierarchy)
                        SendMessage("OnEffectEvent", fired, SendMessageOptions.DontRequireReceiver);
                }
            }
        }

        // At the node's world position and rotation, scale 1, its first sequence; the viewer's SpnSpawner keeps it
        // for that sequence's length, 1 s when it has none, and takes it with its owner.
        EffectPlayer SpawnModel(GameObject prefab, Transform node)
        {
            var go = Instantiate(prefab, node.position, node.rotation);
            go.name = prefab.name;
            go.transform.localScale = Vector3.one;
            if (!go.TryGetComponent(out EffectPlayer model))
            {
                DestroyInstance(go);
                return null;
            }
            model.AttachTo(this);
            var first = model.data != null && model.data.sequences.Length > 0 ? model.data.sequences[0] : null;
            spawned.Add(new Spawn { model = model, life = first != null && first.length > 0 ? first.length : 1 });
            return model;
        }

        /// <summary>How many of <paramref name="keys"/> the cursor crossed from <paramref name="prev"/> to <paramref name="now"/>, in the window [lo, hi].</summary>
        public static int CrossedKeyCount(int[] keys, int prev, int now, int lo, int hi)
        {
            if (now >= prev)
                return KeysInHalfOpen(keys, prev, now, lo, hi);
            return KeysInHalfOpen(keys, prev, hi, lo, hi) + KeysInHalfOpen(keys, lo - 1, now, lo, hi);
        }

        static int KeysInHalfOpen(int[] keys, int from, int to, int lo, int hi)
        {
            if (keys == null || keys.Length == 0 || from >= to)
                return 0;
            var a = Math.Max(from, lo - 1);
            var b = Math.Min(to, hi);
            if (a >= b)
                return 0;
            var n = 0;
            foreach (var t in keys)
                if (t > a && t <= b)
                    ++n;
            return n;
        }

        /// <summary>Seconds to whole ms as the viewer rounds them (lround: halves away from zero).</summary>
        public static int WholeMs(float seconds) => (int)Math.Floor((double)seconds * 1000 + 0.5);

        // Swaps each promotable layer to its blended variant while its alpha is below opaque.
        void Promote()
        {
            if (data == null)
                return;
            promotable ??= ResolvePromotable();
            for (var j = 0; j < promotable.Length; ++j)
            {
                var renderer = promotable[j];
                if (renderer == null)
                    continue;
                var layer = data.layers[j];
                block ??= new MaterialPropertyBlock();
                renderer.GetPropertyBlock(block);
                var alpha = Read(layer.material, LayerKeys.GeosetAlpha) * Read(layer.material, LayerKeys.LayerAlpha);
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
                var layer = data.layers[j];
                if (layer.material == null || layer.promoted == null)
                    continue;
                if (j < layerRenderers.Length)
                    result[j] = layerRenderers[j];
                else if (!string.IsNullOrEmpty(layer.binding))
                    result[j] = transform.Find(layer.binding)?.GetComponent<Renderer>();
            }
            return result;
        }

        EffectData.Sequence Find(string sequence)
        {
            if (data == null)
                return null;
            foreach (var seq in data.sequences)
                if (Is(seq, sequence))
                    return seq;
            return null;
        }

        static bool Is(EffectData.Sequence seq, string name) =>
            string.Equals(seq.name, name, StringComparison.OrdinalIgnoreCase);
    }
}
