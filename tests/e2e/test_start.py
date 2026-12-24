"""Starting and ending the game."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import harness


def run(*args, commands="", env=None):
    return subprocess.run(
        [harness.EXE, *args], input=commands.encode(), capture_output=True, timeout=60,
        env={**harness.os.environ, **(env or {})},
    )


HEADLESS = ("--headless", "--control", "--realistic", "0")
CONTROL = ("--assets", str(harness.FIXTURES), *HEADLESS)


class Start(unittest.TestCase):
    def test_loads_the_fixtures(self):
        with harness.fixture_game() as game:
            state = game.state()
            self.assertEqual([a["name"] for a in state["aircraft"]], ["TEST_PLANE"])
            self.assertEqual(state["player"], 0)
            self.assertEqual(state["scenery"], {"name": "TEST_FIELD", "starts": 1, "viewpoints": 1})
            self.assertEqual(state["counts"]["ground_objects"], 1)
            self.assertAlmostEqual(state["aircraft"][0]["fuel"], 2000, delta=1)  # 2t in plane.dat
            self.assertEqual(game.close(), 0)

    def test_quit(self):
        done = run(*CONTROL, commands="quit\nstate\n")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(done.stdout.splitlines(), [b'{"ok":true}'])  # nothing after quit

    def test_end_of_input(self):
        done = run(*CONTROL, commands="step 1")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(len(done.stdout.splitlines()), 1)

    def test_escape_quits(self):
        with harness.fixture_game() as game:
            game.key("press", "Escape")
            game.step()
            game.key("press", "G")  # changed my mind
            game.step()
            game.key("press", "Escape")
            game.step()
            self.assertEqual(game.state()["player"], 0)  # still there
            game.key("press", "Escape")
            game.step()
            self.assertEqual(game.process.wait(20), 0)
            with self.assertRaises(harness.GameError):
                game.step()

    def test_one_json_line_for_each_command_and_nothing_else(self):
        done = run(*CONTROL, commands="help\n\nstate\nscreenshot /no/such/dir/a.png\nload-scenery TEST_FIELD_AIR\nstep 2\n")
        replies = [json.loads(line) for line in done.stdout.splitlines()]
        self.assertEqual([reply["ok"] for reply in replies], [True, False, True, False, True, True])
        self.assertIn(b"[error] failed to save the screenshot", done.stderr)  # the log goes there

    def test_no_gpu(self):
        done = run(*CONTROL, env={"SDL_VIDEO_DRIVER": "no_such_driver"})
        self.assertEqual(done.returncode, 1)
        self.assertIn(b"needs a graphics card", done.stderr)
        self.assertEqual(done.stdout, b"")

    def test_no_assets(self):
        with tempfile.TemporaryDirectory() as empty:
            done = run("--assets", empty, *HEADLESS)
        self.assertEqual(done.returncode, 1)
        self.assertIn(b"OpenYSF needs the data files of YSFLIGHT", done.stderr)

    def test_a_missing_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory) / "assets"
            shutil.copytree(harness.FIXTURES, assets)
            shutil.rmtree(assets / "ground")
            done = run("--assets", str(assets), *HEADLESS)
            self.assertEqual(done.returncode, 1)
            self.assertIn(b"/ground", done.stderr)

    def test_missing_sounds(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory) / "assets"
            shutil.copytree(harness.FIXTURES, assets)
            for file in (assets / "sound").iterdir():
                file.unlink()
            done = run("--assets", str(assets), *HEADLESS, commands="step 30\n")
            self.assertEqual(done.returncode, 0)
            self.assertTrue(json.loads(done.stdout)["ok"])
            self.assertIn(b"prop3.wav", done.stderr)  # the user is told what is silent

    def test_malformed_files(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory) / "assets"
            shutil.copytree(harness.FIXTURES, assets)
            for file in ("misc/particle_tile.png", "sound/prop0.wav", "sound/engine0.wav",
                         "aircraft/plane.dnm", "aircraft/tetra.srf", "scenery/field.fld", "scenery/starts.stp", "ground/tank.dat"):
                (assets / file).write_bytes(b"\x00garbage 1 2 3\n" * 5)
            with harness.fixture_game(assets=assets) as game:
                game.step(10)
                game.screenshot(Path(directory) / "a.png")
                self.assertEqual(game.close(), 0)

    def test_any_file_is_missing_or_unreadable(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory) / "assets"
            shutil.copytree(harness.FIXTURES, assets)
            files = [file for name in ("aircraft", "config", "ground", "misc", "scenery", "sound") for file in sorted((assets / name).glob("*.*"))]
            self.assertGreater(len(files), 10)
            for file in files:
                content = file.read_bytes()
                for what in ("missing", "unreadable"):
                    with self.subTest(file=file.name, what=what):
                        file.unlink() if what == "missing" else file.chmod(0)
                        done = run("--assets", str(assets), *HEADLESS, "--size", "64x48",
                                   commands=f"set settings.detail 0\nstep 5\nscreenshot {directory}/a.png\n")  # fast without a graphics card too
                        if done.returncode == 1:  # it can't do anything without that one, and says so
                            self.assertIn(f"{file.parent.name}/{file.name}".encode(), done.stderr)
                        else:
                            self.assertEqual(done.returncode, 0, done.stderr[-2000:])
                            self.assertEqual([json.loads(line)["ok"] for line in done.stdout.splitlines()], [True, True, True])
                    if what == "missing":
                        file.write_bytes(content)
                file.chmod(0o644)

    def test_memory_does_not_grow(self):
        def kilobytes(game):
            return int(subprocess.run(["ps", "-o", "rss=", "-p", str(game.process.pid)], capture_output=True, check=True).stdout)

        with tempfile.TemporaryDirectory() as directory, harness.fixture_game(size=(64, 48)) as game:
            def play():
                game.step(3000)
                for _ in range(200):
                    game.screenshot(Path(directory) / "a.png")
                return kilobytes(game)

            game.set("replay.megabytes", 0.5)  # less than a minute, else the recording of the flight grows for an hour
            play()  # caches fill up
            before = play()
            self.assertLess(play() - before, 1000)

    def test_realistic_flight(self):
        for args, realistic in ((["--realistic", "1"], True), (["--realistic", "0"], False), ([], True)):
            with self.subTest(args=args), harness.Game(assets=harness.FIXTURES, size=(64, 48), args=args) as game:
                self.assertEqual(game.state()["realistic"], realistic)

    def test_realistic_flight_is_one_of_the_options_of_the_user(self):
        with tempfile.TemporaryDirectory() as directory:
            settings = Path(directory) / "settings.cfg"
            env = {"OPENYSF_CONFIG_DIR": directory}
            for value in ("false", "true"):
                settings.write_text(f"realistic_flight {value}\n")
                for option in "01":  # it would do nothing, or stay for his later flights
                    done = run("--headless", "--control", "--realistic", option, env=env)
                    self.assertEqual(done.returncode, 1)
                    self.assertIn(b"usage", done.stderr)
                self.assertEqual(settings.read_text(), f"realistic_flight {value}\n")
                with harness.Game(assets=harness.FIXTURES, size=(64, 48), env=env) as game:
                    self.assertEqual(game.state()["realistic"], value == "true")
                self.assertIn(f"realistic_flight {value}\n", settings.read_text())

    def test_bad_arguments(self):
        for args in (["--headless", "--realistic"], ["--headless", "--realistic", "2"], ["--realistic", "1"], ["--what"], ["--assets"], ["--headless", "--size"], ["--headless", "--size", "0x10"],
                     ["--headless", "--size", "10"], ["--headless", "--size", "10x10x10"], ["--size", "100x100"]):
            with self.subTest(args=args):
                done = run(*args)
                self.assertEqual(done.returncode, 1)
                self.assertIn(b"usage", done.stderr)


harness.main()
