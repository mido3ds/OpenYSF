"""Select, lock and fire by the keys and by commands, on TEST_FIGHTER and TEST_BOMBER of tests/fixtures/weapons."""
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Weapons(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        assets = Path(directory.name) / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        with open(assets / "aircraft/aircraft.lst", "a") as lst:
            for name in ("fighter", "bomber"):
                lst.write(f"weapons/{name}.dat aircraft/plane.dnm aircraft/tetra.srf aircraft/tetra.srf\n")

        self.game = harness.fixture_game(assets=assets)
        self.addCleanup(self.game.close)
        self.game.command("spawn", "TEST_FIGHTER")
        self.game.command("spawn", "TEST_FIGHTER")
        self.game.command("player", 1)
        self.game.step()
        # the player at 200 m/s, and an enemy 1500 m ahead
        for index, z in ((1, 0), (2, 1500)):
            self.game.set(f"aircraft.{index}.position", 0, -2000, z)
            self.game.set(f"aircraft.{index}.attitude", 0, 0, 0)
            self.game.set(f"aircraft.{index}.velocity", 0, 0, 200)
            self.game.set(f"aircraft.{index}.throttle", 0.6)
        self.game.set("aircraft.2.iff", 1)

    def plane(self, index=1):
        return self.game.state()["aircraft"][index]

    def weapons(self):
        return self.plane()["weapons"]

    def press(self, key):
        self.game.key("press", key)
        self.game.step()

    def test_gun_by_key(self):
        self.assertEqual(self.weapons()["selected"], "GUN")
        rounds = self.weapons()["counts"]["GUN"]
        self.game.key("down", "Space")
        self.game.step(30)
        self.game.key("up", "Space")
        self.game.step()
        fired = rounds - self.weapons()["counts"]["GUN"]
        self.assertGreater(self.game.state()["vibration"], 0)
        self.assertTrue(20 <= fired <= 30, fired)  # two guns, a round each 0.04 s
        self.assertTrue(any(p["weapon"] == "GUN" for p in self.game.state()["projectiles"]))
        self.game.step(30)
        self.assertEqual(rounds - self.weapons()["counts"]["GUN"], fired)
        self.assertEqual(self.game.state()["vibration"], 0)

    def test_missile_by_keys(self):
        for _ in range(12):
            if self.weapons()["selected"] == "AIM9X":
                break
            self.press("2")
        weapons = self.weapons()
        self.assertEqual(weapons["selected"], "AIM9X")
        self.assertEqual(weapons["locked"], {"aircraft": 2})
        self.assertTrue(self.plane(2)["weapons"]["locked_on"])

        self.press("Space")
        missile, = self.game.state()["projectiles"]
        self.assertEqual((missile["weapon"], missile["shooter"], missile["target"]), ("AIM9X", {"aircraft": 1}, {"aircraft": 2}))
        self.assertTrue(self.plane(2)["weapons"]["missile_incoming"])
        self.game.step(60 * 6)
        self.assertTrue(self.plane(2)["damage"]["destroyed"])
        self.assertEqual(self.weapons()["kills"], {"aircraft": 1, "ground_objects": 0})
        self.assertEqual(self.game.state()["instruments"]["messages"], ["TEST_FIGHTER DESTROYED"])
        self.assertEqual(self.game.state()["projectiles"], [])

    def test_no_lock_on_a_friend(self):
        self.game.set("aircraft.2.iff", 0)
        self.game.command("select-weapon", 1, "AIM9")
        self.game.step()
        self.assertIsNone(self.weapons()["locked"])

    def test_commands(self):
        game = self.game
        game.command("load-weapon", 1, "none")
        self.assertNotIn("AIM9", self.weapons()["counts"])
        self.assertEqual(game.command("load-weapon", 1, "AIM120", 9)["loaded"], 2)  # places on the wings
        self.assertEqual(self.weapons()["counts"]["AIM120"], 2)
        self.assertTrue(game.command("fire", 1, "AIM120")["fired"])
        self.assertFalse(game.command("fire", 1, "AIM120")["fired"])  # one after the other
        self.assertFalse(game.command("fire", 1, "B500")["fired"])
        for args in (("select-weapon", 1, "AGM65"), ("select-weapon", 1, "LASER"), ("select-weapon", 9, "GUN"),
                     ("load-weapon", 1, "AIM9"), ("load-weapon", 1, "AIM9", "nan"), ("load-weapon", 1, "AIM9", -1),
                     ("fire", 1, "LASER"), ("fire", 9), ("fire", "x")):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                game.command(*args)

    def test_weapons_are_drawn(self):
        """Missiles under the wings change the picture, without any of the files of misc/"""
        with tempfile.TemporaryDirectory() as directory:
            paths = [str(Path(directory) / f"{i}.png") for i in range(2)]
            self.game.set("sim.paused", True)
            self.game.step()
            self.game.screenshot(paths[0])
            self.game.command("load-weapon", 1, "none")
            self.game.step()
            self.game.screenshot(paths[1])
            self.assertGreater(harness.difference(*paths), 0)


if __name__ == "__main__":
    harness.main()
