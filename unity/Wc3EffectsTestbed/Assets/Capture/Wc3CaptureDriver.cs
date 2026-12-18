using System;
using System.IO;
using UnityEngine;
using Wc3Effects;

// Play Mode half of Wc3CaptureRunner, for fixtures with emitters: VisualEffect.Simulate is processed by the VFX
// update of the player loop, which an edit-mode loop of cam.Render() never reaches. Wc3CaptureRunner sets the
// fields and enters Play Mode; each Update writes the frame the previous Update advanced to, as
// ParticlePixelTests does (Advance, one frame, render), then quits the editor.
public class Wc3CaptureDriver : MonoBehaviour
{
    const int Size = 512;

    public Wc3EffectPlayer player;
    public Camera cam;
    public string fixture;
    public string seq;
    public string outDir;
    public int fps = 30;
    public int frameCount;

    RenderTexture rt;
    Texture2D tex;
    int next = -1;

    void Update()
    {
        try
        {
            if (next < 0)
            {
                Begin();
                next = 0;
                return;
            }
            Write(next);
            if (++next >= frameCount)
            {
                Debug.Log($"Wc3CaptureDriver: {frameCount} frame(s) of {fixture}/{seq} at {fps} fps to {outDir}");
                Quit(0);
                return;
            }
            player.Advance(1f / fps);
        }
        catch (Exception e)
        {
            Debug.LogError($"Wc3CaptureDriver failed: {e}");
            Quit(1);
        }
    }

    void Begin()
    {
        if (player == null || cam == null || frameCount <= 0)
            throw new InvalidOperationException("Wc3CaptureDriver: player, camera or frame count not set");
        // Made here, not by the runner: only scene objects come through the domain reload of Play Mode.
        // sRGB target: the PNG holds the gamma bytes the screen would show.
        rt = new RenderTexture(new RenderTextureDescriptor(Size, Size, RenderTextureFormat.ARGB32, 24)
        {
            sRGB = true,
            msaaSamples = 1,
        });
        cam.targetTexture = rt;
        tex = new Texture2D(Size, Size, TextureFormat.RGBA32, false, false);
        foreach (var b in player.GetComponentsInChildren<Wc3Billboard>(true))
            b.target = cam;
        player.timeScale = 0;
        player.Play(seq);
    }

    void Write(int n)
    {
        cam.Render();
        var prev = RenderTexture.active;
        RenderTexture.active = rt;
        tex.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
        tex.Apply();
        RenderTexture.active = prev;
        File.WriteAllBytes(Path.Combine(outDir, $"{fixture.ToLowerInvariant()}_{seq.ToLowerInvariant()}_{n:D4}.png"),
                           tex.EncodeToPNG());
    }

    static void Quit(int code)
    {
#if UNITY_EDITOR
        UnityEditor.EditorApplication.Exit(code);
#else
        Application.Quit(code);
#endif
    }
}
