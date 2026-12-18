#if UNITY_EDITOR
using System;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    /// <summary>The testbed's fixtures and goldens, for the PlayMode tests.</summary>
    static class RuntimeFixtures
    {
        const string Root = "Assets/EffectFixtures";

        [Serializable]
        public class NodeWorld
        {
            public int seq;
            public float time;
            public string node;
            public float[] t;
            public float[] r;
        }

        [Serializable]
        public class Billboard
        {
            public float[] camEye, camForward, camUp;
            public int seq;
            public float time;
            public string node;
            public float[] r;
            public float[] t;
            /// <summary>The world images of local X, Y and Z, three floats each.</summary>
            public float[] axes;

            public Vector3 Axis(int j) => new Vector3(axes[3 * j], axes[3 * j + 1], axes[3 * j + 2]);

            /// <summary>Below zero for a mirrored frame, which no rotation alone reproduces.</summary>
            public float Handedness => Vector3.Dot(Vector3.Cross(Axis(0), Axis(1)), Axis(2));
        }

        [Serializable]
        public class Fov
        {
            public float aspect, fovDiagonal, rad;
        }

        [Serializable]
        public class Expected
        {
            public NodeWorld[] nodeWorld;
            public Billboard[] billboard;
            public Fov[] fovVertical;
        }

        public static string FxPath(string name) => $"{Root}/{name}/{name}.prefab";

        public static GameObject Prefab(string name)
        {
            var prefab = AssetDatabase.LoadMainAssetAtPath(FxPath(name)) as GameObject;
            Assert.IsNotNull(prefab, $"{name}.prefab has no prefab");
            return prefab;
        }

        public static EffectData Data(string name) =>
            Prefab(name).GetComponent<EffectPlayer>().Data;

        public static Expected ReadExpected(string name) =>
            JsonUtility.FromJson<Expected>(File.ReadAllText($"{Root}/{name}/expected.json"));

        /// <summary>An instance whose clock only moves when the test advances it.</summary>
        public static EffectPlayer Spawn(string name)
        {
            var go = Object.Instantiate(Prefab(name));
            var player = go.GetComponent<EffectPlayer>();
            Assert.IsNotNull(player, $"{name}: no EffectPlayer");
            player.timeScale = 0;
            return player;
        }

        [Serializable] class SourceNode { public string name = ""; }
        [Serializable] class Document { public SourceNode[] nodes = null; }

        public static Transform Find(Transform root, string name)
        {
            var player = root.GetComponent<EffectPlayer>();
            var path = AssetDatabase.GetAssetPath(player.Data).Replace("_Config.asset", ".effect.json");
            var doc = JsonUtility.FromJson<Document>(File.ReadAllText(path));
            return player.NodeAt(Array.FindIndex(doc.nodes, node => node.name == name));
        }

        public static Vector3 V3(float[] a) => new Vector3(a[0], a[1], a[2]);
        public static Quaternion Q(float[] a) => new Quaternion(a[0], a[1], a[2], a[3]);

        /// <summary>Degrees between two directions, in double.</summary>
        public static double AngleDeg(Vector3 a, Vector3 b)
        {
            double cx = (double)a.y * b.z - (double)a.z * b.y;
            double cy = (double)a.z * b.x - (double)a.x * b.z;
            double cz = (double)a.x * b.y - (double)a.y * b.x;
            double dot = (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z;
            return Math.Atan2(Math.Sqrt(cx * cx + cy * cy + cz * cz), dot) * 180 / Math.PI;
        }

        /// <summary>Degrees between two rotations, exact for small angles (<c>Quaternion.Angle</c> rounds below ~0.16°).</summary>
        public static double AngleDeg(Quaternion a, Quaternion b)
        {
            // conj(a) * b, in double.
            double aw = a.w, ax = -a.x, ay = -a.y, az = -a.z;
            double w = aw * b.w - ax * b.x - ay * b.y - az * b.z;
            double x = aw * b.x + ax * b.w + ay * b.z - az * b.y;
            double y = aw * b.y - ax * b.z + ay * b.w + az * b.x;
            double z = aw * b.z + ax * b.y - ay * b.x + az * b.w;
            return 2 * Math.Atan2(Math.Sqrt(x * x + y * y + z * z), Math.Abs(w)) * 180 / Math.PI;
        }
    }
}
#endif
