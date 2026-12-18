#!/usr/bin/env python3
"""Tests of unity_frame_compare.py on synthetic frames: the --stats metrics and gates, and that the
stage 1 PSNR mode still runs. Run: python3 scripts/unity_frame_compare_test.py. Needs numpy and Pillow."""
import contextlib
import io
import sys
import tempfile
import unittest
import warnings
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import unity_frame_compare as ufc  # noqa: E402

BG = 0x28
SIZE = 64


def blank():
    return np.full((SIZE, SIZE, 3), BG, np.uint8)


def square(img, x0, y0, x1, y1, rgb):
    img[y0:y1, x0:x1] = rgb
    return img


def write(directory, frames):
    directory.mkdir(parents=True, exist_ok=True)
    for n, img in enumerate(frames):
        Image.fromarray(img).save(directory / f"fx_stand_{n:04d}.png")


class Metrics(unittest.TestCase):
    def test_coverage_threshold_is_six_steps(self):
        img = blank().astype(np.float64)
        img[0, 0] = (BG + 6, BG, BG)
        img[0, 1] = (BG, BG - 7, BG)
        m = ufc.coverage(img)
        self.assertFalse(m[0, 0])
        self.assertTrue(m[0, 1])
        self.assertEqual(int(m.sum()), 1)

    def test_iou(self):
        a = np.zeros((4, 4), bool)
        b = np.zeros((4, 4), bool)
        self.assertEqual(ufc.iou(a, b), 1.0)
        a[:, :2] = True
        b[:, 1:3] = True
        self.assertAlmostEqual(ufc.iou(a, b), 1 / 3)

    def test_grid_colour_skips_sparse_cells(self):
        a = square(blank(), 0, 0, 16, 16, (200, 100, 50)).astype(np.float64)
        b = square(blank(), 0, 0, 16, 16, (190, 100, 50)).astype(np.float64)
        # A lone pixel in another cell, far off in colour, has no mean worth comparing.
        a[40, 40] = (255, 255, 255)
        worst, cells = ufc.grid_color(a, b, ufc.coverage(a), ufc.coverage(b))
        self.assertEqual(cells, 1)
        self.assertAlmostEqual(worst, 10.0)

    def test_grid_colour_averages_each_side_over_its_own_coverage(self):
        # Same colour, different spots in one cell: no colour difference (the IoU sees the spots).
        a = square(blank(), 0, 0, 8, 8, (200, 100, 50)).astype(np.float64)
        b = square(blank(), 8, 8, 16, 16, (200, 100, 50)).astype(np.float64)
        worst, cells = ufc.grid_color(a, b, ufc.coverage(a), ufc.coverage(b))
        self.assertEqual(cells, 1)
        self.assertAlmostEqual(worst, 0.0)
        # A cell one side leaves empty is skipped rather than compared against the background.
        worst, cells = ufc.grid_color(a, blank().astype(np.float64), ufc.coverage(a), ufc.coverage(blank()))
        self.assertEqual(cells, 0)

    def test_pooled_colour_and_histogram(self):
        a = square(blank(), 0, 0, 16, 16, (250, 250, 250)).astype(np.float64)
        b = square(blank(), 0, 0, 16, 16, (100, 100, 100)).astype(np.float64)
        c = square(blank(), 30, 30, 50, 50, (250, 250, 250)).astype(np.float64)
        sa, sb, sc = (ufc.summary(x, ufc.coverage(x)) for x in (a, b, c))
        empty = ufc.summary(blank().astype(np.float64), ufc.coverage(blank()))
        self.assertAlmostEqual(ufc.pooled_color(sa, sc), 0.0)  # same colour elsewhere
        self.assertAlmostEqual(ufc.pooled_hist(sa, sc), 0.0)
        self.assertAlmostEqual(ufc.pooled_color(sa, sb), 150.0)
        self.assertAlmostEqual(ufc.pooled_hist(sa, sb), 2.0)
        self.assertEqual(ufc.pooled_color(empty, empty), 0.0)
        self.assertEqual(ufc.pooled_hist(empty, empty), 0.0)
        self.assertEqual(ufc.pooled_color(sa, empty), 255.0)
        self.assertEqual(ufc.pooled_hist(sa, empty), 2.0)

    def test_pool_adds_up_the_window(self):
        red = square(blank(), 0, 0, 10, 10, (255, 0, 0)).astype(np.float64)
        green = square(blank(), 0, 0, 10, 10, (0, 255, 0)).astype(np.float64)
        sums = [ufc.summary(x, ufc.coverage(x)) for x in (red, green, red, green)]
        p = ufc.pool(sums, 1, 1)  # frames 0-2: two red, one green
        self.assertEqual(p["n"], 300)
        np.testing.assert_allclose(ufc.mean_color(p), [170, 85, 0])
        self.assertEqual(ufc.pool(sums, 0, 1)["n"], 200)  # clipped at the start
        # A red frame and a green frame differ alone but agree pooled over both.
        alone = ufc.pooled_color(ufc.pool(sums, 0, 0), ufc.pool(sums, 1, 0))
        pooled = ufc.pooled_color(ufc.pool(sums[:2], 0, 1), ufc.pool(sums[2:], 0, 1))
        self.assertEqual(alone, 255.0)
        self.assertEqual(pooled, 0.0)

    def test_best_shift_finds_a_lagging_capture(self):
        def spot(n):
            m = np.zeros((SIZE, SIZE), bool)
            m[:, n * 4:n * 4 + 4] = True
            return m
        viewer = [spot(n) for n in range(12)]
        unity = [spot(max(0, n - 3)) for n in range(12)]  # three frames late
        k, best, zero = ufc.best_shift(viewer, unity, max_shift=5)
        self.assertEqual(k, 3)
        self.assertAlmostEqual(best, 1.0)
        self.assertLess(zero, 0.1)
        self.assertEqual(ufc.best_shift(viewer, viewer, max_shift=5)[0], 0)

    def test_calibration_hint_clamps_and_refuses_useless_gates(self):
        good = ufc.calibration_hint(0.8, 20.0, 0.3)
        self.assertEqual(good, ["--min-iou 0.750", "--max-color 25.0", "--max-hist 0.375"])
        # Ivan's first run: IoU 0 at frame 0, colour 212.7, histogram 1.683.
        bad = ufc.calibration_hint(0.0, 212.67, 1.683)
        self.assertTrue(all("none proposed" in line for line in bad), bad)
        self.assertIn("0.000", bad[0])
        self.assertIn("255.0", bad[1])  # clamped, not 265.8
        self.assertIn("2.000", bad[2])  # clamped, not 2.104
        near = ufc.calibration_hint(0.37, 100.0, 0.79)
        self.assertEqual(near, ["--min-iou 0.213", "--max-color 125.0", "--max-hist 0.988"])


class StatsMain(unittest.TestCase):
    def run_stats(self, viewer, unity, *extra):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write(root / "v", viewer)
            write(root / "u", unity)
            out = root / "report.html"
            err = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
                code = ufc.stats_main(["--stats", "--viewer", str(root / "v"), "--unity", str(root / "u"),
                                       "--out", str(out), *extra])
            report = out.read_text(encoding="utf-8") if out.exists() else ""
            masks = sorted(p.name for p in (root / "report_masks").glob("*.png")) if out.exists() else []
            return code, err.getvalue(), report, masks

    def test_identical_frames_pass_and_report(self):
        frames = [blank(), square(blank(), 10, 10, 30, 30, (220, 120, 40))]
        code, err, report, masks = self.run_stats(frames, frames)
        self.assertEqual(code, 0, err)
        self.assertIn("IoU 1.000", report)
        self.assertEqual(masks, ["mask_0000.png", "mask_0001.png"])

    def test_particles_elsewhere_fail_iou(self):
        code, err, _, _ = self.run_stats([square(blank(), 0, 0, 20, 20, (220, 220, 220))],
                                         [square(blank(), 40, 40, 60, 60, (220, 220, 220))])
        self.assertEqual(code, 1)
        self.assertIn("below --min-iou", err)

    def test_colour_and_histogram_gates(self):
        v = [square(blank(), 0, 0, 32, 32, (240, 240, 240))]
        u = [square(blank(), 0, 0, 32, 32, (120, 120, 120))]
        code, err, _, _ = self.run_stats(v, u)
        self.assertEqual(code, 1)
        self.assertIn("above --max-color", err)
        self.assertIn("above --max-hist", err)
        code, err, _, _ = self.run_stats(v, u, "--max-color", "200", "--max-hist", "2")
        self.assertEqual(code, 0, err)

    def test_window_pools_neighbouring_frames(self):
        red, green = (255, 0, 0), (0, 255, 0)
        v = [square(blank(), 0, 0, 20, 20, c) for c in (red, green, red, green)]
        u = [square(blank(), 0, 0, 20, 20, c) for c in (green, red, green, red)]
        code, err, _, _ = self.run_stats(v, u, "--window", "0")
        self.assertEqual(code, 1)
        self.assertIn("above --max-color", err)
        code, err, _, _ = self.run_stats(v, u, "--window", "5")
        self.assertEqual(code, 0, err)

    def test_report_shows_the_alignment(self):
        frames = [blank(), square(blank(), 10, 10, 30, 30, (220, 120, 40))]
        code, err, report, _ = self.run_stats(frames, frames)
        self.assertEqual(code, 0, err)
        self.assertIn("Alignment: no frame offset", report)

    def test_nothing_on_screen_is_an_error(self):
        code, err, _, _ = self.run_stats([blank()], [blank()])
        self.assertEqual(code, 1)
        self.assertIn("no particles", err)

    def test_frame_sets_must_match(self):
        code, err, _, _ = self.run_stats([blank(), blank()], [blank()])
        self.assertEqual(code, 1)
        self.assertIn("frame sets differ", err)


class Psnr(unittest.TestCase):
    def test_stage1_mode_still_runs(self):
        # Three separate quads, as CompareEffect shows; identical frames pass every gate.
        img = blank()
        for x0 in (4, 26, 48):
            square(img, x0, 20, x0 + 12, 44, (180, 90, 60))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write(root / "v", [img])
            write(root / "u", [img])
            argv = sys.argv
            sys.argv = ["unity_frame_compare.py", "--viewer", str(root / "v"), "--unity", str(root / "u"),
                        "--out", str(root / "r.html")]
            try:
                # Identical frames make every PSNR infinite: numpy warns on the means of no finite value.
                with contextlib.redirect_stdout(io.StringIO()), warnings.catch_warnings():
                    warnings.simplefilter("ignore", RuntimeWarning)
                    self.assertEqual(ufc.main(), 0)
            finally:
                sys.argv = argv


if __name__ == "__main__":
    unittest.main()
