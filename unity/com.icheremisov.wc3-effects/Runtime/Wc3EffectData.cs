using System;
using UnityEngine;

namespace Wc3Effects
{
    /// <summary>What a <c>.wc3fx</c> import knows about its effect, for <see cref="Wc3EffectPlayer"/>.</summary>
    public class Wc3EffectData : ScriptableObject
    {
        [Serializable]
        public class Sequence
        {
            public string name;
            /// <summary>Seconds.</summary>
            public float length;
            public bool loop;
            public float rarity;
            public float moveSpeed;
            public AnimationClip clip;
        }

        [Serializable]
        public class Layer
        {
            /// <summary>The layer's Renderer, as a transform path from the prefab root.</summary>
            public string rendererPath;
            public Material material;
            /// <summary>The blended variant a fading Opaque/AlphaKey layer switches to; null when not promotable.</summary>
            public Material promoted;
        }

        [Serializable]
        public class BillboardNode
        {
            public string path;
            public Wc3BillboardMode mode;
            public bool cameraAnchored;
        }

        [Serializable]
        public class CameraInfo
        {
            public string name;
            public Vector3 position;
            public Vector3 target;
            /// <summary>Radians.</summary>
            public float fovDiagonal;
            public bool hasFovVertical;
            /// <summary>Radians; only when <see cref="hasFovVertical"/>.</summary>
            public float fovVertical;
            public float near;
            public float far;

            /// <summary>Radians at <paramref name="aspect"/> (width / height); <c>Camera.fieldOfView</c> takes it in degrees.</summary>
            public float VerticalFov(float aspect) => hasFovVertical ? fovVertical : VerticalFov(fovDiagonal, aspect);

            /// <summary>The viewer's <c>Camera::VerticalFovAt</c> for a diagonal field of view: it narrows as the view widens.</summary>
            public static float VerticalFov(float fovDiagonal, float aspect) =>
                2 * Mathf.Atan(Mathf.Tan(0.5f * fovDiagonal / Mathf.Sqrt(aspect * aspect + 1)));
        }

        /// <summary>Live parameters of a PE2 emitter during one sequence; a curve with no keys was not exported.</summary>
        [Serializable]
        public class EmitterParams
        {
            public AnimationCurve rate = new(), speed = new(), variation = new(), latitude = new(),
                gravity = new(), width = new(), length = new(), visible = new();
        }

        [Serializable]
        public class Emitter
        {
            public string name;
            /// <summary>The emitter's GameObject, as a transform path from the prefab root.</summary>
            public string path;
            /// <summary>The VFX template; the emitter has no VisualEffect when it was not found.</summary>
            public string template;
            public string blend;
            public bool modelSpace, squirt, headOn, tailOn, xyQuad, sort, lineEmitter;
            public int rows, cols, priorityPlane, tier;
            public float lifeSpan, tailLength, longitude, midTime;
            public Vector4 color0, color1, color2;
            public Vector3 size, headLife, headDecay, tailLife, tailDecay;
            /// <summary>One per <see cref="Wc3EffectData.sequences"/> entry.</summary>
            public EmitterParams[] sequences = Array.Empty<EmitterParams>();
            /// <summary>One per <see cref="Wc3EffectData.globalSequences"/> entry, same index.</summary>
            public EmitterParams[] globalSequences = Array.Empty<EmitterParams>();
        }

        /// <summary>Live parameters of a ribbon during one sequence; a curve with no keys was not exported.</summary>
        [Serializable]
        public class RibbonParams
        {
            /// <summary>Unity metres.</summary>
            public AnimationCurve above = new(), below = new();
            public AnimationCurve alpha = new(), colorR = new(), colorG = new(), colorB = new(), slot = new(), visible = new();
        }

        [Serializable]
        public class Ribbon
        {
            public string name;
            /// <summary>The ribbon's GameObject, as a transform path from the prefab root.</summary>
            public string path;
            /// <summary>The VFX template; the ribbon has no VisualEffect when it was not found.</summary>
            public string template;
            /// <summary>The blend of its material, as the exporter names it: Opaque, AlphaKey, Blend, Add, Modulate, Modulate2X.</summary>
            public string mode;
            public int shaderMode, rows, cols, priorityPlane, tier;
            /// <summary>Edges a second.</summary>
            public float rate;
            /// <summary>The simulated life span: the model's, at least 0.25 s.</summary>
            public float lifeSpan;
            /// <summary>Unity metres a second squared, positive falling.</summary>
            public float gravity;
            /// <summary>One per <see cref="Wc3EffectData.sequences"/> entry.</summary>
            public RibbonParams[] sequences = Array.Empty<RibbonParams>();
            /// <summary>One per <see cref="Wc3EffectData.globalSequences"/> entry, same index.</summary>
            public RibbonParams[] globalSequences = Array.Empty<RibbonParams>();
        }

        /// <summary>Live parameters of a PE1 spawner during one sequence; a curve with no keys was not exported.</summary>
        [Serializable]
        public class Pe1Params
        {
            /// <summary>Speed in Unity metres a second, gravity in Unity metres a second squared (positive falling),
            /// latitude and longitude in radians, the life span in seconds (below 0: the static one).</summary>
            public AnimationCurve rate = new(), speed = new(), latitude = new(), longitude = new(),
                gravity = new(), lifeSpan = new(), visible = new();
        }

        /// <summary>A PE1 emitter: its particles are whole models, the <see cref="child"/> package's prefab (R22).</summary>
        [Serializable]
        public class Pe1
        {
            public string name;
            /// <summary>The spawner's GameObject, as a transform path from the prefab root; empty when it spawns no model.</summary>
            public string path;
            /// <summary>The spawn model as the MDX names it.</summary>
            public string model;
            /// <summary>The child package's prefab; null when it was not exported or not found (the particles still run).</summary>
            public GameObject child;
            /// <summary>The static life span, seconds.</summary>
            public float lifeSpan;
            /// <summary>One per <see cref="Wc3EffectData.sequences"/> entry.</summary>
            public Pe1Params[] sequences = Array.Empty<Pe1Params>();
            /// <summary>One per <see cref="Wc3EffectData.globalSequences"/> entry, same index.</summary>
            public Pe1Params[] globalSequences = Array.Empty<Pe1Params>();
        }

        /// <summary>The key times of an event on one clip, whole ms from the clip's start, sorted.</summary>
        [Serializable]
        public class EventKeys
        {
            public int[] ms = Array.Empty<int>();
        }

        /// <summary>An event object (R27, R28): a signal of the player at its keys; an SPN with a child also spawns it.</summary>
        [Serializable]
        public class Event
        {
            public string name;
            /// <summary>SPN, SPL, UBR, FPT, SND; "unknown" never fires.</summary>
            public string kind;
            /// <summary>The id after the kind, e.g. <c>EBlood</c> of <c>SPNxEBlood</c>.</summary>
            public string id;
            /// <summary>The event's node, as a transform path from the prefab root; empty when it was not found.</summary>
            public string path;
            /// <summary>The global sequence it runs on, or -1 for the clip's clock.</summary>
            public int global = -1;
            /// <summary>One per <see cref="Wc3EffectData.sequences"/> entry; unused on a global sequence.</summary>
            public EventKeys[] sequences = Array.Empty<EventKeys>();
            /// <summary>Whole ms into <see cref="global"/>.</summary>
            public int[] globalKeys = Array.Empty<int>();
            /// <summary>An SPN's model as SpawnData.slk names it; empty for other kinds.</summary>
            public string model;
            /// <summary>An SPN's child package prefab; null when none.</summary>
            public GameObject child;
        }

        public float unitScale;
        public float gammaBackground;
        public Sequence[] sequences = Array.Empty<Sequence>();
        /// <summary>Each runs on its own clock and loops.</summary>
        public Sequence[] globalSequences = Array.Empty<Sequence>();
        public Emitter[] emitters = Array.Empty<Emitter>();
        public Ribbon[] ribbons = Array.Empty<Ribbon>();
        public Pe1[] pe1 = Array.Empty<Pe1>();
        public Event[] events = Array.Empty<Event>();
        public Layer[] layers = Array.Empty<Layer>();
        public BillboardNode[] billboards = Array.Empty<BillboardNode>();
        public CameraInfo[] cameras = Array.Empty<CameraInfo>();
        public string[] report = Array.Empty<string>();
    }
}
