#!/usr/bin/env python3
"""Frame-by-frame PSNR of viewer PNGs against Unity PNGs (no particles), plus an HTML report.

  unity_frame_compare.py --viewer <dir> --unity <dir> --out <report.html> [--min-psnr dB]
  unity_frame_compare.py --stats --viewer <dir> --unity <dir> --out <report.html>
                         [--min-iou X --max-color Y --max-hist Z]

--stats compares particles, whose random numbers differ between the two (spec 7.4): no pixel
match, only statistics per frame. See stats_main.

A regression gate for the CompareEffect fixture, not a general comparison tool: its thresholds
and the quad mask are calibrated on that one effect.

Frames pair by the trailing number of the file name. Exit code 1 when a gate fails or the
frame sets differ. Needs numpy and Pillow.

Gates (defaults calibrated on CompareEffect, see CALIBRATION):
  --min-psnr          whole frame
  --min-psnr-outside  the frame without the pixels of layers whose blending the exporter
                      only emulates (spec 6.10); their mask is built from the viewer frame alone
  --emulated-max-err  99.9th percentile of the 8-bit channel error inside those pixels
"""
import argparse
import html
import os
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

# CALIBRATION. Spec 7.4 starts at 35 dB. Data: CompareEffect/Stand, 60 frames, 512x512, Metal viewer
# vs Unity 6000.6.7 URP linear, background 0x282828. Whole-frame PSNR is 34.26..38.29 dB (mean 35.79);
# 14 frames (#46..#59) are under 35. The loss sits in the middle quad, geoset 1, a Blend layer whose
# gamma blend the exporter emulates in linear (CompareEffect/report.txt: up to 47.23 steps at
# background 0.16, mean 11.07). The quad's mask is its non-background pixels in the viewer frame
# (the 2nd of 3 separate column runs); per frame:
#   PSNR of the quad's own pixels   20.96..25.40 dB (mean 23.07)   <- where the dB go
#   PSNR of everything else (mask dilated 2 px)   44.91..~62 dB (mean 54.10)
#   mean channel error in the quad  up to 17.42 (mean over frames 13.50)
#   p99.9 channel error in the quad up to 45 (lone edge pixels reach 115: rasteriser, not blending)
# Gates, margins stated honestly:
#   whole frame >= 33 dB          (min 34.26, 1.3 dB of margin)
#   outside the quad >= 35 dB     (spec value; min 44.91, 9.9 dB of margin)
#   quad PSNR >= 19.5 dB          (min 20.96, 1.5 dB: thin)
#   quad mean error <= 19         (max 17.42, 1.6 steps: thin)
#   quad p99.9 error <= 48        (max 45, 3 steps: thin; report bound 47.23)
# Blind spot: the 0.6 fade of the quad is not in the calibration frames, so a regression that only
# shows at that alpha passes these gates.
# The inner margins are thin by nature (the emulation error is large and content dependent); the
# outside gate and the structure checks (--expect-runs, non-empty mask) carry the geometry.
DEFAULT_MIN_PSNR = 33.0
DEFAULT_MIN_PSNR_OUTSIDE = 35.0
DEFAULT_EMULATED_MAX_ERR = 48.0
DEFAULT_EMULATED_MAX_MEAN = 19.0
DEFAULT_MIN_PSNR_EMULATED = 19.5
DEFAULT_EXPECT_RUNS = 3
DEFAULT_EMULATED_RUNS = "1"  # CompareEffect: the second of three separate quads is geoset 1


def frames(directory):
    out = {}
    for p in Path(directory).glob("*.png"):
        m = re.search(r"(\d+)$", p.stem)
        if m:
            out[int(m.group(1))] = p
    return out


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.float64)


def psnr(a, b):
    mse = float(np.mean((a - b) ** 2))
    return float("inf") if mse == 0 else 10 * np.log10(255.0 ** 2 / mse)


def viewer_quads(a, bg):
    """(runs, covered): column runs of non-background pixels of the viewer frame alone, and the pixels."""
    covered = np.abs(a - bg).sum(2) > 0
    runs, start = [], None
    for i, v in enumerate(covered.any(0)):
        if v and start is None:
            start = i
        elif not v and start is not None:
            runs.append((start, i))
            start = None
    if start is not None:
        runs.append((start, covered.shape[1]))
    return runs, covered


def dilate(m, r):
    out = m.copy()
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            out |= np.roll(np.roll(m, dy, 0), dx, 1)
    return out


# --stats: particles (spec 7.4). The viewer and Unity draw different random particles, so frames
# compare by what they cover and by their colours in the large, not pixel by pixel.
# Colour and histogram are distribution-level: each side's covered pixels, pooled over a window of
# 2 x --window + 1 frames around the frame. The first Mac run (2026-12-18) compared mean colours per
# cell of a 4x4 grid: with SpriteCompareEffect's ~40 particles a cell holds one to three of them, each a
# pure flipbook cell (red, green, blue, white by age), so two random draws gave green against red in the
# same cell (frame 51: 198.9 of 255) and no gate could tell that from a bug. The grid stays in the
# report as information. The noise floor to calibrate against is Unity against Unity with two seeds
# (EffectCaptureRunner -seed), see the status doc.
# CALIBRATED on SpriteCompareEffect/Stand (2026-12-18, Mac, 60 frames, 512x512, viewer vs Unity -seed 1):
# no frame offset (mean IoU 0.742); IoU min 0.652 (#22); colour max 54.68 (#21, mean 129 121 96 vs
# 184 154 125) and luma histogram L1 0.594 (#17), both over 11-frame windows. Unity -seed 1 against -seed 2,
# the noise floor: colour max 39.11 (#21), histogram max 0.470 (#21), 1.40x and 1.27x of the viewer run
# (under 1.5x, so these are random draws); the gates take the worse run x 1.25: colour 68.4, histogram 0.743.
STATS_BACKGROUND = np.array([0x28, 0x28, 0x28], dtype=np.float64)  # the capture recipe's 0x282828
STATS_MASK_STEP = 6.0  # a pixel is covered when a channel is more than 6/255 off the background
STATS_GRID = 4
STATS_MIN_CELL_PX = 16  # a grid cell with fewer covered pixels has no mean worth comparing
STATS_HIST_BINS = 32
STATS_WINDOW = 5  # frames on each side pooled into the colour and histogram of a frame
DEFAULT_MIN_IOU = 0.566
DEFAULT_MAX_COLOR = 68.4
DEFAULT_MAX_HIST = 0.743
# The calibration hint proposes the worst frame with a 25% margin, clamped to each metric's range, and no gate
# at all when that gate would be past these limits: a min IoU under 0.2, a colour gate over half of 255 or a
# histogram gate over half of 2 lets plainly different frames through, and the first thing to fix is then
# why the worst frame is that bad (the alignment line, the report), not the threshold.
HINT_MARGIN = 1.25
HINT_LIMIT_IOU = 0.2
HINT_LIMIT_COLOR = 128.0
HINT_LIMIT_HIST = 1.0
# Unity frame n + k is tried against viewer frame n for every k in [-STATS_MAX_SHIFT, STATS_MAX_SHIFT] that keeps
# at least half the frames; the k with the best mean IoU shows a timing offset between the two captures.
STATS_MAX_SHIFT = 30


def coverage(img, bg=STATS_BACKGROUND, step=STATS_MASK_STEP):
    """Pixels that differ from the background by more than step in any channel."""
    return (np.abs(img - bg) > step).any(2)


def iou(a, b):
    """Intersection over union of two masks; two empty masks agree (1.0)."""
    union = np.count_nonzero(a | b)
    return 1.0 if union == 0 else np.count_nonzero(a & b) / union


def grid_color(a, b, ma, mb, grid=STATS_GRID, min_px=STATS_MIN_CELL_PX):
    """Largest channel difference between the mean colour of a over its own mask ma and of b over mb, per cell
    of a grid x grid split. Each side is averaged over what it covers, so a cell one side leaves empty does
    not turn into a colour difference against the background: that is what the IoU is for. Cells where
    either side covers fewer than min_px pixels are skipped; (0.0, 0) when none is left."""
    h, w = ma.shape
    worst, cells = 0.0, 0
    for gy in range(grid):
        for gx in range(grid):
            ys = slice(gy * h // grid, (gy + 1) * h // grid)
            xs = slice(gx * w // grid, (gx + 1) * w // grid)
            ca, cb = ma[ys, xs], mb[ys, xs]
            if np.count_nonzero(ca) < min_px or np.count_nonzero(cb) < min_px:
                continue
            cells += 1
            d = np.abs(a[ys, xs][ca].mean(0) - b[ys, xs][cb].mean(0)).max()
            worst = max(worst, float(d))
    return worst, cells


LUMA_WEIGHTS = np.array([0.2126, 0.7152, 0.0722])


def summary(img, mask, bins=STATS_HIST_BINS):
    """What a frame contributes to the pooled metrics: covered pixel count, their RGB sum, their luma histogram."""
    px = img[mask]
    hist, _ = np.histogram(px @ LUMA_WEIGHTS, bins=bins, range=(0, 256))
    return {"n": int(px.shape[0]), "rgb": px.sum(0) if px.size else np.zeros(3), "hist": hist.astype(np.float64)}


def pool(summaries, n, window):
    """The summaries of frames n - window .. n + window that exist, added up."""
    lo, hi = max(0, n - window), min(len(summaries), n + window + 1)
    part = summaries[lo:hi]
    return {"n": sum(s["n"] for s in part), "rgb": sum(s["rgb"] for s in part),
            "hist": sum(s["hist"] for s in part)}


def mean_color(p):
    return p["rgb"] / p["n"] if p["n"] else None


def pooled_color(pa, pb):
    """Largest channel difference of the mean colours of the covered pixels: 0 when neither covers anything,
    255 when only one does."""
    ca, cb = mean_color(pa), mean_color(pb)
    if ca is None and cb is None:
        return 0.0
    if ca is None or cb is None:
        return 255.0
    return float(np.abs(ca - cb).max())


def pooled_hist(pa, pb):
    """L1 distance (0..2) of the normalised luma histograms: 0 when neither covers anything, 2 when only one does."""
    if not pa["n"] and not pb["n"]:
        return 0.0
    if not pa["n"] or not pb["n"]:
        return 2.0
    return float(np.abs(pa["hist"] / pa["hist"].sum() - pb["hist"] / pb["hist"].sum()).sum())


def frame_stats(a, b):
    """The per-frame part of the --stats metrics, the masks and the summaries the pooled metrics add up."""
    ma, mb = coverage(a), coverage(b)
    cell_color, cells = grid_color(a, b, ma, mb)
    return ({"iou": iou(ma, mb), "cell_color": cell_color, "cells": cells,
             "viewer_px": int(np.count_nonzero(ma)), "unity_px": int(np.count_nonzero(mb))},
            ma, mb, summary(a, ma), summary(b, mb))


def best_shift(masks_v, masks_u, max_shift=STATS_MAX_SHIFT):
    """(k, mean IoU at k, mean IoU at 0): the shift k for which Unity frame n + k matches viewer frame n best,
    over the frames both captures have. Positive k: Unity runs k frames behind the viewer. Only shifts that
    keep at least half the frames count; ties go to the smaller shift."""
    n = min(len(masks_v), len(masks_u))
    means = {}
    for k in range(-max_shift, max_shift + 1):
        pairs = [(i, i + k) for i in range(n) if 0 <= i + k < n]
        if not pairs or len(pairs) * 2 < n:
            continue
        means[k] = sum(iou(masks_v[i], masks_u[j]) for i, j in pairs) / len(pairs)
    best = max(means, key=lambda k: (means[k], -abs(k)))
    return best, means[best], means[0]


def calibration_hint(worst_iou, worst_color, worst_hist):
    """The suggested gates as command-line text, one line per gate: the worst value with the HINT_MARGIN, clamped
    to the metric's range (IoU 0..1, colour 0..255, histogram 0..2), or why no gate is proposed."""
    lines = []
    iou_gate = min(1.0, max(0.0, 1 - (1 - worst_iou) * HINT_MARGIN))
    if iou_gate < HINT_LIMIT_IOU:
        lines.append(f"--min-iou: none proposed, the worst frame gives {iou_gate:.3f} (under {HINT_LIMIT_IOU:g}), "
                     "a gate that passes frames that do not match")
    else:
        lines.append(f"--min-iou {iou_gate:.3f}")
    color_gate = min(255.0, max(0.0, worst_color * HINT_MARGIN))
    if color_gate > HINT_LIMIT_COLOR:
        lines.append(f"--max-color: none proposed, the worst frame gives {color_gate:.1f} "
                     f"(over {HINT_LIMIT_COLOR:g} of 255)")
    else:
        lines.append(f"--max-color {color_gate:.1f}")
    hist_gate = min(2.0, max(0.0, worst_hist * HINT_MARGIN))
    if hist_gate > HINT_LIMIT_HIST:
        lines.append(f"--max-hist: none proposed, the worst frame gives {hist_gate:.3f} (over {HINT_LIMIT_HIST:g} of 2)")
    else:
        lines.append(f"--max-hist {hist_gate:.3f}")
    return lines


def mask_image(ma, mb):
    """Covered by both white, by the viewer alone red, by Unity alone blue."""
    out = np.zeros(ma.shape + (3,), np.uint8)
    out[ma & mb] = (255, 255, 255)
    out[ma & ~mb] = (230, 60, 60)
    out[~ma & mb] = (60, 110, 240)
    return out


def rgb_text(c):
    return "-" if c is None else " ".join(f"{x:.0f}" for x in c)


def failures(st, args):
    bad = []
    if st["iou"] < args.min_iou:
        bad.append("iou")
    if st["color"] > args.max_color:
        bad.append("color")
    if st["hist"] > args.max_hist:
        bad.append("hist")
    return bad


def stats_main(argv):
    ap = argparse.ArgumentParser(prog="unity_frame_compare.py",
                                 description="Statistical comparison of particle frames (spec 7.4).")
    ap.add_argument("--stats", action="store_true", required=True)
    ap.add_argument("--viewer", required=True)
    ap.add_argument("--unity", required=True)
    ap.add_argument("--out", required=True, help="HTML report path")
    ap.add_argument("--min-iou", type=float, default=DEFAULT_MIN_IOU,
                    help="intersection over union of the covered pixels")
    ap.add_argument("--max-color", type=float, default=DEFAULT_MAX_COLOR,
                    help="largest channel difference (8-bit) of the mean colours of the covered pixels, each "
                         "side over its own coverage in the frames of the window")
    ap.add_argument("--max-hist", type=float, default=DEFAULT_MAX_HIST,
                    help="L1 distance (0..2) of the 32-bin luma histograms of the covered pixels, pooled the same way")
    ap.add_argument("--window", type=int, default=STATS_WINDOW,
                    help="frames on each side pooled into a frame's colour and histogram (0: the frame alone)")
    args = ap.parse_args(argv)

    v, u = frames(args.viewer), frames(args.unity)
    if v.keys() != u.keys() or not v:
        print(f"frame sets differ: viewer {len(v)}, unity {len(u)}, "
              f"only viewer {sorted(v.keys() - u.keys())[:5]}, only unity {sorted(u.keys() - v.keys())[:5]}",
              file=sys.stderr)
        return 1

    report = Path(args.out).resolve()
    report.parent.mkdir(parents=True, exist_ok=True)
    mask_dir = report.with_name(report.stem + "_masks")
    mask_dir.mkdir(exist_ok=True)

    def rel(path):
        return html.escape(os.path.relpath(Path(path).resolve(), report.parent))

    rows = []
    masks_v, masks_u, sums_v, sums_u = [], [], [], []
    for n in sorted(v):
        a, b = load(v[n]), load(u[n])
        if a.shape != b.shape:
            print(f"frame {n}: size {a.shape} vs {b.shape}", file=sys.stderr)
            return 1
        st, ma, mb, sa, sb = frame_stats(a, b)
        masks_v.append(ma)
        masks_u.append(mb)
        sums_v.append(sa)
        sums_u.append(sb)
        mpath = mask_dir / f"mask_{n:04d}.png"
        Image.fromarray(mask_image(ma, mb)).save(mpath)
        rows.append((n, st, v[n], u[n], mpath))

    # Frames with nothing on screen in either capture pass trivially; a run with none at all
    # compared nothing (a capture without particles, or a wrong background).
    if not any(st["viewer_px"] for _, st, *_ in rows):
        print("the viewer frames show no particles: nothing was compared", file=sys.stderr)
        return 1

    for i, (n, st, *_) in enumerate(rows):
        pa, pb = pool(sums_v, i, args.window), pool(sums_u, i, args.window)
        st["color"], st["hist"] = pooled_color(pa, pb), pooled_hist(pa, pb)
        st["mean_v"], st["mean_u"] = mean_color(pa), mean_color(pb)
    bad = {n: failures(st, args) for n, st, *_ in rows}
    shift, shift_iou, zero_iou = best_shift(masks_v, masks_u)
    if shift > 0:
        shift_text = f"Unity runs {shift} frame(s) behind the viewer"
    elif shift < 0:
        shift_text = f"Unity runs {-shift} frame(s) ahead of the viewer"
    else:
        shift_text = "no frame offset"
    shift_text += f" (mean IoU {shift_iou:.3f} at that shift, {zero_iou:.3f} as captured)"
    worst_iou = min(rows, key=lambda r: r[1]["iou"])
    worst_color = max(rows, key=lambda r: r[1]["color"])
    worst_hist = max(rows, key=lambda r: r[1]["hist"])

    out = ["<!doctype html><meta charset=utf-8><title>Wc3 particle frame statistics</title>",
           "<style>body{background:#181818;color:#ddd;font:13px sans-serif;margin:16px}"
           ".r{display:flex;gap:6px;align-items:center;margin:6px 0}.r img{width:256px;height:256px}"
           ".bad{outline:2px solid #e44}.ok{color:#8c8}.f{color:#f66}</style>",
           f"<h2>Viewer vs Unity, particles, {len(rows)} frames</h2>",
           f"<p>IoU min {worst_iou[1]['iou']:.3f} (#{worst_iou[0]}, gate {args.min_iou:g}); "
           f"mean colour max {worst_color[1]['color']:.1f} (#{worst_color[0]}, gate {args.max_color:g}); "
           f"luma histogram L1 max {worst_hist[1]['hist']:.3f} (#{worst_hist[0]}, gate {args.max_hist:g}); "
           f"colour and histogram pooled over {2 * args.window + 1} frames; "
           f"failing frames: {sum(1 for x in bad.values() if x)}.<br>"
           f"Alignment: {html.escape(shift_text)}.<br>"
           "Columns: viewer | Unity | coverage (white both, red viewer only, blue Unity only).</p>"]
    for n, st, pa, pb, mpath in rows:
        cls = "f" if bad[n] else "ok"
        out.append(f"<div class='r{' bad' if bad[n] else ''}'><b>#{n:04d}</b> "
                   f"<span class={cls}>IoU {st['iou']:.3f}<br>colour {st['color']:.1f}<br>"
                   f"mean {rgb_text(st['mean_v'])} / {rgb_text(st['mean_u'])}<br>"
                   f"hist {st['hist']:.3f}<br>px {st['viewer_px']} / {st['unity_px']}<br>"
                   f"4x4 cells (info) {st['cell_color']:.1f} ({st['cells']})</span>"
                   f"<img src='{rel(pa)}'><img src='{rel(pb)}'><img src='{rel(mpath)}'></div>")
    report.write_text("\n".join(out), encoding="utf-8")

    print(f"frames {len(rows)}  IoU min {worst_iou[1]['iou']:.3f} (#{worst_iou[0]})  "
          f"colour max {worst_color[1]['color']:.2f} (#{worst_color[0]})  "
          f"hist max {worst_hist[1]['hist']:.3f} (#{worst_hist[0]})")
    print(f"alignment: {shift_text}")
    print(f"colour and histogram pooled over {2 * args.window + 1} frames; mean colour viewer / unity at the "
          f"worst colour frame #{worst_color[0]}: {rgb_text(worst_color[1]['mean_v'])} / "
          f"{rgb_text(worst_color[1]['mean_u'])}")
    print(f"worst x {HINT_MARGIN:g} (calibration; compare with a Unity-against-Unity run of two seeds first):")
    for line in calibration_hint(worst_iou[1]["iou"], worst_color[1]["color"], worst_hist[1]["hist"]):
        print(f"  {line}")
    print(f"report: {args.out}")
    for gate, label in (("iou", "below --min-iou"), ("color", "above --max-color"), ("hist", "above --max-hist")):
        frames_bad = [n for n, x in bad.items() if gate in x]
        if frames_bad:
            print(f"FAIL: {len(frames_bad)} frame(s) {label}: {frames_bad[:20]}", file=sys.stderr)
    return 1 if any(bad.values()) else 0


def main():
    if "--stats" in sys.argv[1:]:
        return stats_main(sys.argv[1:])
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--viewer", required=True)
    ap.add_argument("--unity", required=True)
    ap.add_argument("--out", required=True, help="HTML report path")
    ap.add_argument("--min-psnr", type=float, default=DEFAULT_MIN_PSNR)
    ap.add_argument("--min-psnr-outside", type=float, default=DEFAULT_MIN_PSNR_OUTSIDE)
    ap.add_argument("--emulated-runs", default=DEFAULT_EMULATED_RUNS,
                    help="comma list of 0-based indices of the separate column runs of covered pixels "
                         "that belong to emulated-blend layers; empty for none")
    ap.add_argument("--emulated-max-err", type=float, default=DEFAULT_EMULATED_MAX_ERR,
                    help="p99.9 channel error inside the emulated quad")
    ap.add_argument("--emulated-max-mean", type=float, default=DEFAULT_EMULATED_MAX_MEAN,
                    help="mean channel error inside the emulated quad")
    ap.add_argument("--min-psnr-emulated", type=float, default=DEFAULT_MIN_PSNR_EMULATED,
                    help="PSNR of the emulated quad's own pixels")
    ap.add_argument("--expect-runs", type=int, default=DEFAULT_EXPECT_RUNS,
                    help="number of separate quads the viewer frame must show")
    args = ap.parse_args()

    v, u = frames(args.viewer), frames(args.unity)
    if v.keys() != u.keys() or not v:
        print(f"frame sets differ: viewer {len(v)}, unity {len(u)}, "
              f"only viewer {sorted(v.keys() - u.keys())[:5]}, only unity {sorted(u.keys() - v.keys())[:5]}",
              file=sys.stderr)
        return 1

    emu = [int(x) for x in args.emulated_runs.split(",") if x.strip()]
    rows, scores, outside, inside_err, inside_mean, inside_psnr = [], [], [], [], [], []
    for n in sorted(v):
        a, b = load(v[n]), load(u[n])
        if a.shape != b.shape:
            print(f"frame {n}: size {a.shape} vs {b.shape}", file=sys.stderr)
            return 1
        p = psnr(a, b)
        scores.append((n, p))
        # The mask comes from the viewer frame alone: Unity cannot move it.
        runs, covered = viewer_quads(a, np.array([40.0, 40.0, 40.0]))
        if len(runs) != args.expect_runs:
            print(f"frame {n}: viewer shows {len(runs)} separate quads, expected {args.expect_runs}",
                  file=sys.stderr)
            return 1
        mask = np.zeros(a.shape[:2], bool)
        for k in emu:
            if k >= len(runs):
                print(f"frame {n}: no run {k}", file=sys.stderr)
                return 1
            mask[:, runs[k][0]:runs[k][1]] |= covered[:, runs[k][0]:runs[k][1]]
        if emu and not mask.any():
            print(f"frame {n}: empty emulated mask", file=sys.stderr)
            return 1
        outer = ~dilate(mask, 2)  # a 2 px margin keeps rasteriser edges out of "outside"
        po = psnr(a[outer], b[outer])
        d = np.abs(a - b)
        # 99.9th percentile of the per-pixel channel error: a lone rasteriser edge pixel is not emulation
        err = float(np.percentile(d.max(2)[mask], 99.9)) if mask.any() else 0.0
        em = float(d[mask].mean()) if mask.any() else 0.0
        pe = psnr(a[mask], b[mask]) if mask.any() else float("inf")
        outside.append((n, po))
        inside_err.append((n, err))
        inside_mean.append((n, em))
        inside_psnr.append((n, pe))
        rows.append((n, p, po, err, em, pe, v[n], u[n], d * 4))

    vals = np.array([p for _, p in scores])
    finite = vals[np.isfinite(vals)]
    worst = sorted(scores, key=lambda s: s[1])[:5]
    failed = [n for n, p in scores if p < args.min_psnr]
    failed_out = [n for n, p in outside if p < args.min_psnr_outside]
    failed_err = [n for n, e in inside_err if e > args.emulated_max_err]
    failed_mean = [n for n, e in inside_mean if e > args.emulated_max_mean]
    failed_pe = [n for n, e in inside_psnr if e < args.min_psnr_emulated]
    pe = np.array([p for _, p in inside_psnr])
    me = np.array([e for _, e in inside_mean])
    vo = np.array([p for _, p in outside])
    vo_f = vo[np.isfinite(vo)]

    report = Path(args.out).resolve()
    report.parent.mkdir(parents=True, exist_ok=True)
    diff_dir = report.with_name(report.stem + "_diff")
    diff_dir.mkdir(exist_ok=True)

    def rel(path):
        return html.escape(os.path.relpath(Path(path).resolve(), report.parent))

    out = ["<!doctype html><meta charset=utf-8><title>Wc3 frame comparison</title>",
           "<style>body{background:#181818;color:#ddd;font:13px sans-serif;margin:16px}"
           ".r{display:flex;gap:6px;align-items:center;margin:6px 0}.r img{width:256px;height:256px}"
           ".bad{outline:2px solid #e44}.ok{color:#8c8}.f{color:#f66}</style>",
           f"<h2>Viewer vs Unity, {len(rows)} frames</h2>",
           f"<p>min {vals.min():.2f} dB, mean {finite.mean() if len(finite) else float('inf'):.2f} dB, "
           f"threshold {args.min_psnr:g} dB, failing frames: {len(failed)}.<br>"
           f"Outside emulated-blend columns: min {vo.min():.2f} dB, "
           f"mean {vo_f.mean() if len(vo_f) else float('inf'):.2f} dB (threshold {args.min_psnr_outside:g}); "
           f"inside the emulated quad: PSNR min {pe.min():.2f} / mean {pe[np.isfinite(pe)].mean():.2f} / "
           f"max {pe.max():.2f} dB (min {args.min_psnr_emulated:g}); mean error {me.max():.1f} max over frames "
           f"(limit {args.emulated_max_mean:g}); p99.9 error {max(e for _, e in inside_err):.0f} "
           f"(limit {args.emulated_max_err:g}).<br>"
           f"Columns: viewer | Unity | |difference| x4.</p>"]
    for n, p, po, err, em, pe_, pa, pb, d in rows:
        dpath = diff_dir / f"diff_{n:04d}.png"
        Image.fromarray(np.clip(d, 0, 255).astype(np.uint8)).save(dpath)
        bad = (p < args.min_psnr or po < args.min_psnr_outside or err > args.emulated_max_err
               or em > args.emulated_max_mean or pe_ < args.min_psnr_emulated)
        cls = "f" if bad else "ok"
        out.append(f"<div class='r{' bad' if bad else ''}'><b>#{n:04d}</b> "
                   f"<span class={cls}>{p:.2f} dB<br>outside {po:.2f} dB<br>quad {pe_:.2f} dB<br>quad mean err {em:.1f}, p99.9 {err:.0f}</span>"
                   f"<img src='{rel(pa)}'><img src='{rel(pb)}'><img src='{rel(dpath)}'></div>")
    report.write_text("\n".join(out), encoding="utf-8")

    print(f"frames {len(rows)}  PSNR min {vals.min():.2f}  mean {finite.mean():.2f}  max {vals.max():.2f}  "
          f"threshold {args.min_psnr:g}")
    print("worst: " + ", ".join(f"#{n}={p:.2f}" for n, p in worst))
    print(f"outside emulated quad: PSNR min {vo.min():.2f}  mean {vo_f.mean():.2f}")
    print(f"emulated quad: PSNR min {pe.min():.2f}  mean {pe[np.isfinite(pe)].mean():.2f}  max {pe.max():.2f}; "
          f"mean error max {me.max():.2f} (mean {me.mean():.2f}); "
          f"p99.9 error max {max(e for _, e in inside_err):.0f}")
    print(f"report: {args.out}")
    for label, bad in (("below --min-psnr", failed), ("below --min-psnr-outside", failed_out),
                       ("above --emulated-max-err", failed_err), ("above --emulated-max-mean", failed_mean),
                       ("below --min-psnr-emulated", failed_pe)):
        if bad:
            print(f"FAIL: {len(bad)} frame(s) {label}: {bad[:20]}", file=sys.stderr)
    return 1 if failed or failed_out or failed_err or failed_mean or failed_pe else 0


if __name__ == "__main__":
    sys.exit(main())
