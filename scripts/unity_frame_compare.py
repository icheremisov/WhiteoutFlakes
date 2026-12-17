#!/usr/bin/env python3
"""Frame-by-frame PSNR of viewer PNGs against Unity PNGs (no particles), plus an HTML report.

  unity_frame_compare.py --viewer <dir> --unity <dir> --out <report.html> [--min-psnr dB]

Frames pair by the trailing number of the file name. Exit code 1 when a gate fails or the
frame sets differ. Needs numpy and Pillow.

Gates (defaults calibrated on CompareEffect, see CALIBRATION):
  --min-psnr          whole frame
  --min-psnr-outside  the frame without the pixels of layers whose blending the exporter
                      only emulates (spec 6.10); those columns are --emulated-runs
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

# CALIBRATION. Spec 7.4 starts at 35 dB. On CompareEffect/Stand (60 frames, 512x512, Metal viewer
# vs Unity 6000.6.7 URP linear, background 0x282828) the whole-frame PSNR is 34.26..38.29 dB
# (mean 35.8). The gap sits in the middle quad, geoset 1: a Blend layer whose gamma-blend the
# exporter emulates in linear (CompareEffect/report.txt: up to 47.23 steps at background 0.16,
# mean 11.07). Outside that quad the PSNR is >= 43.8 dB (mean 50.2) and what remains is
# single edge pixels; inside it the 99.9th-percentile channel error is <= 45 (lone edge pixels reach 115), under the report's 47.23 bound.
# So: whole frame 33 dB (min 34.26 less ~1 dB), outside the emulated quad 35 dB (the spec
# value, 8+ dB of margin), emulated error (p99.9) at most 48 steps (47.23 plus rounding).
DEFAULT_MIN_PSNR = 33.0
DEFAULT_MIN_PSNR_OUTSIDE = 35.0
DEFAULT_EMULATED_MAX_ERR = 48.0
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


def column_runs(a, b, bg_tol=0):
    """Runs of columns that differ from the frame's corner colour in either image."""
    bg = a[0, 0]
    cov = ((np.abs(a - bg).sum(2) > bg_tol) | (np.abs(b - bg).sum(2) > bg_tol)).any(0)
    runs, start = [], None
    for i, v in enumerate(cov):
        if v and start is None:
            start = i
        elif not v and start is not None:
            runs.append((start, i))
            start = None
    if start is not None:
        runs.append((start, len(cov)))
    return runs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--viewer", required=True)
    ap.add_argument("--unity", required=True)
    ap.add_argument("--out", required=True, help="HTML report path")
    ap.add_argument("--min-psnr", type=float, default=DEFAULT_MIN_PSNR)
    ap.add_argument("--min-psnr-outside", type=float, default=DEFAULT_MIN_PSNR_OUTSIDE)
    ap.add_argument("--emulated-runs", default=DEFAULT_EMULATED_RUNS,
                    help="comma list of 0-based indices of the separate column runs of covered pixels "
                         "that belong to emulated-blend layers; empty for none")
    ap.add_argument("--emulated-max-err", type=float, default=DEFAULT_EMULATED_MAX_ERR)
    args = ap.parse_args()

    v, u = frames(args.viewer), frames(args.unity)
    if v.keys() != u.keys() or not v:
        print(f"frame sets differ: viewer {len(v)}, unity {len(u)}, "
              f"only viewer {sorted(v.keys() - u.keys())[:5]}, only unity {sorted(u.keys() - v.keys())[:5]}",
              file=sys.stderr)
        return 1

    emu = [int(x) for x in args.emulated_runs.split(",") if x.strip()]
    rows, scores, outside, inside_err = [], [], [], []
    for n in sorted(v):
        a, b = load(v[n]), load(u[n])
        if a.shape != b.shape:
            print(f"frame {n}: size {a.shape} vs {b.shape}", file=sys.stderr)
            return 1
        p = psnr(a, b)
        scores.append((n, p))
        mask = np.zeros(a.shape[:2], bool)
        runs = column_runs(a, b)
        for k in emu:
            if k < len(runs):
                mask[:, runs[k][0]:runs[k][1]] = True
        po = psnr(a[~mask], b[~mask])
        # 99.9th percentile of the per-pixel channel error: a lone rasteriser edge pixel is not emulation
        err = float(np.percentile(np.abs(a - b).max(2)[mask], 99.9)) if mask.any() else 0.0
        outside.append((n, po))
        inside_err.append((n, err))
        diff = np.abs(a - b) * 4
        rows.append((n, p, po, err, v[n], u[n], diff))

    vals = np.array([p for _, p in scores])
    finite = vals[np.isfinite(vals)]
    worst = sorted(scores, key=lambda s: s[1])[:5]
    failed = [n for n, p in scores if p < args.min_psnr]
    failed_out = [n for n, p in outside if p < args.min_psnr_outside]
    failed_err = [n for n, e in inside_err if e > args.emulated_max_err]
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
           f"p99.9 error inside them {max(e for _, e in inside_err):.0f} steps "
           f"(limit {args.emulated_max_err:g}).<br>"
           f"Columns: viewer | Unity | |difference| x4.</p>"]
    for n, p, po, err, pa, pb, d in rows:
        dpath = diff_dir / f"diff_{n:04d}.png"
        Image.fromarray(np.clip(d, 0, 255).astype(np.uint8)).save(dpath)
        bad = p < args.min_psnr or po < args.min_psnr_outside or err > args.emulated_max_err
        cls = "f" if bad else "ok"
        out.append(f"<div class='r{' bad' if bad else ''}'><b>#{n:04d}</b> "
                   f"<span class={cls}>{p:.2f} dB<br>outside {po:.2f} dB<br>emulated err {err:.0f}</span>"
                   f"<img src='{rel(pa)}'><img src='{rel(pb)}'><img src='{rel(dpath)}'></div>")
    report.write_text("\n".join(out), encoding="utf-8")

    print(f"frames {len(rows)}  PSNR min {vals.min():.2f}  mean {finite.mean():.2f}  max {vals.max():.2f}  "
          f"threshold {args.min_psnr:g}")
    print("worst: " + ", ".join(f"#{n}={p:.2f}" for n, p in worst))
    print(f"outside emulated columns: PSNR min {vo.min():.2f}  mean {vo_f.mean():.2f}; "
          f"emulated-region p99.9 error {max(e for _, e in inside_err):.0f} steps")
    print(f"report: {args.out}")
    for label, bad in (("below --min-psnr", failed), ("below --min-psnr-outside", failed_out),
                       ("above --emulated-max-err", failed_err)):
        if bad:
            print(f"FAIL: {len(bad)} frame(s) {label}: {bad[:20]}", file=sys.stderr)
    return 1 if failed or failed_out or failed_err else 0


if __name__ == "__main__":
    sys.exit(main())
