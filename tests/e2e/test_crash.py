"""Damage, crashes and collisions, as scripts see them."""
import math
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Crash(unittest.TestCase):
    def setUp(self):
        self.game = harness.fixture_game()
        self.addCleanup(self.game.close)
        self.game.set("aircraft.0.wheel_brake", False)

    def plane(self, index=0):
        return self.game.state()["aircraft"][index]

    def fly(self, position, velocity, steps, index=0, gear=1):
        self.game.set(f"aircraft.{index}.position", *position)
        self.game.set(f"aircraft.{index}.velocity", *velocity)
        self.game.set(f"aircraft.{index}.attitude", 0, 0, 0)
        self.game.set(f"aircraft.{index}.gear", gear)
        self.game.step(steps)
        return self.plane(index)["damage"]

    def test_damage_command(self):
        whole = {"taken": 0, "strength": 10, "destroyed": False, "broken": "", "cause": "none"}
        self.assertEqual(self.plane()["damage"], whole)

        self.game.command("damage", 0, 4)
        self.assertEqual(self.plane()["damage"], {**whole, "taken": 4, "cause": "weapon"})
        self.game.command("damage", 0, 6)
        self.assertEqual(self.plane()["damage"], {**whole, "taken": 10, "destroyed": True, "cause": "weapon"})

        for args in ((), (0,), (9, 1), (0, "much"), (0, "nan"), (0, -1)):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                self.game.command("damage", *args)
        for args in ((), (9,), ("x",)):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                self.game.command("respawn", *args)

    def test_dive_into_the_ground(self):
        damage = self.fly((0, -60, 0), (0, 80, 100), 60)
        self.assertTrue(damage["destroyed"], damage)

        # what is left comes to rest on the ground and stays there, whatever the pilot does
        self.game.step(1200)
        wreck = self.plane()
        self.assertEqual(wreck["velocity"], [0, 0, 0])
        self.assertTrue(-5 < wreck["position"][1] < 5, wreck)
        self.game.key("down", "Q")
        self.game.step(300)
        self.assertEqual(self.plane()["position"], wreck["position"])

    def test_camera_circles_around_the_wreck(self):
        def camera():
            return self.game.state()["camera"]

        self.game.key("press", "F1")
        self.game.step()
        self.assertEqual(camera()["mode"], "cockpit")
        self.assertTrue(self.fly((0, -60, 0), (0, 80, 100), 60)["destroyed"])
        self.assertEqual(camera()["mode"], "fixed-angle")
        self.game.step(300)  # it lies still
        before = camera()["position"]
        self.game.step(300)
        moved = math.dist(before, camera()["position"])
        self.assertGreater(moved, 5)
        self.assertLess(math.dist(camera()["position"], self.plane()["position"]), 200)

        self.game.key("press", "Return")
        self.game.step(2)
        self.assertFalse(self.plane()["damage"]["destroyed"])
        self.assertEqual(camera()["mode"], "cockpit")

    def test_sea_swallows_a_wreck(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory) / "assets"
            shutil.copytree(harness.FIXTURES, assets)
            shutil.copy(assets / "nature/scenery_country.lst", assets / "scenery")
            self.game = harness.fixture_game(assets=assets)
            self.addCleanup(self.game.close)
            self.game.command("load-scenery", "TEST_COUNTRY")
            self.game.step()

            def contrast():  # between the wreck and the water around it, 0 to 255
                pictures = []
                for visible in (True, False):
                    self.game.set("aircraft.0.visible", visible)
                    self.game.screenshot(Path(directory) / "a.png")
                    pictures.append(harness.read_png(Path(directory) / "a.png")[2])
                self.game.set("aircraft.0.visible", True)
                return max(abs(a - b) for one, other in zip(*pictures) for a, b in zip(one, other))

            self.game.set("settings.hud", False)
            self.assertTrue(self.fly((-15000, -20, 0), (0, 40, 100), 45)["destroyed"])
            afloat = contrast()
            self.game.step(1200)
            wreck = self.plane()
            self.assertEqual(wreck["velocity"], [0, 0, 0])
            self.assertGreater(wreck["position"][1], 1.5)
            self.assertEqual(self.game.state()["effects"]["particles"], 0)  # nothing burns
            self.assertTrue(3 < contrast() < afloat * 0.8, (afloat, contrast()))

            # on land it does
            self.game.command("respawn", 0)
            self.game.step()
            self.assertTrue(self.fly((3000, -20, 0), (0, 40, 100), 1200)["destroyed"])
            self.assertGreater(self.game.state()["effects"]["particles"], 0)

    def test_respawn(self):
        self.game.command("load-scenery", "TEST_FIELD_TURNED")
        self.game.command("start", "EAST")
        self.game.step(1)
        self.game.set("aircraft.0.wheel_brake", False)
        begin = self.plane()
        self.assertTrue(self.fly((0, -60, 0), (0, 80, 100), 60)["destroyed"])
        self.game.command("respawn", 0)
        self.game.step(30)
        after = self.plane()
        self.assertFalse(after["damage"]["destroyed"])
        self.assertEqual(after["damage"]["taken"], 0)
        for axis in (0, 2):
            self.assertAlmostEqual(after["position"][axis], begin["position"][axis], delta=0.5)
        self.assertAlmostEqual(math.remainder(after["attitude"]["heading"] - begin["attitude"]["heading"], 360), 0, delta=1)
        self.assertTrue(after["on_ground"])

    def test_player_sees_it_and_starts_again(self):
        def texts():  # the pixels in the color of the damage, and in that of the messages
            self.game.screenshot(self.picture)
            _, _, pixels = harness.read_png(self.picture)
            return sum(r > 150 and g < 90 and b < 90 for r, g, b in pixels)

        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.picture = Path(directory.name) / "a.png"
        self.game.step()
        whole, start = texts(), self.plane()["position"]
        self.game.command("damage", 0, 9)
        self.game.step()
        damaged = texts()
        self.assertGreater(damaged, whole + 20)
        self.game.key("press", "Return")
        self.game.step()
        self.assertEqual(self.plane()["damage"]["taken"], 9, "Enter does nothing to what still flies")
        shutil.copy(self.picture, Path(directory.name) / "damaged.png")

        self.game.command("damage", 0, 1)
        self.game.step()
        texts()
        self.game.set("aircraft.0.position", 0, 0, 500)
        self.assertGreater(harness.difference(self.picture, Path(directory.name) / "damaged.png"), 0.005)
        self.game.key("press", "Return")
        self.game.step()
        self.assertEqual(self.plane()["damage"]["taken"], 0)
        for value, expected in zip(self.plane()["position"], start):
            self.assertAlmostEqual(value, expected, delta=0.5)
        self.game.set("aircraft.0.wheel_brake", False)  # as before, the HUD says so in the same color
        self.game.step(600)  # the smoke of the explosion is gone then, and the beacon as before
        self.assertEqual(texts(), whole)

    def test_gear_up_landing(self):
        self.assertEqual(self.fly((0, -1.5, 0), (0, 1, 60), 60)["taken"], 0)
        self.game.command("respawn", 0)
        self.assertEqual(self.fly((0, -1.5, 0), (0, 1, 60), 60, gear=0)["cause"], "gear up")
        self.game.command("respawn", 0)
        self.assertEqual(self.fly((0, -60, 0), (0, 80, 100), 60, gear=0)["cause"], "ground", "wheels wouldn't have helped")

    def test_tank_in_the_way(self):
        self.game.command("spawn-ground", "TEST_TANK", 0, -100, 200)
        self.game.step(1)
        damage = self.fly((0, -100.5, 180), (0, 0, 240), 20)
        self.assertEqual((damage["destroyed"], damage["cause"]), (True, "ground object"), damage)

        self.game.command("respawn", 0)
        self.assertEqual(self.fly((0, -104, 180), (0, 0, 240), 20)["taken"], 0, "flew over it")

    def test_mid_air_collision(self):
        self.game.command("spawn", "TEST_PLANE")
        for enabled in (0, 1):
            with self.subTest(enabled=enabled):
                self.game.set("settings.mid_air_collision", enabled)
                self.game.set("aircraft.1.position", 0, -500, 100)
                self.game.set("aircraft.1.velocity", 0, 0, 0)
                self.fly((0, -500, 50), (0, 0, 240), 40)
                for plane in self.game.state()["aircraft"]:
                    self.assertEqual(plane["damage"]["destroyed"], bool(enabled), plane["damage"])


harness.main()
