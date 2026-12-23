"""Trees and villages in the running game: they are drawn, and aircraft crash into them."""
import shutil
import tempfile
import unittest
from pathlib import Path

import harness

# x and z of a wood and of villages, tests/unit/test_nature.cpp knows how they come there
FOREST = (5000, -10500)
VILLAGES = [(-1446, -7260), (3950, 2154)]


class Nature(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.assets = Path(cls.temporary.name) / "assets"
        shutil.copytree(harness.FIXTURES, cls.assets)
        shutil.copy(cls.assets / "nature/scenery_country.lst", cls.assets / "scenery")

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def game(self):
        game = harness.fixture_game(assets=self.assets)
        self.addCleanup(game.close)
        game.command("load-scenery", "TEST_COUNTRY")
        game.step()
        return game

    def look(self, game, x, altitude, z, pitch=0, **settings):
        """(width, height, pixels) of what an eye there sees to the north"""
        game.set("settings.hud", False)
        game.set("aircraft.0.visible", False)
        game.set("aircraft.0.position", x, -altitude, z)
        game.set("aircraft.0.attitude", 0, pitch, 0)
        game.set("aircraft.0.velocity", 0, 0, 0)
        game.command("camera", "cockpit")
        for path, value in settings.items():
            game.set(path.replace("__", "."), value)
        game.step()
        path = Path(self.temporary.name) / "picture.png"
        game.screenshot(path)
        return harness.read_png(path)

    def test_an_aircraft_crashes_into_the_wood(self):
        for altitude, crashes in ((60, False), (6, True)):
            game = self.game()
            game.set("aircraft.0.position", *FOREST[:1], -altitude, FOREST[1])
            game.set("aircraft.0.attitude", 0, 0, 0)
            game.set("aircraft.0.velocity", 0, 0, 100)
            game.step(60)
            damage = game.state()["aircraft"][0]["damage"]
            self.assertEqual(damage["destroyed"], crashes)
            if crashes:
                self.assertEqual(damage["cause"], "tree")

    def test_trees_at_all_levels_of_detail(self):
        """They stand at the same places, and a wood is darker and less even than a meadow."""
        game = self.game()
        pictures = []
        for detail in (0, 1, 2):
            _, _, pixels = self.look(game, FOREST[0], 60, FOREST[1], pitch=-30, settings__detail=detail)
            pictures.append(pixels[len(pixels) // 4:])
        _, _, meadow = self.look(game, -8000, 60, -8000, pitch=-30)
        meadow = meadow[len(meadow) // 4:]

        def spread(pixels):
            greens = [p[1] for p in pixels]
            middle = sum(greens) / len(greens)
            return middle, sum(abs(g - middle) for g in greens) / len(greens)

        for pixels in pictures:
            self.assertLess(spread(pixels)[0], spread(meadow)[0])
            self.assertGreater(spread(pixels)[1], 1.5 * spread(meadow)[1])
        for pixels in pictures[:2]:
            apart = sum(abs(a[1] - b[1]) for a, b in zip(pixels, pictures[2])) / len(pixels)
            self.assertLess(apart, 0.8 * spread(pictures[2])[1], "other trees")

    def test_villages_have_lit_windows_at_night(self):
        game = self.game()

        def lit(pixels):
            return sum(r > 120 and r > b + 25 for r, g, b in pixels)

        for x, z in VILLAGES:
            _, _, pixels = self.look(game, x, 70, z - 260, pitch=-15, environment__night=1)
            self.assertGreater(lit(pixels), 10)
        _, _, pixels = self.look(game, -8000, 70, -8000, pitch=-15)
        self.assertEqual(lit(pixels), 0)


if __name__ == "__main__":
    harness.main()
