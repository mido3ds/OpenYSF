"""Orders to pilots by commands, and by the menus that the player opens with Backspace and Enter."""
import math
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Pilots(unittest.TestCase):
    """The made up airfield of tests/fixtures/pilots"""

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.assets = Path(directory.name) / "assets"
        shutil.copytree(harness.FIXTURES, self.assets)
        shutil.copytree(harness.FIXTURES / "systems/aircraft", self.assets / "aircraft", dirs_exist_ok=True)
        shutil.copy(self.assets / "pilots/scenery_airfield.lst", self.assets / "scenery")
        shutil.copy(self.assets / "pilots/ground_airfield.lst", self.assets / "ground")
        self.game = harness.fixture_game(assets=self.assets)
        self.addCleanup(self.game.close)
        self.game.command("set", "settings.traffic", 0)
        self.game.command("load-scenery", "TEST_AIRFIELD")
        self.game.step()
        self.assertEqual(self.game.state()["realistic"], harness.REALISTIC == "1")

    def put(self, index, x, altitude, z, heading, speed):
        turned = math.radians(heading)
        for name, values in (
            ("position", (x, -altitude, z)),
            ("velocity", (speed * math.sin(turned), 0, speed * math.cos(turned))),
            ("attitude", (heading, 0, 0)),
            ("angular_velocity", (0, 0, 0)),
            ("gear", (0,)),
            ("engine_speed", (0.6,)),
        ):
            self.game.set(f"aircraft.{index}.{name}", *values)
        self.game.step()

    def aircraft(self, index=0):
        return self.game.state()["aircraft"][index]

    def press(self, key):
        self.game.key("press", key)
        self.game.step()
        return self.game.state()["menu"]


class Commands(Pilots):
    def test_runways_and_ground_objects(self):
        runways = self.game.command("runways")["runways"]
        self.assertEqual([runway["name"] for runway in runways if runway["name"]], ["TEST_ILS", "TEST_SHIP"])
        ground_objs = {ground_obj["name"]: ground_obj for ground_obj in self.game.command("ground-objects")["ground_objects"]}
        self.assertEqual(ground_objs["TEST_TRUCK"]["iff"], 1)
        self.assertEqual(ground_objs["TEST_TRUCK"]["path_points"], 4)

    def test_orders(self):
        self.put(0, -8000, 1500, 0, 0, 140)
        self.game.command("pilot", 0, "heading", "heading=90", "altitude=1600")
        self.game.step(60 * 60)
        plane = self.aircraft()
        self.assertEqual(plane["pilot"]["task"], "heading")
        self.assertAlmostEqual(plane["attitude"]["heading"], 90, delta=2)
        self.assertAlmostEqual(-plane["position"][1], 1600, delta=20)

        self.game.command("pilot", 0, "none")
        self.assertEqual(self.aircraft()["pilot"]["task"], "none")
        for wrong in (("9", "circle"), ("0", "nonsense"), ("0", "circle", "nonsense=1"), ("0", "circle", "altitude=high"),
                      ("0", "formation", "aircraft=9"), ("0", "ground-attack", "ground=99")):
            with self.assertRaises(harness.CommandError, msg=wrong):
                self.game.command("pilot", *wrong)

    def test_traffic(self):
        self.game.command("set", "settings.traffic", 1)
        self.game.command("load-scenery", "TEST_AIRFIELD")
        self.game.step(2)
        traffic = self.aircraft(1)
        self.assertTrue(traffic["is_traffic"])
        self.assertEqual(traffic["pilot"]["task"], "route")
        self.game.step(60 * 20)
        self.assertEqual(self.aircraft(1)["pilot"]["phase"], "taxi out")


class Menus(Pilots):
    def test_autopilot_lands(self):
        self.put(0, 0, 500, -11000, 0, 110)
        self.assertEqual(self.press("Backspace")["title"], "AUTOPILOT")
        self.assertEqual(self.press("Backspace")["title"], "")
        self.press("Backspace")
        self.assertEqual(self.press("3")["title"], "")
        self.assertEqual(self.game.state()["instruments"]["messages"], ["AUTOPILOT: LANDING"])
        self.assertEqual(self.aircraft()["pilot"]["task"], "land")
        for _ in range(30):
            self.game.step(600)
            if self.aircraft()["pilot"]["task"] == "none":
                break
        plane = self.aircraft()
        self.assertTrue(plane["on_ground"])
        self.assertLess(math.hypot(*plane["velocity"]), 1)
        self.assertLess(abs(plane["position"][0]), 10)
        self.assertLess(abs(plane["position"][2]), 1600)

    def test_stick_disengages(self):
        self.put(0, -8000, 1500, 0, 0, 140)
        self.press("Backspace")
        self.press("1")
        self.assertEqual(self.aircraft()["pilot"]["task"], "circle")
        self.press("Left")
        self.assertEqual(self.aircraft()["pilot"]["task"], "none")

    def test_digits_belong_to_the_menu(self):
        """1 is the bomb bay when there is no menu"""
        index = self.game.command("spawn", "TEST_SYSTEMS")["index"]
        self.game.command("player", index)
        self.game.step(2)
        self.press("Backspace")
        self.press("1")
        self.assertEqual(self.aircraft(index)["controls"]["bomb_bay"]["command"], 0)
        self.assertEqual(self.game.state()["instruments"]["messages"], ["AUTOPILOT: CIRCLE"])
        self.press("1")
        self.assertEqual(self.aircraft(index)["controls"]["bomb_bay"]["command"], 1)

    def test_radio(self):
        wingman = self.game.command("spawn", "TEST_PLANE")["index"]
        self.game.step(2)
        self.put(0, -8000, 1500, 0, 0, 140)
        self.put(wingman, -8200, 1500, -400, 0, 140)
        self.assertEqual(self.press("Return")["rows"], ["1 TEST_PLANE 7 O'CLOCK 0.2NM"])
        self.assertEqual(len(self.press("1")["rows"]), 6)
        self.press("4")
        self.assertEqual(self.aircraft(wingman)["pilot"]["task"], "formation")
        self.assertEqual(self.press("Return")["title"], "RADIO: TO")
        self.assertEqual(self.press("Return")["title"], "")


if __name__ == "__main__":
    harness.main()
