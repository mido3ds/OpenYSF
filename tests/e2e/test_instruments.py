"""HUD, instrument panel, navigation and radar, with the keys and pictures that the player has."""
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Instruments(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.assets = Path(directory.name) / "assets"
        shutil.copytree(harness.FIXTURES, cls.assets)
        for name, place in (("ground_nav.lst", "ground"), ("aircraft_panel.lst", "aircraft"), ("scenery_nav.lst", "scenery")):
            shutil.copy(cls.assets / "instruments" / name, cls.assets / place)
        cls.pictures = Path(directory.name)

    def start(self, aircraft="TEST_PLANE", **kwargs):
        """it flies to the north, 300 m high, in a scenery with stations"""
        game = harness.fixture_game(assets=self.assets, **kwargs)
        self.addCleanup(game.close)
        game.command("load-scenery", "TEST_NAV")
        index = game.command("spawn", aircraft, "FLYING")["index"]
        game.command("player", index)
        game.command("remove", 0)
        game.command("camera", "cockpit")
        game.step()
        return game

    def press(self, game, *names):
        for name in names:
            game.key("press", name)
            game.step(2)  # one with the key and one without

    def picture(self, game, name="a"):
        path = self.pictures / f"{name}.png"
        game.screenshot(path)
        return path

    def test_navigation_by_keys(self):
        game = self.start()

        def instruments():
            return game.state()["instruments"]

        def menu():
            shown = game.state()["menu"]
            return [shown["title"], *shown["rows"]] if shown["rows"] else []

        self.assertEqual((menu(), instruments()["nav1"]["station"]), ([], None))
        self.press(game, "L")
        self.assertEqual(menu(), ["NAV1", "1 RUNWAY ILS 5NM", "2 EAST VORDME 8NM", "3 NORTH VOR 11NM", "0 NONE"])
        self.press(game, "3")  # the radar has this key too, but not now
        self.assertEqual((menu(), instruments()["nav1"]["station"]), ([], "NORTH"))
        self.assertEqual(instruments()["radar_range"], 0)

        # it's right ahead, and magnetic north 10 degrees to the right
        nav = instruments()["nav1"]
        self.assertTrue(nav["received"] and nav["to"])
        self.assertAlmostEqual(nav["bearing"], 0, delta=0.1)
        self.assertAlmostEqual(nav["deviation"], -1, delta=0.01)
        for _ in range(3):
            self.press(game, "7")
        self.assertEqual(instruments()["nav1"]["obs"], 357)
        self.assertAlmostEqual(instruments()["nav1"]["deviation"], -0.7, delta=0.05)
        self.press(game, "8")
        self.assertEqual(instruments()["nav1"]["obs"], 358)

        # NAV2: the ILS, that has its own course
        self.press(game, "L", "L", "1")
        nav = instruments()["nav2"]
        self.assertEqual((nav["station"], nav["received"]), ("RUNWAY", True))
        self.assertAlmostEqual(nav["deviation"], 0, delta=0.1)
        self.assertIsNone(nav["glide_slope"])
        self.assertAlmostEqual(nav["distance"], 9900 / 1852, delta=0.2)

        self.press(game, "L", "L", "L", "1")
        self.assertAlmostEqual(instruments()["adf"]["bearing"], 90, delta=1)
        self.press(game, "L", "L", "L", "L", "8", "L")
        self.assertEqual((instruments()["heading_bug"], menu()), (1, []))

    def test_values(self):
        game = self.start()
        aircraft, shown = game.state()["aircraft"][0], game.state()["instruments"]
        self.assertAlmostEqual(shown["altitude_ft"], (100 - aircraft["position"][1]) / 0.3048, delta=1)  # BASEELV 100 m
        self.assertAlmostEqual(shown["heading"], 350, delta=0.5)  # MAGVAR 10
        self.assertAlmostEqual(shown["airspeed_kt"], 100 * 3600 / 1852, delta=5)
        self.assertAlmostEqual(shown["mach"], 100 / 339, delta=0.01)
        game.set("aircraft.0.position", 0, -5000, 0)
        indicated = game.state()["instruments"]["airspeed_kt"]
        game.set("settings.indicated_airspeed", False)
        self.assertGreater(game.state()["instruments"]["airspeed_kt"], indicated * 1.2)

    def test_radar_key(self):
        game = self.start()
        ranges = []
        for _ in range(4):
            self.press(game, "3")
            ranges.append(game.state()["instruments"]["radar_range"])
        self.assertEqual(ranges, [5, 10, 50, 0])

        dark = self.picture(game, "dark")
        self.press(game, "3", "3")
        self.assertGreater(harness.difference(dark, self.picture(game)), 0.005)
        contacts = game.state()["instruments"]["radar"]
        self.assertEqual([contact["is_aircraft"] for contact in contacts], [False, False])  # RUNWAY and EAST
        self.assertAlmostEqual(contacts[1]["right"] if contacts[1]["right"] > 1 else contacts[0]["right"], 15000 / 1852, delta=0.1)

    def test_hud_pictures(self):
        game = self.start()
        game.set("sim.paused", True)
        hud = self.picture(game, "hud")
        game.set("settings.hud", False)
        self.assertGreater(harness.difference(hud, self.picture(game)), 0.02)
        game.set("settings.hud", True)
        self.assertEqual(harness.difference(hud, self.picture(game)), 0)
        game.set("settings.hud_simple", True)
        self.assertGreater(harness.difference(hud, self.picture(game)), 0.02)
        game.set("settings.hud_simple", False)
        game.set("sim.paused", False)

        def bright_green():
            _, _, pixels = harness.read_png(self.picture(game))
            return sum(g > 200 and r < 120 and b < 120 for r, g, b in pixels)

        green = bright_green()
        self.assertGreater(green, 500)
        self.press(game, "9")
        self.assertEqual(game.state()["instruments"]["hud_color"], 1)
        self.assertLess(bright_green(), green / 10)
        self.press(game, "V")
        self.assertFalse(game.state()["instruments"]["velocity_vector"])

    def test_hud_outside(self):
        game = self.start()
        game.command("camera", "orbit")
        game.step()
        game.set("sim.paused", True)
        self.assertFalse(game.state()["instruments"]["hud_is_shown"])
        without = self.picture(game, "without")
        game.set("settings.hud_always", True)
        self.assertTrue(game.state()["instruments"]["hud_is_shown"])
        self.assertGreater(harness.difference(without, self.picture(game)), 0.02)

    def test_panel(self):
        game = self.start("TEST_PLANE_PANEL")
        game.set("sim.paused", True)
        shown = game.state()["instruments"]
        self.assertEqual((shown["panel_is_shown"], shown["hud_is_shown"]), (True, False))
        panel = self.picture(game, "panel")
        game.set("settings.instrument_panel", False)
        shown = game.state()["instruments"]
        self.assertEqual((shown["panel_is_shown"], shown["hud_is_shown"]), (False, True))
        self.assertGreater(harness.difference(panel, self.picture(game)), 0.05)

    def test_messages(self):
        game = self.start()
        game.command("message", "hello there")
        self.assertEqual(game.state()["instruments"]["messages"], ["hello there"])
        game.set("sim.paused", True)
        shown = self.picture(game, "shown")
        game.set("sim.paused", False)
        game.step(60 * 9)
        self.assertEqual(game.state()["instruments"]["messages"], [])
        self.assertTrue(shown.exists())

    def test_black_out(self):
        game = self.start()

        def brightest():
            return max(max(pixel) for pixel in harness.read_png(self.picture(game))[2])

        self.assertGreater(brightest(), 200)
        game.set("instruments.strain", 1)
        self.assertLess(brightest(), 10)
        game.step(60 * 6)
        self.assertEqual(game.state()["instruments"]["strain"], 0)
        self.assertGreater(brightest(), 200)

    def test_same_layout_at_every_size(self):
        parts = []
        for size in ((800, 600), (2400, 1800)):  # the second one as a high-DPI screen
            game = self.start(size=size)
            game.set("sim.paused", True)
            with_hud = self.picture(game, "with")
            game.set("settings.hud", False)
            parts.append(harness.difference(with_hud, self.picture(game)))
        self.assertGreater(parts[0], 0.03)
        self.assertAlmostEqual(parts[1] / parts[0], 1, delta=0.35)  # lines and letters are three times as wide


harness.main()
