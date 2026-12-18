using UnityEngine;
using UnityEngine.Events;

namespace EffectKit
{
    /// <summary>Routes one event on this player to Inspector callbacks, even after its label changes.</summary>
    [RequireComponent(typeof(EffectPlayer))]
    [AddComponentMenu("Effect Kit/Effect Event Listener")]
    public sealed class EffectEventListener : MonoBehaviour
    {
        public int eventIndex = -1;
        public UnityEvent onTriggered = new();

        // EffectPlayer sends this message on its own GameObject.
        void OnEffectEvent(EffectEvent signal)
        {
            if (isActiveAndEnabled && eventIndex >= 0 && eventIndex == signal.Index)
                onTriggered.Invoke();
        }
    }
}
