using UnityEngine;

namespace Wc3Effects
{
    /// <summary>A node's billboard flags, as the <c>.wc3fx</c> names them; full wins over a locked axis.</summary>
    public enum Wc3BillboardMode
    {
        None,
        Full,
        LockX,
        LockY,
        LockZ,
    }

    /// <summary>
    /// Turns a billboarded node to the camera the way the viewer's <c>BillboardStack</c>
    /// (<c>src/io/mdx_animation.cpp</c>) does, in Unity space: Warcraft III's X/Y/Z axes are
    /// Unity's forward / −right / up. Runs after the animation and the player's LateUpdate.
    /// </summary>
    [DefaultExecutionOrder(1000)]
    public class Wc3Billboard : MonoBehaviour
    {
        // kBbThreshold of the viewer.
        const float Threshold = 0.001f;

        public Wc3BillboardMode mode;
        public bool cameraAnchored;
        /// <summary>Null means <c>Camera.main</c>.</summary>
        public Camera target;

        // The node's own rotation: what the animation last wrote, not the billboard.
        Quaternion ownLocal = Quaternion.identity;
        Quaternion written;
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

        Wc3Billboard Parent() => transform.parent != null ? transform.parent.GetComponentInParent<Wc3Billboard>() : null;

        void Face()
        {
            var cam = target != null ? target : Camera.main;
            if (cam == null)
                return;

            // A local rotation other than the one written here is a fresh pose from the animation.
            var local = transform.localRotation;
            if (!wrote || !SameBits(local, written))
                ownLocal = local;

            var parent = transform.parent;
            var parentRotation = parent != null ? parent.rotation : Quaternion.identity;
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
            var pre = parentRotation * ownLocal;

            Quaternion rotation;
            switch (mode)
            {
                case Wc3BillboardMode.Full:
                {
                    var right = OrElse(Vector3.Cross(up, t), Vector3.right);
                    rotation = Quaternion.LookRotation(t, Vector3.Cross(t, right)) * ownLocal;
                    break;
                }
                case Wc3BillboardMode.LockX:
                {
                    // The viewer's basis is mirrored here (X x Y = -Z); only its rotation is kept.
                    var f = OrElse(pre * Vector3.forward, Vector3.forward);
                    rotation = Quaternion.LookRotation(f, OrElse(Vector3.Cross(f, t), Vector3.up));
                    break;
                }
                case Wc3BillboardMode.LockY:
                {
                    var y = OrElse(-(pre * Vector3.right), Vector3.left);
                    var u = OrElse(Vector3.Cross(y, t), Vector3.up);
                    rotation = Quaternion.LookRotation(Vector3.Cross(u, y), u);
                    break;
                }
                case Wc3BillboardMode.LockZ:
                {
                    var right = OrElse(Vector3.Cross(up, t), Vector3.right);
                    rotation = Quaternion.LookRotation(Vector3.Cross(right, up), up);
                    break;
                }
                default:
                    if (!cameraAnchored)
                        return;
                    // Anchored alone: the position tracks, the rotation is the model's.
                    var player = GetComponentInParent<Wc3EffectPlayer>();
                    rotation = player != null ? player.transform.rotation : transform.root.rotation;
                    break;
            }
            transform.rotation = rotation;
            written = transform.localRotation;
            wrote = true;
        }

        static Vector3 OrElse(Vector3 v, Vector3 fallback) => v.magnitude < Threshold ? fallback : v.normalized;

        static bool SameBits(Quaternion a, Quaternion b) =>
            a.x.Equals(b.x) && a.y.Equals(b.y) && a.z.Equals(b.z) && a.w.Equals(b.w);
    }
}
