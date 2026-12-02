# SPDX-License-Identifier: AGPL-3.0-only
import unittest
from audit_scanout import audit


def sample(uptime, missed=0, peak=12.0, scene="game"):
    return (f"I ({uptime}) apotris: Frame submission {scene} 57.24 fps, panel 57.24 Hz, "
            f"{missed} missed scans, raster 7.1 ms, max {peak} ms")


class ScanoutAudit(unittest.TestCase):
    def test_normal_scene_change(self):
        logs = ["I (100) apotris: Presenting game (1280x720 scanout)", sample(5120),
                sample(10140), "I (10200) apotris: Presenting title (1280x720 scanout)",
                sample(15220, scene="title"), "I (20300) apotris: Presenting game (1280x720 scanout)",
                sample(25320)]
        result = audit(logs, 15, 57.24)
        self.assertEqual(result["status"], "pass")
        self.assertAlmostEqual(result["game_seconds"], 15.06)
        self.assertEqual(result["game_windows"], 3)

    def test_bad_frame_gap_reset_and_insufficient_duration(self):
        logs = [sample(1000), sample(11500, missed=1, peak=19.5),
                "I (20) tab5tris: Tab5tris 0.4.0 / native Apotris", sample(6000)]
        result = audit(logs, 30, 57.24)
        self.assertEqual(result["status"], "fail")
        failures = "\n".join(result["failures"])
        for error in ("10500 ms between", "exceeded", "restarted", "went backwards", "1 missed scans", "30 s"):
            self.assertIn(error, failures)

    def test_disconnect_and_empty_log(self):
        result = audit(["[soak] serial disconnected"], 0, None)
        self.assertEqual(result["status"], "fail")
        self.assertEqual(len(result["failures"]), 2)


if __name__ == "__main__":
    unittest.main()
