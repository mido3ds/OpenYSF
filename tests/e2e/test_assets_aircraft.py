"""Every aircraft of the user's own YSFLIGHT files loads, simulates and renders. Runs as many shards."""
import math
import tempfile
import unittest
from pathlib import Path

import harness


class Aircraft(unittest.TestCase):
    def test_every_aircraft(self):
        with harness.original_game() as game:
            names = game.names("aircraft")
        self.assertTrue(names)

        with tempfile.TemporaryDirectory() as directory:
            for name in harness.shard(names):
                # a game for each, so that a crash of one doesn't hide the others
                with self.subTest(aircraft=name), harness.original_game() as game:
                    self.check(game, name, Path(directory))

    def assertFinite(self, aircraft):
        for number in (*aircraft["position"], *aircraft["velocity"], *aircraft["attitude"].values(),
                       aircraft["fuel"], aircraft["g"], aircraft["aoa"]):
            self.assertTrue(isinstance(number, (int, float)) and math.isfinite(number), aircraft)

    def check(self, game, name, directory):
        index = game.command("spawn", name)["index"]
        game.command("player", index)

        # parks with its brakes on
        parked = game.state()["aircraft"][index]
        game.step(120)
        aircraft = game.state()["aircraft"][index]
        self.assertFinite(aircraft)
        self.assertTrue(aircraft["on_ground"], aircraft)
        self.assertAlmostEqual(aircraft["g"], 1, places=2)
        self.assertEqual(aircraft["velocity"], [0, 0, 0])
        for axis in range(3):
            self.assertAlmostEqual(aircraft["position"][axis], parked["position"][axis], delta=0.1)

        game.set(f"aircraft.{index}.position", 0, -3000, 0)  # nothing but sky and ground around
        game.set(f"aircraft.{index}.velocity", 0, 0, 100)
        game.set("settings.hud", False)
        game.step(5)
        game.screenshot(directory / "visible.png")

        aircraft = game.state()["aircraft"][index]
        self.assertEqual(aircraft["name"], name)
        self.assertFinite(aircraft)
        self.assertGreater(aircraft["airspeed"], 1)
        self.assertGreater(aircraft["fuel"], 0)

        game.set(f"aircraft.{index}.visible", False)
        game.screenshot(directory / "hidden.png")
        self.assertGreater(harness.difference(directory / "visible.png", directory / "hidden.png"), 0.005, "the aircraft isn't drawn")

        game.set(f"aircraft.{index}.visible", True)
        game.command("camera", "cockpit")
        game.screenshot(directory / "cockpit.png")
        game.command("remove", index)
        game.step(5)


harness.main()
