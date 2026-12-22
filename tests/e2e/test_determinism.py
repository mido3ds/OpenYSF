"""The same commands give the same world, bit for bit."""
import json
import time
import unittest

import harness


def fly(game, pause=0):
    """take off from the ground with keys and mouse, return the state after each part"""
    states = []
    for commands in (
        ["set aircraft.0.wheel_brake 0", "key down Q", "step 90", "key up Q"],
        ["key press Tab", "key down Space", "key down Down", "step 300"],
        ["key up Down", "key down Left", "step 60", "key up Left", "key up Space"],
        ["key press G", "mouse move 12 -20", "step 45", "mouse move -30 4", "step 100 0.05"],
        ["spawn TEST_PLANE_LIGHT", "camera tower", "load-scenery TEST_FIELD_AIR", "step 200 0.007"],
    ):
        for command in commands:
            game.line(command)
            time.sleep(pause)
        states.append(json.dumps(game.state()))
    return states


class Determinism(unittest.TestCase):
    def test_same_inputs_same_state(self):
        with harness.fixture_game() as game:
            first = fly(game)
        with harness.fixture_game() as game:
            second = fly(game, pause=0.02)  # real time doesn't matter
        self.assertEqual(first, second)
        self.assertEqual(len(set(first)), len(first), "nothing moved")

    def test_one_long_step_or_many_short(self):
        with harness.fixture_game() as long, harness.fixture_game() as short:
            for game in (long, short):
                game.command("load-scenery", "TEST_FIELD_AIR")
                game.key("down", "C")
            long.step(120)
            for _ in range(120):
                short.step()
                short.state()
            self.assertEqual(long.state(), short.state())


harness.main()
