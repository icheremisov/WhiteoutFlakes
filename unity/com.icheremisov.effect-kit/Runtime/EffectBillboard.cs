using UnityEngine;

namespace EffectKit
{
    /// <summary>A node's billboard flags, as the <c>.effect.json</c> names them; full wins over a locked axis.</summary>
    public enum EffectBillboardMode
    {
        None,
        Full,
        LockX,
        LockY,
        LockZ,
    }

    /// <summary>
    /// Turns a billboarded node to the camera the way the viewer's <c>BillboardStack</c>
    /// (<c>src/io/mdx_animation.cpp</c>) does, in Unity space: the source renderer's X/Y/Z axes are
    /// Unity's forward / −right / up. Runs after the animation and the player's LateUpdate.
    /// </summary>
    [DefaultExecutionOrder(1000)]
    public class EffectBillboard : MonoBehaviour
    {
        // kBbThreshold of the viewer.
        const float Threshold = 0.001f;

        public EffectBillboardMode mode;
        public bool cameraAnchored;
        /// <summary>Null means <c>Camera.main</c>.</summary>
        public Camera target;

        // The node's own rotation and scale: what the animation last wrote, not the billboard.
        Quaternion ownLocal = Quaternion.identity;
        Vector3 ownScale = Vector3.one;
        Quaternion written;
        Vector3 writtenScale;
        bool wrote;
        int appliedFrame = -1;

        void LateUpdate() => ApplyOnce();

        void ApplyOnce()
        {
            if (appliedFrame == UnityEngine.Time.frameCount)
                return;
            appliedFrame = UnityEngine.Time.frameCount;
            Parent()?.ApplyOnce();
            Face();
        }

        /// <summary>Faces this node, and its billboarded ancestors first, to the camera now.</summary>
        public void Apply()
        {
            Parent()?.Apply();
            Face();
        }

        EffectBillboard Parent() => transform.parent != null ? transform.parent.GetComponentInParent<EffectBillboard>() : null;

        void Face()
        {
            var cam = target != null ? target : Camera.main;
            if (cam == null)
                return;

            // A local pose other than the one written here is fresh from the animation.
            var local = transform.localRotation;
            if (!wrote || !SameBits(local, written))
                ownLocal = local;
            var scale = transform.localScale;
            if (!wrote || !SameBits(scale, writtenScale))
                ownScale = scale;

            var parent = transform.parent;
            var eye = cam.transform.position;

            if (cameraAnchored)
            {
                // Slides along the parent→camera ray, keeping the rest distance from the parent.
                var parentPos = parent != null ? parent.position : Vector3.zero;
                var toCam = eye - parentPos;
                if (toCam.magnitude > Threshold)
                    transform.position = parentPos + toCam.normalized * (transform.position - parentPos).magnitude;
            }

            var forward = cam.transform.forward;
            if (forward.magnitude <= Threshold)
                return;
            var t = -forward.normalized;
            var up = Vector3.up;

            // The world images of local X, Y and Z, left-handed where the viewer's basis is.
            Vector3 x, y, z;
            switch (mode)
            {
                case EffectBillboardMode.Full:
                {
                    var right = OrElse(Vector3.Cross(up, t), Vector3.right);
                    var basis = Quaternion.LookRotation(t, Vector3.Cross(t, right)) * ownLocal;
                    (x, y, z) = (basis * Vector3.right, basis * Vector3.up, basis * Vector3.forward);
                    break;
                }
                case EffectBillboardMode.LockX:
                {
                    // Z = toCam x X, Y = X x Z: Y turns toward the camera and the frame is mirrored.
                    z = OrElse(Own(Vector3.forward), Vector3.forward);
                    y = OrElse(Vector3.Cross(z, t), Vector3.up);
                    x = Vector3.Cross(z, y);
                    break;
                }
                case EffectBillboardMode.LockY:
                {
                    var wy = OrElse(-Own(Vector3.right), Vector3.left);
                    y = OrElse(Vector3.Cross(wy, t), Vector3.up);
                    (x, z) = (-wy, Vector3.Cross(y, wy));
                    break;
                }
                case EffectBillboardMode.LockZ:
                {
                    x = OrElse(Vector3.Cross(up, t), Vector3.right);
                    (y, z) = (up, Vector3.Cross(x, up));
                    break;
                }
                default:
                {
                    if (!cameraAnchored)
                        return;
                    // Anchored alone: the position tracks, the rotation is the model's.
                    var player = GetComponentInParent<EffectPlayer>();
                    var root = player != null ? player.transform : transform.root;
                    (x, y, z) = (root.right, root.up, root.forward);
                    break;
                }
            }
            Orient(x, y, z);
        }

        // The node's own axis before facing: its parent's frame, mirror and all, turned by its own rotation.
        Vector3 Own(Vector3 axis)
        {
            var parent = transform.parent;
            return parent != null ? parent.TransformVector(ownLocal * axis) : ownLocal * axis;
        }

        // Writes a world frame as a local rotation, and a mirror as a negative X scale; the viewer keeps
        // only the lengths of the node's axes, so the scale's signs are its own.
        void Orient(Vector3 x, Vector3 y, Vector3 z)
        {
            var parent = transform.parent;
            if (parent != null)
                (x, y, z) = (parent.InverseTransformVector(x), parent.InverseTransformVector(y),
                    parent.InverseTransformVector(z));
            var mirrored = Vector3.Dot(Vector3.Cross(x, y), z) < 0;
            transform.localRotation = Quaternion.LookRotation(z, y);
            var s = new Vector3(Mathf.Abs(ownScale.x), Mathf.Abs(ownScale.y), Mathf.Abs(ownScale.z));
            transform.localScale = mirrored ? new Vector3(-s.x, s.y, s.z) : s;
            written = transform.localRotation;
            writtenScale = transform.localScale;
            wrote = true;
        }

        static Vector3 OrElse(Vector3 v, Vector3 fallback) => v.magnitude < Threshold ? fallback : v.normalized;

        static bool SameBits(Quaternion a, Quaternion b) =>
            a.x.Equals(b.x) && a.y.Equals(b.y) && a.z.Equals(b.z) && a.w.Equals(b.w);

        static bool SameBits(Vector3 a, Vector3 b) => a.x.Equals(b.x) && a.y.Equals(b.y) && a.z.Equals(b.z);
    }
}
