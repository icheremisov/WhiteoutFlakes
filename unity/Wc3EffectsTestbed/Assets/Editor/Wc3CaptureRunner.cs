using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Wc3Effects;

// Renders one sequence of a fixture to PNG frames for scripts/unity_frame_compare.py.
// Run: Unity -batchmode -projectPath <testbed> -executeMethod Wc3CaptureRunner.Capture
//      -fixture CompareEffect -seq Stand -fps 30 -out <dir> [-frames N]   (never -nographics)
public static class Wc3CaptureRunner
{
    const int Size = 512;
    // The viewer's recipe background, 0x282828.
    static readonly Color32 Background = new Color32(0x28, 0x28, 0x28, 255);

    public static void Capture()
    {
        var code = 0;
        try
        {
            Run();
        }
        catch (Exception e)
        {
            Debug.LogError($"Wc3CaptureRunner failed: {e}");
            code = 1;
        }
        EditorApplication.Exit(code);
    }

    static void Run()
    {
        var fixture = Arg("-fixture") ?? throw new ArgumentException("-fixture <name> is required");
        var seq = Arg("-seq") ?? "Stand";
        var fps = int.Parse(Arg("-fps") ?? "30");
        var outDir = Arg("-out") ?? throw new ArgumentException("-out <dir> is required");
        Directory.CreateDirectory(outDir);

        EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        var path = $"Assets/Wc3Fixtures/{fixture}/{fixture}.wc3fx";
        var prefab = AssetDatabase.LoadMainAssetAtPath(path) as GameObject
            ?? throw new FileNotFoundException($"no prefab at {path}");
        var go = (GameObject)UnityEngine.Object.Instantiate(prefab);
        var player = go.GetComponent<Wc3EffectPlayer>() ?? throw new InvalidOperationException("no Wc3EffectPlayer");
        player.timeScale = 0;
        var data = player.Data;
        if (data.cameras.Length == 0)
            throw new InvalidOperationException($"{fixture}: the model has no camera");

        var camGo = new GameObject("CaptureCamera");
        camGo.tag = "MainCamera";
        var cam = camGo.AddComponent<Camera>();
        var info = data.cameras[0];
        cam.transform.position = info.position;
        cam.transform.rotation = Quaternion.LookRotation(info.target - info.position, Vector3.up);
        cam.fieldOfView = info.VerticalFov(1f) * Mathf.Rad2Deg; // square frame
        cam.nearClipPlane = info.near;
        cam.farClipPlane = info.far;
        cam.clearFlags = CameraClearFlags.SolidColor;
        cam.backgroundColor = Background;
        cam.allowMSAA = false;
        cam.allowHDR = true;
        var extra = camGo.AddComponent<UniversalAdditionalCameraData>();
        extra.renderPostProcessing = false;
        extra.antialiasing = AntialiasingMode.None;

        // sRGB target: the PNG holds the gamma bytes the screen would show.
        var desc = new RenderTextureDescriptor(Size, Size, RenderTextureFormat.ARGB32, 24)
        {
            sRGB = true,
            msaaSamples = 1,
        };
        var rt = new RenderTexture(desc);
        cam.targetTexture = rt;
        var tex = new Texture2D(Size, Size, TextureFormat.RGBA32, false, false);

        var frameCount = Arg("-frames") != null
            ? int.Parse(Arg("-frames"))
            : Mathf.RoundToInt(data.sequences.First(s => string.Equals(s.name, seq, StringComparison.OrdinalIgnoreCase)).length * fps);

        var billboards = go.GetComponentsInChildren<Wc3Billboard>(true);
        foreach (var b in billboards)
            b.target = cam;
        // LateUpdate does not run outside Play Mode: call the player's promotion by hand.
        var lateUpdate = typeof(Wc3EffectPlayer).GetMethod("LateUpdate", BindingFlags.Instance | BindingFlags.NonPublic)
            ?? throw new MissingMethodException("Wc3EffectPlayer.LateUpdate not found: layer promotion would be skipped");

        player.Play(seq);
        for (var n = 0; n < frameCount; ++n)
        {
            if (n > 0)
                player.Advance(1f / fps);
            lateUpdate.Invoke(player, null);
            foreach (var b in billboards)
                b.Apply();

            cam.Render();
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            tex.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            tex.Apply();
            RenderTexture.active = prev;
            File.WriteAllBytes(Path.Combine(outDir, $"{fixture.ToLowerInvariant()}_{seq.ToLowerInvariant()}_{n:D4}.png"), tex.EncodeToPNG());
        }
        UnityEngine.Object.DestroyImmediate(go); // frees the PlayableGraph
        Debug.Log($"Wc3CaptureRunner: {frameCount} frame(s) of {fixture}/{seq} at {fps} fps to {outDir}");
    }

    static string Arg(string name)
    {
        var args = Environment.GetCommandLineArgs();
        var i = Array.IndexOf(args, name);
        return i >= 0 && i + 1 < args.Length ? args[i + 1] : null;
    }
}
