using UnityEditor;
using UnityEngine;

namespace EffectKit.Editor
{
    [CustomEditor(typeof(EffectEventListener))]
    public sealed class EffectEventListenerEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            serializedObject.Update();
            var listener = (EffectEventListener)target;
            var events = listener.GetComponent<EffectPlayer>().Data?.events;
            if (events == null || events.Length == 0)
            {
                EditorGUILayout.HelpBox("The player has no events.", MessageType.Info);
                return;
            }
            var choices = new string[events.Length + 1];
            choices[0] = "Select an event";
            for (int i = 0; i < events.Length; i++)
                choices[i + 1] = $"{events[i].name}  ({events[i].Type})";
            var index = serializedObject.FindProperty("eventIndex");
            EditorGUI.BeginChangeCheck();
            int selected = EditorGUILayout.Popup("Event", index.intValue + 1, choices);
            if (EditorGUI.EndChangeCheck())
                index.intValue = selected - 1;
            if (index.intValue >= events.Length)
                EditorGUILayout.HelpBox("The selected event no longer exists.", MessageType.Warning);
            EditorGUILayout.PropertyField(serializedObject.FindProperty("onTriggered"));
            serializedObject.ApplyModifiedProperties();
        }
    }
}
