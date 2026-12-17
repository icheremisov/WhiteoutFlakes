using UnityEngine;

namespace Wc3Effects
{
    /// <summary>The effect's clock. Data only until the runtime lands (Task 12).</summary>
    public class Wc3EffectPlayer : MonoBehaviour
    {
        [SerializeField] Wc3EffectData data;
        public bool autoStand = true;
        public float timeScale = 1;
    }
}
