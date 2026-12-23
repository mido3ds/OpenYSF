"""Missions of the user's own YSFLIGHT files can be won: the autopilot takes off and lands, at an airport and on a ship."""
import unittest

import harness

MISSIONS = (  # (file, runway, ground objects to destroy)
    ("IFR_Short_Misawa_to_Hachinohe.yfs", "25-HACHINOHE", None),
    ("PiratesAttack.yfs", "MAIN_CARRIER", "PIRATE"),
)


class Winning(unittest.TestCase):
    def test_missions(self):
        for mission, runway, targets in harness.shard(MISSIONS):
            with self.subTest(mission=mission), harness.original_game(timeout=250) as game:
                if mission not in game.names("missions"):
                    self.skipTest(f"no {mission}")
                game.command("load-mission", mission)
                game.step()
                for index, ground_object in enumerate(game.command("ground-objects")["ground_objects"]):
                    if targets and ground_object["tag"].startswith(targets):
                        game.command("damage-ground", index, 1e5)
                player = game.state()["player"]
                game.command("pilot", player, "circle", "altitude=900")
                game.step(60 * 60)
                self.assertLess(game.state()["aircraft"][player]["position"][1], -100)
                game.command("pilot", player, "land", f"name={runway}")
                for _ in range(100):
                    game.step(600)
                    state = game.state()
                    if state["result"]["outcome"] != "none":
                        break
                self.assertEqual(state["result"]["outcome"], "success", state["mission"]["goals"])
                self.assertEqual({goal["state"] for goal in state["mission"]["goals"]}, {"done"})


if __name__ == "__main__":
    harness.main()
