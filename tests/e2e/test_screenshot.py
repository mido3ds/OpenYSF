"""Pictures of the fixture data."""
import tempfile
import unittest
from pathlib import Path

import harness


class Screenshot(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def test_size_and_content(self):
        for size in ((320, 240), (333, 77)):
            with self.subTest(size=size), harness.fixture_game(size=size) as game:
                path = self.directory / "with space.png"
                game.step()
                reply = game.screenshot(path)
                self.assertEqual((reply["width"], reply["height"]), size)
                width, height, pixels = harness.read_png(path)
                self.assertEqual((width, height), size)
                self.assertGreater(len(set(pixels)), 10)  # sky, ground, plane, HUD

    def test_the_picture_is_the_right_way_up(self):
        with harness.fixture_game() as game:
            game.set("settings.hud", False)
            game.set("aircraft.0.visible", False)
            game.step()
            game.screenshot(self.directory / "a.png")
        width, height, pixels = harness.read_png(self.directory / "a.png")
        top, bottom = pixels[width // 2], pixels[(height - 1) * width + width // 2]
        self.assertEqual(max(top), top[2], "the sky is blue")
        self.assertEqual(max(bottom), bottom[1], "the ground is green")

    def test_shows_the_world_and_changes_nothing(self):
        visible, again, hidden, cockpit, debug = (self.directory / f"{i}.png" for i in range(5))
        with harness.fixture_game() as game:
            game.set("settings.hud", False)
            game.key("down", "K")  # turns the camera as time goes by
            game.step(5)
            before = game.state()
            game.screenshot(visible)
            game.screenshot(again)
            self.assertEqual(game.state(), before)

            game.set("aircraft.0.visible", False)
            game.screenshot(hidden)
            game.set("aircraft.0.visible", True)
            game.command("camera", "cockpit")
            game.screenshot(cockpit)
            game.set("settings.debug_ui", True)
            game.screenshot(debug)
        self.assertEqual(harness.difference(visible, again), 0)
        self.assertGreater(harness.difference(visible, hidden), 0.02)
        self.assertGreater(harness.difference(visible, cockpit), 0.02)
        self.assertGreater(harness.difference(cockpit, debug), 0.02)

    def test_others_are_not_cockpits(self):
        alone, together = self.directory / "alone.png", self.directory / "together.png"
        with harness.fixture_game() as game:
            game.set("settings.hud", False)
            game.set("aircraft.0.position", 0, -1000, 0)
            game.command("spawn", "TEST_PLANE")
            game.set("aircraft.1.position", 0, -1000, 60)  # ahead of the player
            game.command("camera", "cockpit")
            game.step()
            game.screenshot(together)
            game.set("aircraft.1.visible", False)
            game.screenshot(alone)
        width, height, pixels = harness.read_png(together)
        _, _, empty = harness.read_png(alone)
        changed = [i for i in range(len(pixels)) if pixels[i] != empty[i]]
        self.assertGreater(len(changed), 10, "the other aircraft isn't drawn")
        for i in changed:  # small, in the middle, as it's far
            self.assertLess(abs(i % width - width / 2), width / 4)
            self.assertLess(abs(i // width - height / 2), height / 4)


harness.main()
