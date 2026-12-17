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

        public float unitScale;
        public float gammaBackground;
        public Sequence[] sequences = Array.Empty<Sequence>();
        /// <summary>Each runs on its own clock and loops.</summary>
        public Sequence[] globalSequences = Array.Empty<Sequence>();
        public Layer[] layers = Array.Empty<Layer>();
        public BillboardNode[] billboards = Array.Empty<BillboardNode>();
        public CameraInfo[] cameras = Array.Empty<CameraInfo>();
        public string[] report = Array.Empty<string>();
    }
}
