using UnityEngine;

namespace EffectKit
{
    /// <summary>
    /// One firing of an event object (stage 4, R27, R28): raised by <see cref="EffectPlayer.EventFired"/> and sent
    /// to the effect's GameObject as <c>OnEffectEvent(EffectEvent)</c>. Only an SPN with a child package does anything
    /// in Unity; splats, ubersplats, footprints and sounds are the game's to draw or play from this signal.
    /// </summary>
    public class EffectEvent
    {
        /// <summary>The effect that fired it.</summary>
        public EffectPlayer Player { get; }
        /// <summary>Slot in the player's EffectData.events, independent of the editable name.</summary>
        public int Index { get; }
        /// <summary>Editable event name, e.g. <c>Sound_01</c> or <c>LevelUp</c>.</summary>
        public string Name { get; }
        public EffectEventType Type => ParseType(Kind);

        // Keep the original kind codes readable for existing serialized assets and consumers.
        public static EffectEventType ParseType(string kind) => kind switch
        {
            "Signal" => EffectEventType.Signal,
            "SND" => EffectEventType.Sound,
            "SPN" => EffectEventType.Spawn,
            "SPL" => EffectEventType.Decal,
            "UBR" => EffectEventType.LargeDecal,
            "FPT" => EffectEventType.Footprint,
            _ => EffectEventType.Disabled
        };

        /// <summary>Source code retained for compatibility. Prefer Type in game code.</summary>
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
        public EffectPlayer Spawned { get; }

        public EffectEvent(EffectPlayer player, string name, string kind, string id, Transform node,
            string sequence, int global, EffectPlayer spawned, int index = -1)
        {
            Index = index;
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
