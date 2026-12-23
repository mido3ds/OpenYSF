"""Views by the keys of the manual, in the real game."""
import tempfile
import unittest
from pathlib import Path

import harness


class Views(unittest.TestCase):
    def setUp(self):
        self.game = harness.fixture_game()
        self.addCleanup(self.game.close)
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def press(self, *keys):
        for key in keys:
            self.game.key("press", key)
            self.game.step()
        return self.game.state()["camera"]

    def screenshot(self, name):
        path = self.directory / f"{name}.png"
        self.game.screenshot(path)
        return harness.read_png(path)

    def test_sub_window(self):
        self.assertEqual(self.press("F2")["sub_window"], "closed")
        without = self.screenshot("without")

        # number keys belong to the menu as long as it's open, 1 is the bomb bay otherwise
        self.press("o")
        menu = self.screenshot("menu")
        self.assertNotEqual(menu, without)
        camera = self.press("5")
        self.assertEqual((camera["mode"], camera["sub_window"]), ("chase", "tower"))
        self.assertEqual(self.press("F1")["sub_window"], "tower")
        self.press("F2")

        width, height, pixels = self.screenshot("with")
        differences = [(i % width, i // width) for i, (a, b) in enumerate(zip(pixels, without[2])) if a != b]
        self.assertGreater(len(differences), width * height / 9 * 0.5)
        self.assertGreater(min(x for x, _ in differences), width * 0.6)  # the rest is the same
        self.assertGreater(min(y for _, y in differences), height * 0.6)
        self.assertGreater(len({pixels[y * width + x] for x, y in differences}), 5)  # and there is something in it

        # the HUD is above it, else nobody sees if the gear is out
        self.press("F1")
        self.game.set("settings.hud", False)
        no_hud = self.screenshot("no_hud")[2]
        self.game.set("settings.hud", True)
        hud = self.screenshot("hud")[2]
        corner = [hud[y * width + x] != no_hud[y * width + x] for y in range(height * 2 // 3, height) for x in range(width * 2 // 3, width)]
        self.assertGreater(sum(corner), 50)
        self.press("F2")

        # Escape closes a menu and doesn't count for quitting, digits work in a pause and on the keypad
        self.press("o", "Escape", "Escape")
        self.assertEqual(self.game.state()["menu"]["rows"], [])
        self.game.set("sim.paused", True)
        self.assertEqual(self.press("o", "Keypad 2")["sub_window"], "chase")
        self.game.set("sim.paused", False)
        self.assertEqual(self.press("o", "0")["sub_window"], "closed")
        self.assertEqual(self.screenshot("after"), without)

    def test_observer(self):
        camera = self.press("F8", "F10")
        self.assertEqual(camera["mode"], "observer")

        def stick():
            controls = self.game.state()["aircraft"][0]["controls"]
            return controls["aileron"], controls["elevator"]

        before = stick()
        self.game.key("down", "SPACE")
        self.game.step(30)
        self.game.key("up", "SPACE")
        moved = self.press()
        self.assertGreater(sum((a - b) ** 2 for a, b in zip(camera["position"], moved["position"])) ** 0.5, 5)

        self.game.command("mouse", "move", 200, 0)
        self.game.step()
        turned = self.press()
        self.assertEqual(turned["position"], moved["position"])
        self.assertNotEqual(turned["target"], moved["target"])
        self.assertEqual(stick(), before)


if __name__ == "__main__":
    harness.main()
