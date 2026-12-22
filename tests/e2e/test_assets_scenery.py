"""Every scenery and ground object of the user's own YSFLIGHT files loads and renders."""
import tempfile
import unittest
from pathlib import Path

import harness


class Scenery(unittest.TestCase):
    def test_every_scenery(self):
        with harness.original_game() as game:
            names = game.names("scenery")
        self.assertTrue(names)

        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "a.png"
            for name in names:
                with self.subTest(scenery=name), harness.original_game() as game:
                    game.command("load-scenery", name)
                    game.step(5)
                    state = game.state()
                    self.assertEqual(state["scenery"]["name"], name)
                    self.assertGreater(state["scenery"]["starts"], 0)
                    self.assertEqual(len(game.names("starts")), state["scenery"]["starts"])
                    game.screenshot(path)
                    self.assertGreater(len(set(harness.read_png(path)[2])), 10)

    def test_every_ground_object(self):
        invisible = []
        with harness.original_game() as game, tempfile.TemporaryDirectory() as directory:
            before, after = Path(directory) / "before.png", Path(directory) / "after.png"
            game.set("settings.hud", False)
            game.set("aircraft.0.position", 0, -3000, 0)  # nothing but sky and ground around
            game.set("aircraft.0.visible", False)
            count = game.state()["counts"]["ground_objects"]

            def differs(name, zoom):
                game.set("camera.zoom", zoom)
                game.screenshot(before)
                self.assertEqual(game.command("spawn-ground", name, 0, -3000, 0)["index"], count, name)
                game.step()
                game.screenshot(after)
                game.command("remove-ground", count)
                return harness.difference(before, after) > 0

            for name in game.names("ground"):
                # near enough for a gun, or far enough for a ship
                if not differs(name, 3) and not differs(name, 50):
                    invisible.append(name)
        self.assertEqual(invisible, [])


harness.main()
