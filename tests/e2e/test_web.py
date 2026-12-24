"""The game on a page, as it is in a browser build."""
import os
import unittest

import harness


@unittest.skipUnless(os.environ.get("OPENYSF_WEB"), "OPENYSF_WEB isn't set, it's for a build with Emscripten")
class TestWeb(unittest.TestCase):
    def fly(self, game):
        with game:
            index = game.command("spawn", game.names("aircraft")[0])["index"]
            game.set(f"aircraft.{index}.throttle", 1)
            game.step(60)
            return game.state()

    @unittest.skipUnless(os.path.exists(harness.EXE), "no game of the desktop to compare with")
    def test_flies_as_on_the_desktop(self):
        on_page = self.fly(harness.fixture_game())
        on_desktop = self.fly(harness.Game(assets=harness.FIXTURES, size=(320, 240)))
        self.assertEqual(len(on_page["aircraft"]), len(on_desktop["aircraft"]))
        for here, there in zip(on_page["aircraft"], on_desktop["aircraft"]):
            self.assertEqual(here["name"], there["name"])
            for a, b in zip(here["position"], there["position"]):
                self.assertAlmostEqual(a, b, delta=0.01)

    def test_goes_on_when_the_browser_refuses_something(self):
        with harness.fixture_game() as game:  # as it does with the mouse
            game.script("void Promise.reject(new Error('refused'))")
            game.step()
            self.assertTrue(game.script("document.getElementById('start').hidden"))

    def test_says_which_file_did_not_arrive(self):
        with self.assertRaises(harness.GameError) as caught:
            harness.fixture_game(cut="open-ysf.wasm")
        self.assertIn("couldn't load open-ysf.wasm", str(caught.exception))


if __name__ == "__main__":
    harness.main()
