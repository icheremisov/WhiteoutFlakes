using System;
using System.IO;
using UnityEngine;
using UnityEngine.VFX;
using EffectKit;

// Play Mode half of EffectCaptureRunner, for fixtures with emitters: VisualEffect.Simulate is processed by the VFX
// update of the player loop, which an edit-mode loop of cam.Render() never reaches. EffectCaptureRunner sets the
// fields and enters Play Mode; each Update writes the frame the previous Update advanced to, as
// ParticlePixelTests does (Advance, one frame, render), then quits the editor.
//
// The viewer's headless capture (--export-anim) does not start at an empty frame: CaptureAnimation in
// tools/editor/cli/cli_commands.cpp first ticks the scene kHeadlessWarmupTicks (24) times by
// kHeadlessTickSeconds (0.016 s), so the particles are 0.384 s old, and only then does the export's first
// frame rewind the model clock to 0 (ClipDriver::BeginFrame, Playlist().Restart(0)) without touching the
// particles. The driver does the same before frame 0: warmupTicks Advances of warmupStep, one per Update
// as each is one Simulate step, then Play(seq) again, which puts the sequence back at 0 and keeps the
// particles. Global sequences keep their warm-up time here (the viewer rewinds them too); the comparison
// fixture has none.
public class EffectCaptureDriver : MonoBehaviour
{
    const int Size = 512;
    /// <summary>The viewer's tools/editor/app/viewer_tuning.h: kHeadlessWarmupTicks, kHeadlessTickSeconds.</summary>
    public const int ViewerWarmupTicks = 24;
    public const float ViewerWarmupStep = 0.016f;

    public EffectPlayer player;
    public Camera cam;
    public string fixture;
    public string seq;
    public string outDir;
    public int fps = 30;
    public int frameCount;
    public int warmupTicks = ViewerWarmupTicks;
    public float warmupStep = ViewerWarmupStep;
    /// <summary>
    /// Below 0 the effects keep their own seeding. Otherwise every VisualEffect gets a fixed seed derived from it
    /// (resetSeedOnPlay off, Reinit before the warm-up), so two captures with different seeds are two known random
    /// draws: Unity against Unity is the noise floor the viewer comparison is calibrated against.
    /// </summary>
    public int seed = -1;

    RenderTexture rt;
    Texture2D tex;
    bool begun;
    int warmed;
    bool rewound;
    int next;

    void Update()
    {
        try
        {
            if (!begun)
            {
                Begin();
                begun = true;
                rewound = warmupTicks <= 0;
                return;
            }
            if (warmed < warmupTicks)
            {
                player.Advance(warmupStep);
                ++warmed;
                return;
            }
            if (!rewound)
            {
                // The sequence back at 0, the particles as the warm-up left them; frame 0 is written next Update,
                // after this pose has been through LateUpdate.
                player.Play(seq);
                rewound = true;
                return;
            }
            Write(next);
            if (++next >= frameCount)
            {
                Debug.Log($"EffectCaptureDriver: {frameCount} frame(s) of {fixture}/{seq} at {fps} fps to {outDir}, " +
                          $"after a warm-up of {warmupTicks} x {warmupStep} s, seed {(seed >= 0 ? seed.ToString() : "own")}");
                Quit(0);
                return;
            }
            player.Advance(1f / fps);
        }
        catch (Exception e)
        {
            Debug.LogError($"EffectCaptureDriver failed: {e}");
            Quit(1);
        }
    }

    void Begin()
    {
        if (player == null || cam == null || frameCount <= 0)
            throw new InvalidOperationException("EffectCaptureDriver: player, camera or frame count not set");
        if (warmupTicks < 0 || (warmupTicks > 0 && warmupStep <= 0))
            throw new InvalidOperationException($"EffectCaptureDriver: bad warm-up {warmupTicks} x {warmupStep} s");
        // Made here, not by the runner: only scene objects come through the domain reload of Play Mode.
        // sRGB target: the PNG holds the gamma bytes the screen would show.
        rt = new RenderTexture(new RenderTextureDescriptor(Size, Size, RenderTextureFormat.ARGB32, 24)
        {
            sRGB = true,
            msaaSamples = 1,
        });
        cam.targetTexture = rt;
        tex = new Texture2D(Size, Size, TextureFormat.RGBA32, false, false);
        foreach (var b in player.GetComponentsInChildren<EffectBillboard>(true))
            b.target = cam;
        player.timeScale = 0;
        if (seed >= 0)
        {
            var i = 0u;
            foreach (var vfx in player.GetComponentsInChildren<VisualEffect>(true))
            {
                vfx.resetSeedOnPlay = false;
                vfx.startSeed = unchecked((uint)seed * 7919u + i++);
                vfx.Reinit();
            }
        }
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
