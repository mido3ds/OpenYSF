"""The menus as a player uses them: by keys and mouse, and what they write to the directory of the user."""
import shutil
import socket
import tempfile
import unittest
from pathlib import Path

import harness


class Menus(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.config = Path(directory.name) / "config"

    def game(self, **kwargs):
        game = harness.fixture_game(env={"OPENYSF_CONFIG_DIR": str(self.config)}, **kwargs)
        self.addCleanup(game.close)
        return game

    def press(self, game, *keys):
        for key in keys:
            game.key("press", key)
            game.step(2)  # a menu reacts in the frame after the key

    def screen(self, game):
        return game.menu()["screen"]

    def focus(self, game):
        return next((w["label"] for w in game.menu()["widgets"] if w["focused"]), None)

    def go_to(self, game, label):
        for key in ["Up"] * 20 + ["Down"] * 20:
            if self.focus(game) == label:
                return
            self.press(game, key)
        self.fail(f"the arrows don't lead to {label}")

    def value(self, game, label):
        return next(w["value"] for w in game.menu()["widgets"] if w["label"] == label)

    def test_a_flight_by_keyboard(self):
        game = self.game()
        self.assertEqual(self.screen(game), "none")  # scripts begin in the flight
        self.assertEqual(game.menu("open", "main")["screen"], "main")
        game.step(2)
        self.assertEqual(game.state()["scenery"]["name"], "TEST_FIELD")
        self.assertEqual(self.focus(game), "Fly now")

        # the arrows go through the buttons, Enter presses one, and Escape goes back
        self.press(game, "Down")
        self.assertEqual(self.focus(game), "First flight, step by step")
        self.press(game, "Down")
        self.assertEqual(self.focus(game), "Create new flight")
        self.press(game, "Return")
        self.assertEqual(self.screen(game), "modes")
        self.press(game, "Return")
        self.assertEqual(self.screen(game), "new-flight")
        self.press(game, "Escape", "Escape")
        self.assertEqual(self.screen(game), "main")

        self.press(game, "Return")  # Fly now
        self.assertEqual(self.screen(game), "none")
        state = game.state()
        self.assertEqual(len(state["aircraft"]), 1)
        self.assertEqual(state["player"], 0)

        # a pause: nothing moves, and the keys are for the menu
        flap = state["aircraft"][0]["controls"]["flap"]["command"]
        self.press(game, "Escape")
        self.assertEqual(self.screen(game), "pause")
        before = game.state()["time"]
        self.press(game, "F")
        game.step(30)
        state = game.state()
        self.assertEqual(state["time"], before)
        self.assertEqual(state["aircraft"][0]["controls"]["flap"]["command"], flap)
        self.assertEqual(self.focus(game), "Resume")
        self.press(game, "Space")  # it presses too
        self.assertEqual(self.screen(game), "none")
        game.step(30)
        self.assertGreater(game.state()["time"], before)

        # Escape, Escape, Escape leads out of the flight
        self.press(game, "Escape", "Escape")
        self.assertEqual(self.screen(game), "result")
        self.press(game, "Escape")
        self.assertEqual(self.screen(game), "main")
        self.press(game, "Up")  # around the list
        self.assertEqual(self.focus(game), "Exit")
        game.key("press", "Return")
        game.step(1)
        game.raw("step 1")  # it ends in the frame after that
        self.assertEqual(game.process.wait(20), 0)

    def test_sliders_and_lists_by_keyboard(self):
        game = self.game()
        game.menu("open", "options")
        game.menu("press", "Sound")
        game.step(2)
        self.go_to(game, "Volume")
        before = float(self.value(game, "Volume"))
        self.press(game, "Left", "Left")
        self.assertEqual(self.focus(game), "Volume")
        self.assertLess(float(self.value(game, "Volume")), before)

        game.menu("press", "Graphics")
        game.step(2)
        self.go_to(game, "Anti-aliasing")
        self.press(game, "Return", "Escape")  # opens the list, and Escape only closes that one
        self.assertEqual(self.screen(game), "options")
        shown = self.value(game, "Anti-aliasing")
        self.press(game, "Right")
        self.assertNotEqual(self.value(game, "Anti-aliasing"), shown)

    def test_typing(self):
        game = self.game()
        game.menu("open", "network")
        self.assertFalse(next(w["enabled"] for w in game.menu()["widgets"] if w["label"] == "Join"))
        game.menu("set", "Address of the server", "127.0.0.1")
        self.assertTrue(next(w["enabled"] for w in game.menu()["widgets"] if w["label"] == "Join"))
        with self.assertRaises(harness.CommandError):
            game.menu("set", "Address of the server", "x" * 1000)
        with self.assertRaises(harness.CommandError):
            game.menu("set", "Port", 70000)

    def test_replay_as_a_file(self):
        game = self.game()
        game.menu("open", "main")
        game.menu("press", "Fly now")
        game.step(120)
        x, y, z = game.state()["aircraft"][0]["position"]
        game.menu("open", "pause")
        game.menu("press", "End flight")
        game.menu("press", "Save replay")
        game.menu("set", "Name", "my best one")
        game.menu("press", "Save")
        self.assertEqual(self.screen(game), "result")
        self.assertTrue((self.config / "flights/my best one.replay").is_file())
        game.close()

        # another day
        game = self.game()
        game.menu("open", "main")
        game.menu("press", "Open flight")
        game.menu("set", "Flight", "My flights/my best one.replay")
        game.menu("press", "Open")
        game.step(2)
        state = game.state()
        self.assertEqual((self.screen(game), state["replay"]["is_on"], len(state["aircraft"])), ("none", True, 1))
        game.step(180)
        state = game.state()
        self.assertAlmostEqual(state["replay"]["duration"], 2, delta=0.1)
        for shown, flown in zip(state["aircraft"][0]["position"], (x, y, z)):
            self.assertAlmostEqual(shown, flown, delta=3)
        self.press(game, "Escape")  # there is no flight to go on with
        game.step(2)
        self.assertEqual(self.screen(game), "main")
        self.assertFalse(game.state()["replay"]["is_on"])

        (self.config / "flights/broken.replay").write_bytes(b"OYSR nothing")
        game.menu("press", "Open flight")
        game.menu("set", "Flight", "My flights/broken.replay")
        game.menu("press", "Open")
        self.assertEqual(self.screen(game), "open")
        self.assertIn("no replay", self.value(game, "error"))

    def test_a_mission_by_keys(self):
        """from the main menu to its page, into the flight, and the same flight again without the page"""
        game = self.game()
        game.menu("open", "main")
        game.step(2)
        self.go_to(game, "Open flight")
        self.press(game, "Return")
        self.assertEqual((self.screen(game), self.value(game, "Flight")), ("open", "tank.yfs"))
        self.go_to(game, "Open")
        self.press(game, "Return")
        self.assertEqual((self.screen(game), self.focus(game)), ("briefing", "Fly"))
        self.assertEqual((self.value(game, "Briefing"), self.value(game, "Your task")), ("DESTROY THE TANK", "DESTROY TANK_1"))
        self.assertIsNone(game.state()["mission"])
        self.press(game, "Down", "Up", "Left")
        self.assertEqual(self.focus(game), "Back")
        self.press(game, "Return")
        self.assertEqual((self.screen(game), self.value(game, "Flight")), ("open", "tank.yfs"))
        self.go_to(game, "Open")
        self.press(game, "Return", "Return")  # one more begins
        self.assertEqual(self.screen(game), "none")
        self.assertEqual(game.state()["mission"]["title"], "Tank Hunt")
        game.step(60)
        self.assertIn("DESTROY THE TANK", " ".join(game.state()["instruments"]["messages"]))  # others in a network game need it

        self.press(game, "Escape", "Escape")
        self.assertEqual(self.screen(game), "result")
        self.go_to(game, "Fly again")
        self.press(game, "Return")
        self.assertEqual(self.screen(game), "none")
        self.assertLess(game.state()["mission"]["time"], 0.1)

    def test_missions_of_the_user(self):
        flights = self.config / "flights"
        flights.mkdir(parents=True)
        everything = (harness.FIXTURES / "missions/all_tokens.yfs").read_text()
        (flights / "all.yfs").write_text(everything)
        (flights / "lost.yfs").write_text(everything.replace("TEST_AIRFIELD", "NOWHERE"))
        assets = self.config.parent / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        shutil.copy(assets / "pilots/scenery_airfield.lst", assets / "scenery")
        shutil.copy(assets / "pilots/ground_airfield.lst", assets / "ground")
        game = self.game(assets=assets)

        def read(name):
            for args in (("open", "main"), ("press", "Open flight"), ("set", "Flight", f"My flights/{name}.yfs"), ("press", "Open")):
                game.menu(*args)
            game.step(2)
            self.assertEqual(self.screen(game), "briefing")
            return {w["label"]: w for w in game.menu()["widgets"]}

        page = read("lost")
        self.assertIn("NOWHERE", page["error"]["value"])
        self.assertFalse(page["Fly"]["enabled"])
        self.assertEqual(self.focus(game), "Back")
        page = read("all")
        self.assertEqual(page["Briefing"]["value"], "for all\nin English")
        self.assertIn("LAND ON SHIP_1 AND STOP", page["Your task"]["value"])
        self.assertTrue(page["Fly"]["enabled"])
        game.menu("press", "Fly")
        game.step(2)
        self.assertEqual((self.screen(game), game.state()["mission"]["title"]), ("none", "All Tokens"))

    def test_mouse(self):
        game = self.game(size=(1080, 720))
        game.menu("open", "main")
        game.step(2)
        x, y = 170, 180  # the third button
        game.command("mouse", "move", x, y)
        game.step(2)
        game.command("mouse", "down", "left")
        game.step(2)
        game.command("mouse", "up", "left")
        game.step(2)
        self.assertEqual(self.screen(game), "modes")

    def test_menus_are_in_the_picture(self):
        game = self.game()
        pictures = [self.config.parent / name for name in ("flight.png", "menu.png", "after.png")]
        game.step(2)
        game.screenshot(pictures[0])
        self.press(game, "Escape")  # does nothing without menus
        game.menu("open", "pause")
        game.screenshot(pictures[1])
        game.menu("press", "Resume")
        game.screenshot(pictures[2])
        self.assertGreater(harness.difference(pictures[0], pictures[1]), 0.15)
        self.assertLess(harness.difference(pictures[0], pictures[2]), 0.02)

    def test_options_stay(self):
        game = self.game()
        game.menu("open", "options")
        game.menu("press", "Game")
        game.menu("set", "Land anywhere", "true")
        game.menu("set", "Realistic flight", "true")
        self.assertEqual(self.value(game, "Shaking near a stall"), "true")
        game.menu("set", "Shaking near a stall", "false")
        game.menu("set", "Vibration", "false")
        game.menu("press", "Back")
        self.assertEqual(self.screen(game), "pause")
        self.assertIn("land_anywhere true", (self.config / "settings.cfg").read_text())
        self.assertIn("realistic_flight true", (self.config / "settings.cfg").read_text())
        self.assertIn("buffet_shake false", (self.config / "settings.cfg").read_text())
        self.assertIn("vibration false", (self.config / "settings.cfg").read_text())
        self.assertFalse(game.state()["realistic"])  # that flight was before
        self.assertEqual(game.close(), 0)

        game = self.game()
        game.menu("open", "options")
        game.menu("press", "Game")
        self.assertEqual(self.value(game, "Land anywhere"), "true")
        self.assertEqual(self.value(game, "Realistic flight"), "true")
        self.assertEqual(self.value(game, "Shaking near a stall"), "false")
        self.assertTrue(game.state()["realistic"])

    def test_keys_stay(self):
        def flap(game):
            return game.state()["aircraft"][0]["controls"]["flap"]["command"]

        game = self.game()
        game.menu("open", "controls")
        game.menu("press", "Devices")
        game.menu("press", "Flaps")
        self.press(game, "J")
        self.assertIn("J", self.value(game, "Flaps").split(", "))
        game.menu("press", "Clear Landing gear")
        game.menu("press", "Save")
        game.menu("press", "Resume")
        before = flap(game)
        self.press(game, "J")
        self.assertNotEqual(flap(game), before)
        self.assertTrue((self.config / "ctlassign.cfg").exists())
        self.assertEqual(game.close(), 0)

        game = self.game()
        before = flap(game)
        self.press(game, "J")
        self.assertNotEqual(flap(game), before)

    def test_joystick(self):
        game = self.game()
        game.command("joystick", "connect")
        game.step(2)
        game.menu("open", "controls")
        game.menu("press", "Weapons")
        game.menu("press", "Flare")
        game.command("joystick", "button", 6, "press")
        game.step(2)
        self.assertIn("Joy 1 button 7", self.value(game, "Flare"))

        game.menu("press", "Axes")
        game.menu("press", "Flaps")
        game.command("joystick", "axis", 5, 0.2)  # it isn't still
        game.step(2)
        self.assertEqual(self.value(game, "Flaps"), "move an axis...")
        game.command("joystick", "axis", 5, 1)
        game.step(2)
        self.assertEqual(self.value(game, "Flaps"), "Joy 1 axis 6")
        game.menu("set", "Flaps reversed", "true")
        self.assertEqual(self.value(game, "Flaps"), "Joy 1 axis 6 reversed")
        game.menu("press", "Save")
        game.menu("press", "Resume")
        game.step(2)  # where a lever is in the beginning doesn't matter
        for value, flap in ((-1, 1), (1, 0)):  # the other way around
            game.command("joystick", "axis", 5, value)
            game.step(2)
            self.assertEqual(game.state()["aircraft"][0]["controls"]["flap"]["command"], flap)

        game.menu("open", "controls")
        game.menu("press", "Joysticks")
        game.menu("press", "Default, but another joystick flies")
        game.command("joystick", "axis", 0, 1)
        game.step(2)
        game.menu("press", "Axes")
        self.assertEqual(self.value(game, "Aileron"), "Joy 1 axis 1")
        self.assertEqual(self.value(game, "Flaps"), "-")

    def test_supply_and_quick_configuration(self):
        assets = self.config.parent / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        shutil.copy(assets / "modes/ground_modes.lst", assets / "ground")
        game = self.game(assets=assets)
        self.press(game, "Left Ctrl")
        self.assertEqual(game.state()["menu"]["title"], "QUICK CONFIG")
        self.press(game, "0")
        self.assertEqual(game.state()["menu"]["rows"], [])

        game.menu("open", "new-flight")
        game.menu("set", "Field", "TEST_FIELD_AIR")
        game.menu("press", "Loading")
        game.menu("set", "Fuel", 10)
        game.menu("press", "Fly")
        self.press(game, "Home")
        self.assertEqual(self.screen(game), "none")  # not in the air

        game.menu("open", "new-flight")
        game.menu("set", "Field", "TEST_FIELD")
        game.menu("press", "Fly")
        game.step(60)
        self.assertAlmostEqual(game.state()["aircraft"][0]["fuel"], 200, delta=5)
        self.press(game, "Home")
        self.assertEqual(self.screen(game), "none")  # nobody is there who has some
        self.assertIn("Stop near a supply truck", " ".join(game.state()["instruments"]["messages"]))
        game.command("spawn-ground", "TEST_FUEL_TRUCK", 15, 0, 0)
        game.step()
        self.press(game, "Home")
        self.assertEqual(self.screen(game), "supply")
        self.assertEqual(self.value(game, "Fuel"), "100")
        game.menu("press", "OK")
        self.assertEqual(self.screen(game), "none")
        self.assertAlmostEqual(game.state()["aircraft"][0]["fuel"], 2000, delta=5)

    def test_network_game(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as free:
            free.bind(("127.0.0.1", 0))
            port = free.getsockname()[1]
        host, guest = self.game(), self.game()
        for game, name in ((host, "Host"), (guest, "Anna")):
            game.menu("open", "network")
            game.menu("set", "Your name", name)
            game.menu("set", "Port", port)
        host.menu("press", "Host")
        host.step(2)
        self.assertEqual((self.screen(host), host.state()["network"]["role"]), ("none", "server"))
        guest.menu("set", "Address of the server", "127.0.0.1")
        guest.menu("press", "Join")

        def wait(done):
            for _ in range(600):
                if done():
                    return
                host.step(1)
                guest.step(1)
            self.fail((host.state()["network"], guest.state()["network"], guest.menu()))

        wait(lambda: self.screen(guest) == "none" and all(len(game.state()["aircraft"]) == 2 for game in (host, guest)))
        state = guest.state()
        self.assertEqual((state["network"]["role"], state["camera"]["mode"]), ("client", "cockpit"))
        self.assertEqual(state["aircraft"][state["player"]]["pilot"]["task"], "none")  # not the one that flew behind the menu

        # the clock goes on behind a menu
        self.press(guest, "Escape")
        time = guest.state()["time"]
        guest.menu("press", "Players")
        guest.step(30)
        self.assertGreater(guest.state()["time"], time)
        labels = [widget["label"] for widget in guest.menu()["widgets"]]
        self.assertIn("Host", labels)
        self.assertNotIn("Send Host away", labels)

        self.press(host, "Escape")
        host.menu("press", "Players")
        host.step(2)
        host.menu("press", "Send Anna away")
        wait(lambda: guest.state()["network"]["role"] == "none" and len(host.state()["aircraft"]) == 1)

    def test_wrong_commands(self):
        game = self.game()
        for args in (["open"], ["open", "nothing"], ["open", "none"], ["press", "Fly now"], ["what"], ["set", "Volume"], ["show", "x"]):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                game.menu(*args)
        game.menu("open", "main")
        with self.assertRaises(harness.CommandError):
            game.menu("press", "Nothing")
        with self.assertRaises(harness.CommandError):
            game.menu("open", "pause")  # of which flight?
        game.step()

    def test_flights_of_the_user_are_listed(self):
        flights = self.config / "flights"
        flights.mkdir(parents=True)
        (flights / "mine.yfs").write_text("YFSVERSI 20141101\n")
        (flights / "notes.txt").write_text("nothing")
        game = self.game()
        widgets = {w["label"]: w for w in game.menu("open", "open")["widgets"]}
        self.assertEqual(widgets["Flight"]["value"], "My flights/mine.yfs")


harness.main()
