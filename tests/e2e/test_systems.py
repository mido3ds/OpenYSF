"""Keys, mouse and joystick to the devices of an aircraft that has all of them."""
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Systems(unittest.TestCase):
    """The default keys, on TEST_SYSTEMS of tests/fixtures/systems"""
    config = False

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        assets = self.directory / "assets"
        shutil.copytree(harness.FIXTURES, assets, ignore=shutil.ignore_patterns("systems"))
        shutil.copytree(harness.FIXTURES / "systems/aircraft", assets / "aircraft", dirs_exist_ok=True)
        if self.config:
            shutil.copytree(harness.FIXTURES / "systems/config", assets / "config")

        self.game = harness.fixture_game(assets=assets)
        self.addCleanup(self.game.close)
        self.game.command("spawn", "TEST_SYSTEMS")
        self.game.command("player", 1)
        self.game.step()

    def plane(self):
        return self.game.state()["aircraft"][1]

    def controls(self):
        return self.plane()["controls"]

    def press(self, key):
        self.game.key("press", key)
        self.game.step()
        return self.controls()

    def joystick(self, *args):
        self.game.command("joystick", *args)


class DefaultKeys(Systems):
    def test_keys_of_devices(self):
        for key, name, expected in (
            ("1", "bomb_bay", 1), ("1", "bomb_bay", 0),
            (".", "reverser", 1), (".", "reverser", 0),
            ("PageDown", "nozzle", 1), ("PageUp", "nozzle", 0),
            ("G", "gear", 1), ("G", "gear", 0),
            ("W", "flap", 0), ("S", "flap", 0.4), ("S", "flap", 1), ("F", "flap", 0),
            (";", "left_door", 1), (";", "rear_door", 0),
        ):
            self.assertAlmostEqual(self.press(key)[name]["command"], expected, places=5, msg=(key, name))
        self.assertEqual(self.press("I")["lights"], dict.fromkeys(("nav", "beacon", "strobe", "landing"), False))
        self.assertEqual(self.press("I")["lights"], dict.fromkeys(("nav", "beacon", "strobe", "landing"), True))
        self.assertEqual(self.controls()["arrester"]["command"], 0)
        self.assertEqual(self.press("B")["arrester"]["command"], 1)

    def test_sensitivity(self):
        for key, expected in ((",", 0.25), (",", 0.5), ("E", 0.75)):
            self.press(key)
            self.assertEqual(self.game.state()["stick_sensitivity"], expected)
        self.game.key("down", "Right")
        self.game.step(60)
        self.assertEqual(self.controls()["aileron"], 0.75)

    def test_pause(self):
        time = self.game.state()["time"]
        self.game.key("press", "Pause")
        self.game.step(30)
        self.assertTrue(self.game.state()["paused"])
        self.assertEqual(self.game.state()["time"], time)
        self.game.screenshot(self.directory / "paused.png")
        self.press("G")
        self.game.key("press", "Pause")
        self.game.step(30)
        self.assertFalse(self.game.state()["paused"])
        self.assertGreater(self.game.state()["time"], time)
        self.assertEqual(self.controls()["gear"]["command"], 0)  # as it started, the key in the pause was for nothing

        self.game.command("set", "settings.hud", 0)
        self.game.screenshot(self.directory / "a.png")
        self.game.command("set", "sim.paused", 1)
        self.game.screenshot(self.directory / "b.png")
        self.assertGreater(harness.difference(self.directory / "a.png", self.directory / "b.png"), 0)  # it says so

    def test_wheel_zooms(self):
        def zoom():
            self.game.step()
            return self.game.state()["camera"]["zoom"]

        start = zoom()
        self.game.command("mouse", "wheel", "up")
        nearer = zoom()
        self.assertLess(nearer, start)
        self.assertEqual(zoom(), nearer)
        self.game.command("mouse", "wheel", "down")
        self.assertAlmostEqual(zoom(), start, places=4)

    def test_pilot_looks_around(self):
        self.game.command("camera", "cockpit")

        def direction(*keys):
            for key in keys:
                self.game.key("down", key)
            self.game.step()
            camera = self.game.state()["camera"]
            for key in keys:
                self.game.key("up", key)
            self.game.step()
            return [round(target - position, 2) + 0 for target, position in zip(camera["target"], camera["position"])]

        # right, down, front. The start looks to the front
        for keys, expected in (
            ((), [0, 0, 1]), (("U",), [0, 0, 1]), (("K",), [1, 0, 0]), (("H",), [-1, 0, 0]), (("M",), [0, 0, -1]), (("J",), [0, -1, 0]),
            (("N",), [0, 1, 0]), (("U", "K"), [0.71, 0, 0.71]), (("U", "J"), [0, -0.71, 0.71]), (("M", "H"), [-0.71, 0, -0.71]),
        ):
            self.assertEqual(direction(*keys), expected, keys)

    def test_shift_goes_back_in_the_towers(self):
        self.game.key("down", "Left Shift")
        self.press("F8")
        self.assertEqual(self.game.state()["camera"]["mode"], "tower")
        self.press("F8")
        self.assertEqual(self.game.state()["camera"]["mode"], "orbit")

    def test_wheel_zooms_every_camera(self):
        paths = [self.directory / f"{i}.png" for i in range(3)]
        self.game.set("settings.hud", False)
        self.game.command("player", 0)  # has an external camera
        self.game.step()
        self.game.set("sim.paused", True)
        for mode in ("cockpit", "external", "tower"):
            with self.subTest(mode=mode):
                self.game.command("camera", mode)
                for path, direction in zip(paths, (None, "up", "down")):
                    for _ in range(8 if direction else 0):
                        self.game.command("mouse", "wheel", direction)
                        self.game.step()
                    self.game.step()
                    self.game.screenshot(path)
                    magnification = self.game.state()["camera"]["magnification"]
                    self.assertAlmostEqual(magnification, 1.1 ** 8 if direction == "up" else 1, places=3)
                self.assertGreater(harness.difference(paths[0], paths[1]), 0.02)
                self.assertLess(harness.difference(paths[0], paths[2]), 0.01)

    def test_joystick(self):
        throttle = self.controls()["throttle"]
        self.joystick("connect")
        self.joystick("axis", 2, 0.5)
        self.game.step(2)
        self.assertEqual(self.controls()["throttle"], throttle)  # nobody moved it since it's connected
        self.joystick("axis", 2, 1)  # pulled back
        self.game.step()
        self.assertEqual(self.controls()["throttle"], 0)

        self.joystick("axis", 0, 0.515)
        self.joystick("axis", 1, 1)
        self.joystick("axis", 2, -0.5)
        self.joystick("axis", 3, -1)
        self.game.step()
        controls = self.controls()
        self.assertAlmostEqual(controls["aileron"], 0.5, places=2)  # after the dead zone
        self.assertEqual(controls["elevator"], -1)  # pulled
        self.assertAlmostEqual(controls["throttle"], 0.75, places=3)
        self.assertEqual(controls["rudder"], -1)

        # the throttle that doesn't move leaves the keys alone
        self.game.key("down", "A")
        self.game.step(6)
        self.game.key("up", "A")
        self.assertLess(self.controls()["throttle"], 0.7)

        # the mouse isn't the stick anymore, but turns the gun
        self.game.command("mouse", "move", 200, 0)
        self.game.step(30)
        self.assertAlmostEqual(self.controls()["aileron"], 0.5, places=2)
        self.assertLess(self.plane()["turrets"][0]["heading"], -20)

        self.game.command("camera", "cockpit")
        self.joystick("hat", 1, 0)
        self.game.step()
        camera = self.game.state()["camera"]
        self.assertAlmostEqual(camera["target"][0] - camera["position"][0], 1, places=2)

        # nobody holds the stick
        self.joystick("disconnect")
        self.game.step(60)
        self.assertEqual(self.controls()["elevator"], 0)
        with self.assertRaises(harness.CommandError):
            self.joystick("axis", 0, 0)

    def test_game_controller(self):
        self.joystick("connect", "controller")
        self.game.step()
        self.joystick("axis", 0, 1)   # left stick
        self.joystick("axis", 2, -1)  # right one
        self.joystick("axis", 5, 1)   # right trigger
        self.game.step()
        controls = self.controls()
        self.assertEqual(controls["aileron"], 1)
        self.assertEqual(controls["rudder"], -1)
        self.assertAlmostEqual(controls["throttle"], 1, places=2)
        self.joystick("axis", 5, -1)  # nobody holds it
        self.game.step()
        self.assertAlmostEqual(self.controls()["throttle"], 0, places=2)
        self.joystick("disconnect")
        self.game.step(2)


class HatWithoutKeys(Systems):
    def test_hat_that_is_released(self):
        # nothing but the hat turns the head
        (self.directory / "assets/config").mkdir()
        (self.directory / "assets/config/ctlassign.cfg").write_text("KEY G LANDINGGEAR\nHATSW TRUE\n")
        self.game.close()
        self.game = harness.fixture_game(assets=self.directory / "assets")
        self.addCleanup(self.game.close)
        self.game.command("camera", "cockpit")
        self.joystick("connect")
        for hat, east in ((1, 1), (0, 0), (-1, -1), (0, 0)):
            self.joystick("hat", hat, 0)
            self.game.step(2)
            camera = self.game.state()["camera"]
            self.assertAlmostEqual(camera["target"][0] - camera["position"][0], east, places=2)
        self.joystick("disconnect")


class KeysOfTheUser(Systems):
    """config/ctlassign.cfg of tests/fixtures/systems"""
    config = True

    def test_keys(self):
        self.assertEqual(self.press("G")["gear"]["command"], 0)  # only has a function by default
        self.assertEqual(self.press("O")["gear"]["command"], 1)
        self.assertTrue(self.press("Right Shift")["afterburner"])
        self.game.command("mouse", "wheel", "down")
        self.game.step()
        self.assertEqual(self.controls()["throttle"], 0)
        self.game.command("mouse", "press", "left")
        self.game.step()
        self.assertEqual(self.controls()["bomb_bay"]["command"], 1)
        self.game.step(60)
        self.assertEqual(self.press("V")["variable_wing"]["command"], 0)
        self.press("P")
        self.assertTrue(self.game.state()["paused"])

    def test_arrows_turn_the_gun(self):
        for key in ("Left", "Up"):
            self.game.key("down", key)
        self.game.step(300)
        self.assertEqual(self.controls()["aileron"], 0)
        gun, gunner = self.plane()["turrets"]
        self.assertAlmostEqual(gun["heading"], 45, places=3)  # as far as it goes
        self.assertAlmostEqual(gun["pitch"], 60, places=3)
        self.assertEqual(gunner, {"by_pilot": False, "heading": 0, "pitch": 0})
        for key in ("Left", "Up"):
            self.game.key("up", key)
        self.press("N")
        self.game.step(120)
        self.assertAlmostEqual(self.plane()["turrets"][0]["pitch"], 5, places=3)

    def test_joystick(self):
        self.joystick("connect")
        self.game.step()
        self.joystick("axis", 0, 0.15)  # in the dead zone of 0.2
        self.joystick("axis", 3, 0.5)   # reversed
        self.joystick("axis", 4, -0.4)
        self.game.step()
        controls = self.controls()
        self.assertEqual(controls["aileron"], 0)
        self.assertLess(controls["rudder"], -0.4)
        self.assertAlmostEqual(controls["flap"]["command"], 0.3, places=3)

        # as long as it's held
        self.joystick("button", 1, "down")
        self.game.step(5)
        self.assertTrue(self.controls()["wheel_brake"])
        self.joystick("button", 1, "up")
        self.game.step()
        self.assertFalse(self.controls()["wheel_brake"])

        before = self.controls()["gear"]["command"]
        self.joystick("button", 0, "press")
        self.game.step(3)
        self.assertEqual(self.controls()["gear"]["command"], 1 - before)

        # one that is pressed when it's gone isn't pressed anymore
        self.joystick("button", 1, "down")
        self.game.step()
        self.joystick("disconnect")
        self.game.step()
        self.assertFalse(self.controls()["wheel_brake"])
        self.joystick("connect")
        self.game.step()


class Sound(unittest.TestCase):
    def test_no_audio_device(self):
        # a driver that doesn't exist, and one that can't open its device
        for env in ({"SDL_AUDIO_DRIVER": "no_such_driver"},
                    {"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_OUTPUT_FILE": "/no/such/directory/a.raw"}):
            with self.subTest(env=env), harness.fixture_game(env=env) as game:
                game.step(30)
                game.command("spawn", "TEST_PLANE_LIGHT")
                game.command("set", "aircraft.0.throttle", 1)
                game.step(30)
                self.assertEqual(game.close(), 0)


harness.main()
