"""Fly, save and replay a mission of tests/fixtures, by the command line, by commands and by keys."""
import math
import tempfile
import unittest
from pathlib import Path

import harness

MISSION = "tank.yfs"  # of tests/fixtures/mission


class Mission(unittest.TestCase):
    def start(self, **kwargs):
        game = harness.fixture_game(**kwargs)
        self.addCleanup(game.close)
        return game

    def assert_started(self, game):
        state = game.state()
        self.assertEqual(state["mission"]["title"], "Tank Hunt")
        self.assertEqual(state["mission"]["goals"], [{"text": "DESTROY TANK_1", "state": "pending"}])
        self.assertEqual(state["result"]["outcome"], "none")
        self.assertEqual(len(state["aircraft"]), 2)
        self.assertEqual(state["counts"]["ground_objects"], 1)
        self.assertEqual(state["player"], 0)
        self.assertAlmostEqual(state["aircraft"][0]["position"][1], -1000, delta=5)

    def test_command_line(self):
        for args in ([MISSION], ["-flyyfs", MISSION], [harness.FIXTURES / "mission" / MISSION]):
            with self.subTest(args=args):
                self.assert_started(self.start(args=args))
        with self.assertRaises(harness.GameError):
            harness.fixture_game(args=["not_there.yfs"])

    def test_commands(self):
        game = self.start()
        self.assertIsNone(game.state()["mission"])
        self.assertIn(MISSION, game.names("missions"))
        with self.assertRaises(harness.CommandError):
            game.command("load-mission", "not_there.yfs")
        with self.assertRaises(harness.CommandError):
            game.command("restart-mission")
        game.command("load-mission", MISSION)
        self.assert_started(game)

        game.step(60)
        self.assertIn("DESTROY THE TANK", str(game.state()["instruments"]["messages"]))
        game.command("damage-ground", 0, 1000)
        game.step(30)
        state = game.state()
        self.assertEqual(state["result"]["outcome"], "success")
        self.assertEqual(state["mission"]["goals"][0]["state"], "done")
        self.assertGreater(state["result"]["score"], 0)

        game.command("restart-mission")
        self.assert_started(game)
        game.command("load-scenery", "TEST_FIELD")
        game.step()
        self.assertIsNone(game.state()["mission"])

    def test_save_and_go_on(self):
        game = self.start(args=[MISSION])
        game.step(120)
        before = game.state()["aircraft"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "saved.yfs"
            game.command("save-mission", path)
            with self.assertRaises(harness.CommandError):
                game.command("save-mission", Path(directory) / "not_there" / "saved.yfs")
            game.step(120)
            game.command("load-mission", path)
        state = game.state()
        self.assertEqual(state["mission"]["title"], "Tank Hunt")
        for old, new in zip(before, state["aircraft"]):
            self.assertLess(math.dist(old["position"], new["position"]), 0.05)
            # the file has the speed and the attitude, but not where it flies to
            self.assertAlmostEqual(math.hypot(*old["velocity"]), math.hypot(*new["velocity"]), delta=0.05)

    def test_replay_by_keys(self):
        game = self.start(args=[MISSION])
        with self.assertRaises(harness.CommandError):
            game.command("replay", "pause")
        flight = []
        for _ in range(20):
            flight.append(game.state()["aircraft"][0]["position"])
            game.step(30)
        end = game.state()
        self.assertFalse(end["replay"]["is_on"])
        self.assertAlmostEqual(end["replay"]["duration"], 10, delta=0.1)

        def press(key, frames=1):
            game.key("press", key)
            game.step(frames)
            return game.state()

        game.command("replay", "start")
        press("D")
        press("Home")
        press("C")
        for position in flight:  # one frame later than then, that's 2.5 m
            self.assertLess(math.dist(game.state()["aircraft"][0]["position"], position), 6)
            game.step(30)
        state = press("End")
        self.assertLess(math.dist(state["aircraft"][0]["position"], end["aircraft"][0]["position"]), 0.1)
        self.assertEqual(state["replay"]["speed"], 0)
        state = press("Z", 30)
        self.assertLess(state["replay"]["speed"], 0)
        self.assertLess(state["replay"]["time"], 9)
        self.assertEqual(press("F5")["player"], 1)
        self.assertEqual(press("F2")["camera"]["mode"], "chase")

        # Escape twice ends the replay and not the game
        press("Escape")
        self.assertTrue(game.state()["replay"]["is_on"])
        state = press("Escape")
        self.assertFalse(state["replay"]["is_on"])
        self.assertEqual(state["player"], 0)
        self.assertAlmostEqual(state["time"], end["time"], delta=0.05)
        self.assertLess(math.dist(state["aircraft"][0]["position"], end["aircraft"][0]["position"]), 6)

    def test_replay_draws(self):
        game = self.start(args=[MISSION])
        game.step(120)
        game.command("replay", "start")
        game.command("replay", "end")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "a.png"
            game.step()
            game.screenshot(path)
            self.assertGreater(len(set(harness.read_png(path)[2])), 10)


harness.main()
