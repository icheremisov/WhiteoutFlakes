using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace EffectKit.Editor
{
    [CustomEditor(typeof(EffectData))]
    public sealed class EffectDataEditor : UnityEditor.Editor
    {
        static readonly string[] Outputs = { "None", "Head", "Tail", "Head and Tail" };
        static readonly string[] EventCodes = { "unknown", "Signal", "SND", "SPN", "SPL", "UBR", "FPT" };
        static readonly string[] Spaces = { "World", "Local" };
        static readonly string[] Emissions = { "Continuous", "Burst" };
        static readonly string[] Facing = { "Camera", "XY plane" };
        static readonly string[] ColorLabels = { "Start", "Middle", "End" };
        bool bound;
        string error;

        void OnEnable() => bound = File.Exists(EffectPrefabEditor.PrefabPath((EffectData)target));

        public override void OnInspectorGUI()
        {
            serializedObject.Update();
            Field("unitScale");
            Field("gammaBackground");
            List("spriteEmitters", Sprite);
            List("ribbons", Ribbon);
            if (bound)
            {
                EditorGUILayout.HelpBox("Apply to update the prefab's sprite groups and ribbon graphs. " +
                    "This keeps your config edits and does not read the export JSON.", MessageType.Info);
                using (new EditorGUI.DisabledScope(EditorApplication.isPlayingOrWillChangePlaymode))
                {
                    if (GUILayout.Button("Apply VFX to Prefab"))
                    {
                        serializedObject.ApplyModifiedProperties();
                        try
                        {
                            EffectPrefabEditor.Apply((EffectData)target);
                            error = null;
                            serializedObject.Update();
                        }
                        catch (Exception ex)
                        {
                            error = ex.Message;
                            Debug.LogException(ex, target);
                        }
                    }
                }
                if (error != null)
                    EditorGUILayout.HelpBox(error, MessageType.Error);
            }
            Field("modelEmitters");
            Field("sequences");
            Field("globalSequences");
            List("events", Event);
            Field("layers");
            Field("billboards");
            Field("cameras");
            serializedObject.ApplyModifiedProperties();
        }

        void Field(string name) => EditorGUILayout.PropertyField(serializedObject.FindProperty(name), true);

        void List(string name, Action<SerializedProperty> draw)
        {
            var items = serializedObject.FindProperty(name);
            items.isExpanded = EditorGUILayout.BeginFoldoutHeaderGroup(items.isExpanded,
                $"{items.displayName} ({items.arraySize})");
            EditorGUILayout.EndFoldoutHeaderGroup();
            if (!items.isExpanded)
                return;
            using var indent = new EditorGUI.IndentLevelScope();
            if (!bound)
                items.arraySize = Mathf.Max(0, EditorGUILayout.DelayedIntField("Count", items.arraySize));
            for (int i = 0; i < items.arraySize; ++i)
            {
                var item = items.GetArrayElementAtIndex(i);
                var label = item.FindPropertyRelative("name").stringValue;
                var binding = item.FindPropertyRelative("binding").stringValue;
                if (bound && !string.IsNullOrEmpty(binding))
                    label = Path.GetFileName(binding) + "   " + label;
                using var box = new EditorGUILayout.VerticalScope(EditorStyles.helpBox);
                item.isExpanded = EditorGUILayout.Foldout(item.isExpanded,
                    string.IsNullOrEmpty(label) ? $"Source {i + 1}" : label, true);
                if (item.isExpanded)
                    draw(item);
            }
        }

        static void Fields(SerializedProperty item, params string[] names)
        {
            foreach (string name in names)
                EditorGUILayout.PropertyField(item.FindPropertyRelative(name), true);
        }

        static void Choice(SerializedProperty item, string name, string label, string[] options)
        {
            var value = item.FindPropertyRelative(name);
            int index = Array.IndexOf(options, value.stringValue);
            if (index < 0 && !string.IsNullOrEmpty(value.stringValue))
                label += $" ({value.stringValue})";
            EditorGUI.BeginChangeCheck();
            int selected = EditorGUILayout.Popup(label, index, options);
            if (EditorGUI.EndChangeCheck() && selected >= 0)
                value.stringValue = options[selected];
        }

        static void Toggle(SerializedProperty item, string name, string label, string[] options)
        {
            var value = item.FindPropertyRelative(name);
            value.boolValue = EditorGUILayout.Popup(label, value.boolValue ? 1 : 0, options) == 1;
        }

        void Sprite(SerializedProperty item)
        {
            Fields(item, "name", "texture");
            Choice(item, "blend", "Blend", SpriteLayout.Modes);
            Toggle(item, "modelSpace", "Simulation Space", Spaces);
            Toggle(item, "squirt", "Emission", Emissions);
            var head = item.FindPropertyRelative("headOn");
            var tail = item.FindPropertyRelative("tailOn");
            int mask = (head.boolValue ? 1 : 0) | (tail.boolValue ? 2 : 0);
            int output = EditorGUILayout.Popup("Output", mask, Outputs);
            head.boolValue = (output & 1) != 0;
            tail.boolValue = (output & 2) != 0;
            if (head.boolValue)
                Toggle(item, "xyQuad", "Orientation", Facing);
            Fields(item, "priorityPlane", "lifeSpan", "longitude");
            if (tail.boolValue)
                Fields(item, "tailLength");

            EditorGUILayout.LabelField("Color and size over lifetime", EditorStyles.boldLabel);
            for (int i = 0; i < ColorLabels.Length; ++i)
            {
                // Preserve Vector4 storage, source gamma values and the existing alpha channel.
                var key = item.FindPropertyRelative("color" + i);
                EditorGUI.BeginChangeCheck();
                var color = EditorGUILayout.ColorField(new GUIContent(ColorLabels[i]),
                    (Color)key.vector4Value, true, true, false);
                if (EditorGUI.EndChangeCheck())
                    key.vector4Value = (Vector4)color;
            }
            EditorGUILayout.Slider(item.FindPropertyRelative("midTime"), 0, 1, "Middle Time");
            Fields(item, "size", "rows", "cols");
            if (head.boolValue)
                Fields(item, "headLife", "headDecay");
            if (tail.boolValue)
                Fields(item, "tailLife", "tailDecay");
            Fields(item, "sequences", "globalSequences");
            Binding(item);
        }

        void Ribbon(SerializedProperty item)
        {
            Fields(item, "name");
            Choice(item, "mode", "Blend", EffectPrefabEditor.RibbonModes);
            Fields(item, "rate", "lifeSpan", "gravity", "priorityPlane", "rows", "cols", "sequences", "globalSequences");
            Binding(item);
        }

        void Event(SerializedProperty item)
        {
            Fields(item, "name");
            var kind = item.FindPropertyRelative("kind");
            var type = EffectEvent.ParseType(kind.stringValue);
            EditorGUI.BeginChangeCheck();
            type = (EffectEventType)EditorGUILayout.EnumPopup("Type", type);
            if (EditorGUI.EndChangeCheck())
                kind.stringValue = EventCodes[(int)type];
            Fields(item, "id");
            if (type == EffectEventType.Spawn)
                Fields(item, "child");
            var clock = item.FindPropertyRelative("global");
            var globals = serializedObject.FindProperty("globalSequences");
            var labels = new string[globals.arraySize + 1];
            labels[0] = "Current clip";
            for (int i = 0; i < globals.arraySize; i++)
                labels[i + 1] = globals.GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue;
            EditorGUI.BeginChangeCheck();
            int selected = EditorGUILayout.Popup("Clock", clock.intValue + 1, labels);
            if (EditorGUI.EndChangeCheck())
                clock.intValue = selected - 1;
            if (clock.intValue >= 0)
                EditorGUILayout.PropertyField(item.FindPropertyRelative("globalKeys"), new GUIContent("Times (ms)"), true);
            else
            {
                var clips = serializedObject.FindProperty("sequences");
                var keys = item.FindPropertyRelative("sequences");
                if (keys.arraySize != clips.arraySize)
                    keys.arraySize = clips.arraySize;
                for (int i = 0; i < clips.arraySize; i++)
                {
                    var name = clips.GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue;
                    EditorGUILayout.PropertyField(keys.GetArrayElementAtIndex(i).FindPropertyRelative("ms"),
                        new GUIContent(name + " (ms)"), true);
                }
            }
            EditorGUILayout.HelpBox("Enter times in ascending order. Subscribe to EffectPlayer.EventFired. " +
                "Only Spawn with a child prefab runs automatically.", MessageType.Info);
        }

        void Binding(SerializedProperty item)
        {
            var binding = item.FindPropertyRelative("binding");
            binding.isExpanded = EditorGUILayout.Foldout(binding.isExpanded, "Prefab Binding", true);
            if (!binding.isExpanded)
                return;
            EditorGUILayout.LabelField("Object", Path.GetFileName(binding.stringValue));
            using (new EditorGUI.DisabledScope(bound))
            {
                Fields(item, "template");
                EditorGUILayout.PropertyField(item.FindPropertyRelative("tier"), new GUIContent("System Capacity"));
            }
        }
    }
}
