using UnityEngine;

namespace Wc3Effects
{
    /// <summary>
    /// One firing of an event object (stage 4, R27, R28): raised by <see cref="Wc3EffectPlayer.EventFired"/> and sent
    /// to the effect's GameObject as <c>OnWc3Event(Wc3EffectEvent)</c>. Only an SPN with a child package does anything
    /// in Unity; splats, ubersplats, footprints and sounds are the game's to draw or play from this signal.
    /// </summary>
    public class Wc3EffectEvent
    {
        /// <summary>The effect that fired it.</summary>
        public Wc3EffectPlayer Player { get; }
        /// <summary>The event object's name, e.g. <c>SPNxEBlood</c>.</summary>
        public string Name { get; }
        /// <summary>SPN, SPL, UBR, FPT or SND.</summary>
        public string Kind { get; }
        /// <summary>The id after the kind, e.g. <c>EBlood</c>: the row of SpawnData, SplatData, UberSplatData or the sound.</summary>
        public string Id { get; }
        /// <summary>The event's node, where a splat or a sound goes; the effect's root when the node was not found.</summary>
        public Transform Node { get; }
        /// <summary>The sequence playing, or null when none.</summary>
        public string Sequence { get; }
        /// <summary>The global sequence the event runs on, or -1 for the sequence's clock.</summary>
        public int Global { get; }
        /// <summary>The model an SPN spawned; null for every other kind, or an SPN without a child package.</summary>
        public Wc3EffectPlayer Spawned { get; }

        public Wc3EffectEvent(Wc3EffectPlayer player, string name, string kind, string id, Transform node,
            string sequence, int global, Wc3EffectPlayer spawned)
        {
            Player = player;
            Name = name;
            Kind = kind;
            Id = id;
            Node = node;
            Sequence = sequence;
            Global = global;
            Spawned = spawned;
        }

        public override string ToString() => $"{Name} ({Kind} {Id})";
    }
}
