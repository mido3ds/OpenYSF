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
        with harness.original_game() as game:
            count = game.state()["counts"]["ground_objects"]
            for i, name in enumerate(game.names("ground")):
                self.assertEqual(game.command("spawn-ground", name, 0, 0, 100)["index"], count + i, name)
                game.step()
            with tempfile.TemporaryDirectory() as directory:
                game.screenshot(Path(directory) / "a.png")


harness.main()
