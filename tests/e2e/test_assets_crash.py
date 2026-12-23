"""Nothing of the user's own YSFLIGHT files crashes by itself. Runs as many shards."""
import unittest

import harness


class Crash(unittest.TestCase):
    def assertWhole(self, game, index=0, may_be_hit=False):
        damage = game.state()["aircraft"][index]["damage"]
        self.assertGreater(damage["strength"], 0)
        if may_be_hit and damage["cause"] == "weapon":
            self.assertFalse(damage["destroyed"])
        else:
            self.assertEqual((damage["taken"], damage["cause"]), (0, "none"))

    def test_every_aircraft_rolls(self):
        with harness.original_game(size=(64, 48)) as game:
            for name in harness.shard(game.names("aircraft")):
                with self.subTest(aircraft=name):
                    index = game.command("spawn", name)["index"]
                    game.command("player", "none")
                    game.step(1)  # stands on its wheels
                    height = game.state()["aircraft"][index]["altitude"]
                    game.set(f"aircraft.{index}.position", 0, -height, index * 200)
                    game.set(f"aircraft.{index}.wheel_brake", False)
                    game.set(f"aircraft.{index}.throttle", 1)
                    game.step(600)
                    self.assertWhole(game, index)
                    game.command("remove", index)

    def test_every_start(self):
        with harness.original_game(size=(64, 48)) as game:
            for scenery in harness.shard(game.names("scenery")):
                game.command("load-scenery", scenery)
                for start in game.names("starts"):
                    with self.subTest(scenery=scenery, start=start):
                        game.command("start", start)
                        game.step(1)
                        before = game.state()["aircraft"][0]
                        game.step(29)
                        self.assertWhole(game, may_be_hit=True)  # some are in the middle of a battle
                        if before["on_ground"]:  # or a deck
                            after = game.state()["aircraft"][0]
                            self.assertTrue(after["on_ground"])
                            self.assertAlmostEqual(before["position"][1], after["position"][1], delta=0.05)

    @unittest.skipIf(harness.shard([0]) == [], "another shard does it")
    def test_carrier_deck(self):
        # a small one starts from the angled deck, and comes down with its engine off
        with harness.original_game(size=(64, 48)) as game:
            game.command("remove", 0)
            game.command("spawn", "F-18C_HORNET")
            game.command("player", 0)
            game.command("load-scenery", "OCEAN")
            game.command("start", "ON_CARRIER_1")
            game.step(60)
            plane = game.state()["aircraft"][0]
            self.assertTrue(plane["on_ground"])
            self.assertLess(plane["position"][1], -30)
            self.assertWhole(game)

            game.set("aircraft.0.velocity", 0, 6, 0)  # faster than harmless
            game.set("aircraft.0.position", plane["position"][0], plane["position"][1] - 1, plane["position"][2])
            game.step(60)
            plane = game.state()["aircraft"][0]
            self.assertEqual(plane["damage"]["cause"], "hard landing")
            self.assertFalse(plane["damage"]["destroyed"])
            self.assertLess(plane["position"][1], -30)


harness.main()
