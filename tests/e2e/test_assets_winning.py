"""Missions of the user's own YSFLIGHT files can be won: the autopilot takes off and lands, at an airport and on a ship."""
import unittest

import harness

MISSIONS = (  # (file, runway, ground objects to destroy)
    ("IFR_Short_Misawa_to_Hachinohe.yfs", "25-HACHINOHE", None),
    ("PiratesAttack.yfs", "MAIN_CARRIER", "PIRATE"),
)

DUELS = ("A6M5vsP51.yfs", "P51vsA6M5.yfs", "SpitfireVsFw190.yfs", "Fw190VsSpitfire.yfs")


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

    def test_duels(self):
        """missions without goals end when nobody is left to shoot down, and the computer can do that with some lives"""
        for duels in filter(None, harness.shard([None] * len(MISSIONS) + [DUELS[::2], DUELS[1::2]])):
            with self.subTest(duels=duels):
                self.fight(duels)

    def fight(self, duels):
        # shortcut: a fight ends in another way after any change, even of the compiler. Of 48 the computer won 42, the others took longer
        # than 10 minutes. So each duel has two tries, that begin at different moments
        with harness.original_game(timeout=250) as game:
            missions = [name for name in duels if name in game.names("missions")]
            won = [name for name in missions if any(self.is_won(game, name, delay) for delay in (1, 2))]
        self.assertGreaterEqual(len(won) * 2, len(missions), f"of {missions} only {won} are won")

    def is_won(self, game, mission, delay):
        game.command("load-mission", mission)
        game.step(delay)
        game.command("pilot", game.state()["player"], "dogfight")
        for _ in range(60):
            game.step(600)
            state = game.state()
            if state["result"]["outcome"] != "none":
                break
            if state["aircraft"][state["player"]]["damage"]["destroyed"]:
                game.key("press", "return")
                game.step(2)
                game.command("pilot", game.state()["player"], "dogfight")
        return state["result"]["outcome"] == "success"


if __name__ == "__main__":
    harness.main()
