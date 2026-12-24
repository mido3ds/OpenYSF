"""The game on a page, as it is in a browser build."""
import os
import tempfile
import unittest
from pathlib import Path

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

    def test_resolution(self):
        with harness.fixture_game(size=(320, 240)) as game, tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "picture.png"
            means = []
            for resolution, size in ((1, (320, 240)), (0.5, (160, 120))):
                game.set("settings.resolution", resolution)
                game.screenshot(path)
                width, height, pixels = harness.read_png(path)
                self.assertEqual((width, height), size)
                means.append([sum(channel) / len(pixels) for channel in zip(*pixels)])
            for whole, half in zip(*means):
                self.assertAlmostEqual(whole, half, delta=3)

    def test_compiles_all_shaders_before_it_begins(self):
        # it takes seconds at the first visit, and Safari takes the graphics away from a page that keeps it waiting for so long
        with harness.fixture_game() as game, tempfile.TemporaryDirectory() as directory:
            game.script("""(() => {
                const gl = GL.currentContext.GLctx, link = gl.linkProgram.bind(gl);
                globalThis.links = 0;
                gl.linkProgram = program => { links++; link(program); };
            })()""")
            game.command("spawn", "TEST_PLANE")
            game.set("environment.clouds", 0.5, 600, 900)
            game.step()
            game.screenshot(Path(directory) / "picture.png")
            self.assertLessEqual(game.script("links"), 1, "but the one of ImGui")

    def test_never_waits_for_the_graphics_in_a_flight(self):
        # each question to WebGL stops the page until the graphics have done all that they were told before, and the sound stops with it
        with harness.fixture_game(headless=False) as game:
            game.command("spawn", "TEST_PLANE")
            game.step(5)
            game.script("""(() => {
                const gl = GL.currentContext.GLctx;
                globalThis.questions = [];
                for (const name of ["getParameter", "getError", "readPixels", "checkFramebufferStatus", "finish"]) {
                    const ask = gl[name].bind(gl);
                    gl[name] = (...args) => { questions.push(`${name} ${args[0]}`); return ask(...args); };
                }
            })()""")
            game.step(10)
            self.assertEqual(game.script("questions"), [])

    def test_flat_values_come_from_the_first_vertex(self):
        with harness.fixture_game() as game:  # Direct3D and Metal have no other way, and are slow when they have to pretend
            self.assertTrue(game.script("""(() => {
                const gl = GL.currentContext.GLctx, extension = gl.getExtension("WEBGL_provoking_vertex");
                return gl.getParameter(extension.PROVOKING_VERTEX_WEBGL) === extension.FIRST_VERTEX_CONVENTION_WEBGL;
            })()"""))

    def test_sound_survives_a_slow_frame(self):
        with harness.fixture_game(headless=False) as game:  # who draws also mixes the sound
            seconds = game.script("Module.SDL3.audio_playback.scriptProcessorNode.bufferSize / Module.SDL3.audioContext.sampleRate")
            self.assertGreater(seconds, 0.08)
            self.assertLess(seconds, 0.2, "one hears that it comes too late")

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
