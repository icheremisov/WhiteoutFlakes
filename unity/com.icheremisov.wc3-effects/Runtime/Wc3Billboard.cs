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

    /// <summary>Turns a billboarded node to the camera. Data only until the runtime lands (Task 12).</summary>
    public class Wc3Billboard : MonoBehaviour
    {
        public Wc3BillboardMode mode;
        public bool cameraAnchored;
        /// <summary>Null means <c>Camera.main</c>.</summary>
        public Camera target;
    }
}
