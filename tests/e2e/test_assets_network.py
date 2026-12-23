"""Multiplayer with the user's own YSFLIGHT files."""
import math
import unittest

import harness


class Original(unittest.TestCase):
    def test_dogfight(self):
        server = harness.original_game(args=["--host", "--port", "0"])
        self.addCleanup(server.close)
        port = server.state()["network"]["port"]
        client = harness.original_game()
        self.addCleanup(client.close)
        games = (server, client)

        def step(frames):
            for _ in range(frames):
                for game in games:
                    game.step(1)

        def wait(done):
            for _ in range(100):
                if done():
                    return
                step(5)
            self.assertTrue(done(), [game.state()["network"] for game in games])

        def player(game):
            state = game.state()
            return state["aircraft"][state["player"]]

        def other(game):
            return next(a for a in game.state()["aircraft"] if a["is_remote"] and a["name"].startswith("F-1"))

        server.command("load-scenery", "SMALL_MAP")
        client.command("net", "join", f"127.0.0.1:{port}")
        for scenery in ("SMALL_MAP", "HAWAII"):
            server.command("load-scenery", scenery)
            objects = server.command("ground-objects")
            wait(lambda: len(client.state()["aircraft"]) == len(server.state()["aircraft"])
                 and [o["name"] for o in client.command("ground-objects")["ground_objects"]] == [o["name"] for o in objects["ground_objects"]])
            for game, name in ((server, "F-15C_EAGLE"), (client, "F-14_TOMCAT")):
                if player(game)["name"] != name:  # they keep it when the scenery changes
                    game.command("player", game.command("spawn", name)["index"])
            wait(lambda: all(any(a["is_remote"] and a["name"].startswith("F-1") for a in game.state()["aircraft"]) for game in games))

            for game, z in ((server, 0), (client, 800)):
                index = game.state()["player"]
                game.set(f"aircraft.{index}.position", 0, -3000, z)
                game.set(f"aircraft.{index}.attitude", 0, 0, 0)
                game.set(f"aircraft.{index}.velocity", 0, 0, 200)
                game.set(f"aircraft.{index}.throttle", 0.8)
                game.set(f"aircraft.{index}.iff", int(z > 0))
            step(60)
            self.assertEqual((other(server)["name"], other(client)["name"]), ("F-14_TOMCAT", "F-15C_EAGLE"))
            self.assertLess(math.dist(other(server)["position"], player(client)["position"]), 15)
            self.assertLess(math.dist(other(client)["position"], player(server)["position"]), 15)

        # the host shoots the client down
        index = server.state()["player"]
        server.command("load-weapon", index, "AIM9X", 2)
        server.command("select-weapon", index, "AIM9X")
        step(10)
        self.assertTrue(server.command("fire", index)["fired"])
        wait(lambda: player(client)["damage"]["destroyed"])
        self.assertTrue(other(server)["damage"]["destroyed"])
        self.assertEqual([p["kills"] for p in client.state()["network"]["players"]][0], 1)


if __name__ == "__main__":
    harness.main()
