"""Every mission of the user's own YSFLIGHT files loads without anything unknown, runs, and can be saved and loaded."""
import tempfile
import unittest
from pathlib import Path

import harness

SECONDS = 60


class Missions(unittest.TestCase):
    def test_every_mission(self):
        with harness.original_game() as game:
            names = game.names("missions")
        self.assertTrue(names)

        for name in harness.shard(names):
            with self.subTest(mission=name), harness.original_game(timeout=250) as game, tempfile.TemporaryDirectory() as directory:
                game.command("load-mission", name)
                state = game.state()
                self.assertIsNotNone(state["player"])
                self.assertEqual(state["mission"]["time"], 0)
                aircraft, ground_objects = len(state["aircraft"]), state["counts"]["ground_objects"]

                path = Path(directory) / "saved.yfs"
                game.command("save-mission", path)
                game.step(SECONDS * 60)
                state = game.state()
                self.assertAlmostEqual(state["mission"]["time"], SECONDS, delta=0.1)
                for plane in state["aircraft"]:
                    self.assertTrue(all(abs(x) < 1e7 for x in plane["position"]), plane)

                game.command("load-mission", path)
                state = game.state()
                self.assertEqual((len(state["aircraft"]), state["counts"]["ground_objects"]), (aircraft, ground_objects))
                game.step(60)

                complaints = [line for line in game.log().splitlines() if ".yfs" in line and ("[warning]" in line or "[error]" in line)]
                self.assertEqual(complaints, [])


harness.main()
