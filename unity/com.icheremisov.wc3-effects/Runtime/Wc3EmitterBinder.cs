using UnityEngine;
using UnityEngine.VFX;

namespace Wc3Effects
{
    /// <summary>
    /// Feeds one PE2 emitter's <see cref="VisualEffect"/> its live parameters. The importer fills in
    /// <see cref="data"/> and <see cref="index"/>; the per-frame stepping is added on top of this.
    /// </summary>
    [DisallowMultipleComponent]
    public class Wc3EmitterBinder : MonoBehaviour
    {
        [SerializeField] Wc3EffectData data;
        [SerializeField] int index;

        public Wc3EffectData Data => data;
        public int Index => index;
        public Wc3EffectData.Emitter Emitter => data != null && index >= 0 && index < data.emitters.Length
            ? data.emitters[index]
            : null;
        public VisualEffect Effect { get; private set; }

        void OnEnable()
        {
            Effect = GetComponent<VisualEffect>();
        }
    }
}
