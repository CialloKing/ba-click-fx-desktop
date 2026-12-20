"""Replay contracts without a browser, GPU or external reference checkout."""

import importlib
import json
from pathlib import Path
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
replay = importlib.import_module("compare-web-replay")
golden = replay.golden


class ReplayTests(unittest.TestCase):
    def setUp(self):
        self.frames = [
            dict(case=case, ageMs=age, viewport=replay.VIEWPORT, seed=replay.SEED,
                 sprites=[{"kind": "Triangle"}],
                 trail=dict(points=2, vertices=12) if case == "drag-trail"
                 else dict(points=0, vertices=0))
            for case, age in replay.CASES
        ]

    def load(self, frames):
        return replay.load_sdk("\n".join(map(json.dumps, frames)).encode("utf-8-sig"))

    def test_click_and_drag_share_age_but_not_identity(self):
        data = self.load(self.frames[::-1])
        self.assertEqual(11, len(data))
        self.assertEqual(0, data["click", 140]["trailPoints"])
        self.assertEqual(2, data["drag-trail", 140]["trailPoints"])

    def test_incomplete_duplicate_and_wrong_inputs(self):
        for frames in (self.frames[:-1], self.frames + self.frames[:1]):
            with self.assertRaises(ValueError):
                self.load(frames)
        for change in (dict(ageMs=140.0), dict(seed=1), dict(viewport=[1097, 1950]),
                       dict(sprites=[]), dict(sprites=[{"kind": "Other"}]),
                       dict(trail=dict(points=2, vertices=0))):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.load(self.frames[:-1] + [{**self.frames[-1], **change}])

    def test_native_pair_requires_matching_revision_and_case(self):
        roots = {"click": Path("a"), "drag-trail": Path("b")}
        for revision, case in (("other", "drag-trail"), ("abc", "click"), (2, "drag-trail")):
            manifests = [{"revision": "abc"}, {"case": {"name": case}, "revision": revision}]
            with mock.patch.object(golden, "_load_manifest", side_effect=manifests):
                with self.assertRaises(ValueError):
                    replay.native_revision(roots)

    def test_different_positions_report_distance_not_radial_error(self):
        left = golden._display_metrics(golden.Image8(2, 1, bytes([255, 0, 0, 0, 0, 0])))
        right = golden._display_metrics(golden.Image8(2, 1, bytes([0, 0, 0, 255, 0, 0])))
        delta = replay.differences(left, right)
        self.assertEqual(1, delta["centroidDistancePx"])
        self.assertEqual(0, delta["radialHistogramL1"])

    def test_trail_positive_signal_and_negative_delta(self):
        image = golden.Image8(2, 1, bytes([30, 0, 0, 5, 0, 0]))
        self.assertEqual(30, replay.trail_metrics(image, golden.Image8(2, 1, bytes(6)))["energy"])
        with self.assertRaises(ValueError):
            replay.trail_metrics(image, golden.Image8(2, 1, bytes([0, 0, 0, 6, 0, 0])))

    def test_only_sprite_counts_gate_replay(self):
        counts = self.load(self.frames)["click", 50]
        image = golden.Image8(1, 1, bytes([100, 0, 0]))
        with mock.patch.object(replay, "web_image", return_value=image):
            for triangles in (1, 2):
                web = dict(counts=dict(counts, triangle=triangles, trailPoints=1), png="")
                item = replay.compare_frame(None, {}, "click", 50, counts, web)
                self.assertEqual(triangles == 1, item["spriteCountsMatch"])
                self.assertNotIn("nativeDisplay", item)


if __name__ == "__main__":
    unittest.main()
