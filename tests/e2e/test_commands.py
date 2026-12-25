"""Every command of the control protocol."""
import math
import random
import unittest

import harness


class Commands(unittest.TestCase):
    def setUp(self):
        self.game = harness.fixture_game()
        self.addCleanup(self.game.close)

    def plane(self, index=0):
        return self.game.state()["aircraft"][index]

    def assertAttitude(self, attitude, heading, pitch, bank):
        for name, value in (("heading", heading), ("pitch", pitch), ("bank", bank)):
            self.assertAlmostEqual(math.remainder(attitude[name] - value, 360), 0, places=2, msg=(name, attitude))

    def test_time_only_advances_by_step(self):
        before = self.game.state()
        self.game.key("down", "Q")
        self.game.command("mouse", "move", 5, 5)
        self.game.names("aircraft")
        self.assertEqual(self.game.state(), before)

        self.assertAlmostEqual(self.game.step(60)["time"] - before["time"], 1)
        self.assertAlmostEqual(self.game.step(10, 0.1)["time"] - before["time"], 2)

    def test_one_shot_key(self):
        self.assertEqual(self.plane()["controls"]["flap"], {"command": 0, "actual": 0})
        self.game.key("press", "F")
        self.game.step(30)
        flap = self.plane()["controls"]["flap"]
        self.assertEqual(flap["command"], 1)
        self.assertTrue(0 < flap["actual"] < 1)
        self.game.key("press", "f")  # names ignore case
        self.game.step(600)
        self.assertEqual(self.plane()["controls"]["flap"], {"command": 0, "actual": 0})

    def test_held_key(self):
        def throttle():
            return self.plane()["controls"]["throttle"]

        self.game.key("down", "Q")
        self.game.step(30)
        held = throttle()
        self.assertGreater(held, 0.3)
        self.game.key("up", "Q")
        self.game.step(30)
        self.assertEqual(throttle(), held)

        # a tap lasts one frame
        self.game.key("press", "A")
        self.game.step(1)
        tapped = throttle()
        self.assertLess(tapped, held)
        self.game.step(30)
        self.assertEqual(throttle(), tapped)

    def test_arrows_are_the_stick(self):
        for key, axis, sign in (("Up", "elevator", 1), ("Down", "elevator", -1), ("Right", "aileron", 1), ("Left", "aileron", -1),
                                ("C", "rudder", 1), ("Z", "rudder", -1)):
            self.game.key("down", key)
            self.game.step(10)
            self.assertGreater(self.plane()["controls"][axis] * sign, 0.2, key)
            self.game.key("up", key)
            self.game.step(60)
            self.assertEqual(self.plane()["controls"][axis], 0, key)

        self.game.key("down", "C")
        self.game.step(10)
        self.game.key("up", "C")
        self.game.key("press", "X")
        self.game.step()
        self.assertEqual(self.plane()["controls"]["rudder"], 0)

    def test_keys_of_devices(self):
        def device(name):
            self.game.step()
            return self.plane()["controls"][name]["command"]

        for key, name, expected in (
            ("G", "gear", 1),  # it stands on it, test_systems.py has a plane in the air
            ("F", "flap", 1), ("F", "flap", 0), ("S", "flap", 0.25), ("S", "flap", 0.5), ("W", "flap", 0.25), ("W", "flap", 0), ("W", "flap", 0),
            # its .dat file says nothing about these, test_systems.py has a plane with all of them
            ("1", "bomb_bay", 0), (".", "reverser", 0), ("PageDown", "nozzle", 0),
        ):
            self.game.key("press", key)
            self.assertEqual(device(name), expected, (key, name))

        # wheel brakes and spoilers go together
        self.assertTrue(self.plane()["controls"]["wheel_brake"])
        self.game.key("press", "B")
        self.assertEqual(device("spoiler"), 0)
        self.assertFalse(self.plane()["controls"]["wheel_brake"])
        self.game.key("press", "B")
        self.assertEqual(device("spoiler"), 1)
        self.assertTrue(self.plane()["controls"]["wheel_brake"])

        self.game.key("press", "Tab")
        self.game.step()
        self.assertTrue(self.plane()["controls"]["afterburner"])

    def test_trim_keys(self):
        def trim():
            return self.plane()["controls"]["trim"]

        self.game.key("down", "Delete")
        self.game.step(30)
        self.game.key("up", "Delete")
        self.assertLess(trim(), 0)  # nose up
        self.game.key("down", "Insert")
        self.game.step(60)
        self.game.key("up", "Insert")
        self.assertGreater(trim(), 0)

        self.game.set("aircraft.0.trim", 0)
        self.game.key("down", "Down")
        self.game.step(10)
        self.game.key("press", "T")
        self.game.step()
        self.assertAlmostEqual(trim(), self.plane()["controls"]["elevator"], places=3)

    def test_mouse_is_the_stick(self):
        for _ in range(60):  # slowly
            self.game.command("mouse", "move", 1, 0)
            self.game.step()
        controls = self.plane()["controls"]
        self.assertAlmostEqual(controls["aileron"], 0.2, places=2)
        self.assertEqual(controls["elevator"], 0)

        # it is where the mouse is, as long as nobody moves it
        self.game.step(120)
        self.assertEqual(self.plane()["controls"]["aileron"], controls["aileron"])

        # the key left of 1 lends it to the debug windows
        self.game.key("down", "`")
        self.game.command("mouse", "move", 15, 0)
        self.game.step()
        self.assertEqual(self.plane()["controls"]["aileron"], controls["aileron"])
        self.game.key("up", "`")
        for button in ("left", "middle", "right"):
            self.game.command("mouse", "press", button)
        self.game.step()

    def test_camera_keys_and_modes(self):
        def camera():
            self.game.step()
            camera = self.game.state()["camera"]
            return camera["mode"], camera["index"]

        self.assertEqual(camera(), ("orbit", -1))
        for key, expected in (
            ("F1", ("cockpit", -1)), ("F1", ("external", 0)), ("F1", ("cockpit", -1)),  # it has one external camera
            ("F2", ("chase", -1)), ("F2", ("chase", -1)),
            ("F7", ("orbit", -1)), ("F7", ("fixed-angle", -1)), ("F7", ("orbit", -1)),
            ("F3", ("orbit", -1)), ("F9", ("orbit", -1)),  # there is no other aircraft
            ("F8", ("tower", 0)), ("F8", ("orbit", -1)), ("F8", ("tower", 0)), ("F10", ("observer", -1)), ("F1", ("cockpit", -1)),
        ):
            self.game.key("press", key)
            self.assertEqual(camera(), expected, key)
        self.game.key("down", "Left Shift")
        for expected in ("fixed-point", "variable-point", "fixed-point"):
            self.game.key("press", "F2")
            self.assertEqual(camera(), (expected, -1))
        self.game.key("up", "Left Shift")
        self.game.key("press", "F2")
        self.assertEqual(camera(), ("chase", -1))
        for mode, index in (("orbit", -1), ("chase", -1), ("cockpit", -1), ("tower", 0), ("external", 0)):
            self.game.command("camera", mode)
            self.assertEqual(camera(), (mode, index))

        # the other aircraft has no external camera
        self.game.command("spawn", "TEST_PLANE_LIGHT")
        self.game.command("player", 1)
        self.assertEqual(camera(), ("orbit", -1))
        with self.assertRaises(harness.CommandError):
            self.game.command("camera", "external")

        self.game.command("player", "none")
        self.game.step()
        self.assertIsNone(self.game.state()["player"])

    def test_lists(self):
        self.assertEqual(self.game.names("aircraft"), ["TEST_PLANE", "TEST_PLANE_LIGHT"])
        self.assertEqual(self.game.names("scenery"), ["TEST_FIELD", "TEST_FIELD_AIR", "TEST_FIELD_TURNED"])
        self.assertEqual(self.game.names("ground"), ["TEST_TANK"])
        self.assertEqual(self.game.names("starts"), ["PARKED"])

    def test_realistic_flight(self):
        self.assertFalse(self.game.state()["realistic"])
        self.game.set("settings.realistic_flight", 1)
        self.game.step(10)
        self.game.command("respawn", 0)
        self.assertFalse(self.game.state()["realistic"])  # from the next flight on
        self.game.command("load-scenery", "TEST_FIELD")
        self.assertTrue(self.game.state()["realistic"])
        self.game.step(5)
        self.assertEqual(self.plane()["buffet"], 0)
        self.game.set("aircraft.0.position", 0, -3000, 0)
        self.game.set("aircraft.0.velocity", 0, 60, 60)  # the air comes from far below its nose
        self.game.step(2)
        self.assertEqual(self.plane()["buffet"], 1)

    def test_load_scenery_and_start(self):
        self.game.command("load-scenery", "TEST_FIELD_AIR")
        self.assertEqual(self.game.names("starts"), ["HIGH", "LOW"])  # without a step
        self.assertEqual(self.game.state()["scenery"]["name"], "TEST_FIELD_AIR")
        plane = self.plane()
        self.assertEqual(plane["position"], [0, -1000, -500])
        self.assertEqual(plane["airspeed"], 100)
        self.assertEqual(plane["altitude"], 1000)
        self.assertFalse(plane["on_ground"])
        self.assertEqual(plane["controls"]["gear"]["actual"], 0)

        # heading of files is to the left, pitch up, bank right wing up
        self.game.command("load-scenery", "TEST_FIELD_TURNED")
        self.assertAttitude(self.plane()["attitude"], 90, 0, 0)
        self.game.command("start", "CLIMB")
        self.assertAttitude(self.plane()["attitude"], 270, 30, -20)

        self.game.command("load-scenery", "TEST_FIELD_AIR")
        self.game.command("start", "LOW")
        self.assertEqual(self.plane()["position"], [300, -100, 0])
        self.assertEqual(self.plane()["airspeed"], 50)

    def test_spawn_player_remove(self):
        self.assertEqual(self.game.command("spawn", "TEST_PLANE_LIGHT", "PARKED")["index"], 1)
        self.assertEqual(self.game.command("spawn", "TEST_PLANE")["index"], 2)
        self.game.step()
        state = self.game.state()
        self.assertEqual([a["name"] for a in state["aircraft"]], ["TEST_PLANE", "TEST_PLANE_LIGHT", "TEST_PLANE"])
        self.assertEqual(state["player"], 0)

        # keys go to the player only
        self.game.command("player", 1)
        self.game.key("press", "F")
        self.game.step()
        self.assertEqual([a["controls"]["flap"]["command"] for a in self.game.state()["aircraft"]], [0, 1, 0])

        self.game.command("remove", 0)
        state = self.game.state()
        self.assertEqual([a["name"] for a in state["aircraft"]], ["TEST_PLANE_LIGHT", "TEST_PLANE"])
        self.assertEqual(state["player"], 0)
        self.game.command("remove", 1)
        self.game.command("remove", 0)
        self.assertIsNone(self.game.state()["player"])
        self.game.step(5)

        self.assertEqual(self.game.command("spawn-ground", "TEST_TANK", 100, 0, 200)["index"], 1)
        self.game.step()
        self.assertEqual(self.game.state()["counts"], {"aircraft": 0, "ground_objects": 2, "collisions": 0})
        self.game.command("remove-ground", 0)
        self.assertEqual(self.game.state()["counts"]["ground_objects"], 1)

    def test_set(self):
        self.game.set("aircraft.0.position", 10, -2000, 30)
        self.game.set("aircraft.0.velocity", 0, 0, 120)
        self.game.set("aircraft.0.fuel", 1500)
        self.game.set("aircraft.0.flap", 0.5)
        self.game.set("aircraft.0.wheel_brake", False)
        plane = self.plane()
        self.assertEqual(plane["position"], [10, -2000, 30])
        self.assertEqual(plane["airspeed"], 120)
        self.assertAlmostEqual(plane["fuel"], 1500, places=3)
        self.assertEqual(plane["controls"]["flap"], {"command": 0.5, "actual": 0.5})
        self.assertFalse(plane["controls"]["wheel_brake"])

        # every path that help lists works with its smallest and biggest value
        for prop in self.game.command("help")["set"]:
            for value in (prop["min"], prop["max"]):
                self.game.set(prop["path"].replace("aircraft.", "aircraft.0."), *[value] * prop["values"])
        self.game.step(5)

    def test_attitude(self):
        for heading, pitch, bank in ((0, 0, 0), (90, 0, 0), (200, 30, -40), (300, -60, 170)):
            self.game.set("aircraft.0.attitude", heading, pitch, bank)
            self.assertAttitude(self.plane()["attitude"], heading, pitch, bank)

        # nose to the east and up goes to +x and -y, which is up
        self.game.set("aircraft.0.attitude", 90, 45, 0)
        self.game.set("aircraft.0.position", 0, -3000, 0)
        self.game.set("aircraft.0.throttle", 1)
        self.game.set("aircraft.0.engine_speed", 1)
        self.game.step(30)
        x, y, z = self.plane()["velocity"]
        self.assertGreater(x, 0.5)
        self.assertLess(abs(z), 0.1)
        self.assertLess(y, 9.80665 / 2)  # falls less than without thrust

    def test_wind(self):
        # brakes hold the aircraft, and its speedometer shows the head wind
        self.game.step()
        position = self.plane()["position"]
        self.game.set("wind", 0, 0, -10)
        self.assertEqual(self.game.state()["wind"], [0, 0, -10])
        self.game.step(120)
        plane = self.plane()
        self.assertEqual(plane["velocity"], [0, 0, 0])
        self.assertAlmostEqual(plane["airspeed"], 10, places=3)
        for before, after in zip(position, plane["position"]):
            self.assertAlmostEqual(before, after, places=2)

    def test_malformed_commands(self):
        for line in (
            "", "   ", "nonsense", "STATE", '"', 'screenshot "/tmp/x', "state now", "quit now",
            "step", "step 0", "step -1", "step 1.5e99", "step x", "step nan", "step 1 0", "step 1 -1", "step 1 inf", "step 1 1 1",
            "key", "key press", "key press NoSuchKey", "key hold A", "key press é",
            "mouse", "mouse move 1", "mouse move x y", "mouse press left 3 4", "mouse press side", "mouse up 1 2",
            "list", "list planes", "load-scenery", "load-scenery NOPE", "start NOPE", "spawn NOPE", "spawn TEST_PLANE NOPE",
            "spawn-ground TEST_TANK 1 2", "spawn-ground TEST_TANK 1 2 z", "spawn-ground NOPE 1 2 3",
            "remove-ground", "remove-ground 1", "remove-ground -1", "remove-ground x",
            "remove 1", "remove -1", "remove 0.5", "remove x", "player 1", "player -1", "player 99999999999999999999",
            "set", "set aircraft.0.position", "set aircraft.0.position 1", "set aircraft.0.position 1 2 nan",
            "set aircraft.0.position 1 2 3 4", "set aircraft.0.position 1 2 1e30", "set aircraft.1.fuel 1", "set aircraft.-1.fuel 1",
            "set aircraft..fuel 1", "set aircraft.fuel 1", "set aircraft.0 1", "set aircraft.0. 1", "set aircraft.0.nope 1", "set . 1",
            "set aircraft.0.throttle 2", "set aircraft.0.throttle 0x", "set settings.nope 1",
            "camera", "camera nope", "camera tower 1", "camera tower -1", "camera external 7", "camera orbit 1",
            "screenshot", "screenshot /no/such/directory/a.png", 'screenshot ""',
            b"\xff\xfe\x00\x01 garbage", b"state\x00", "x" * 100000,
        ):
            with self.subTest(line=line[:60]):
                reply = self.game.raw(line)
                self.assertIs(reply["ok"], False, reply)
                self.assertTrue(reply["error"])
        self.game.step()
        self.assertEqual(self.game.state()["counts"]["aircraft"], 1)

    def test_random_commands(self):
        rng = random.Random(1)
        names = [command["name"] for command in self.game.command("help")["commands"]]
        names = [name for name in names if name not in ("quit", "screenshot")]
        words = ["0", "1", "-1", "2", "0.5", "1e9", "nan", "none", "down", "press", "move", "left", "A", "Q", "F1", "F8", "tower",
                 "external", "cockpit", "aircraft", "starts", "TEST_PLANE", "TEST_TANK", "TEST_FIELD", "TEST_FIELD_AIR", "HIGH",
                 "aircraft.0.throttle", "aircraft.1.fuel", "camera.zoom", '"', "\\", "é", "{}", "%s"]
        for _ in range(500):
            line = " ".join([rng.choice(names), *rng.choices(words, k=rng.randrange(5))])
            with self.subTest(line=line):
                self.assertIn(self.game.raw(line)["ok"], (True, False))
        self.game.step(10)


harness.main()
