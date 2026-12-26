"""Game modes from their beginning to an outcome, on the made up base of tests/fixtures/modes."""
import math
import shutil
import tempfile
import unittest
from pathlib import Path

import harness


class Modes(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.assets = assets = Path(directory.name) / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        for kind, folder in (("scenery", "scenery"), ("ground", "ground"), ("air", "aircraft")):
            shutil.copy(assets / f"modes/{kind}_modes.lst", assets / folder)
        # the made up jet with a hook
        jet = (assets / "aircraft/jet.dat").read_text().replace("TEST_JET", "TEST_NAVY_JET")
        (assets / "modes/navy_jet.dat").write_text(jet + "ARRESTER 0m -2m -4m\n")
        with open(assets / "aircraft/air_modes.lst", "a") as file:
            for dat in ("modes/navy_jet.dat", "weapons/fighter.dat"):
                file.write(f"{dat} aircraft/plane.dnm aircraft/tetra.srf aircraft/tetra.srf\n")
        self.game = harness.fixture_game(assets=assets)
        self.addCleanup(self.game.close)

    def begin(self, name, **settings):
        settings = {"scenery": "TEST_BASE", "aircraft": "TEST_JET", **settings}
        self.game.command("mode", name, *(f"{key.replace('_', '-')}={value}" for key, value in settings.items()))
        self.game.step()
        state = self.game.state()
        self.assertEqual(state["mode"]["name"], name)
        self.assertEqual(state["result"]["outcome"], "none")
        return state

    def player(self):
        state = self.game.state()
        return state["aircraft"][state["player"]]

    def order(self, *args):
        self.game.command("pilot", self.game.state()["player"], *args)

    def play(self, seconds, until=lambda state: False):
        """until the outcome, or that much time is over"""
        for _ in range(seconds):
            state = self.game.state()
            if state["result"]["outcome"] != "none" or until(state):
                return state
            self.game.step(60)
        return self.game.state()

    def shoot_down_all(self, by):
        """as if the player had weapons, which the made up aircraft don't have"""
        mode = self.game.state()["mode"]
        for index in mode["opponents"]:
            if mode["name"] == "close-air-support":
                self.game.command("damage-ground", index, 100, by)
            else:
                self.game.command("damage", index, 100, by)
        self.game.step()

    def assert_outcome(self, state, outcome, reason=""):
        self.assertEqual(state["result"]["outcome"], outcome, state["result"])
        self.assertIn(reason, state["result"]["reason"])
        self.assertNotIn("mode", state)
        self.assertIn(reason, " ".join(state["instruments"]["messages"]))  # the player reads it

    def test_free_flight(self):
        self.begin("free-flight")
        self.assertLess(self.player()["position"][2], -1400)
        self.order("circle", "altitude=400", "speed=100")
        state = self.play(200, lambda state: state["aircraft"][state["player"]]["position"][1] < -300)
        self.assertEqual(state["result"]["outcome"], "none")
        self.order("land", "name=TEST_ILS")
        self.assert_outcome(self.play(600), "success", "LANDED SAFELY")

    def test_free_flight_ends_with_a_crash(self):
        state = self.begin("free-flight", start="AIR")
        self.game.set(f"aircraft.{state['player']}.velocity", 0, 90, 60)
        self.assert_outcome(self.play(60), "failure", "YOU CRASHED")

    def test_helicopter(self):
        """takes off by its collective, goes sideways, and comes down again on its wheels"""
        self.begin("free-flight", aircraft="TEST_HELICOPTER")
        self.game.key("down", "q")
        self.game.step(150)
        self.game.key("up", "q")
        state = self.play(60, lambda state: state["aircraft"][state["player"]]["position"][1] < -60)
        self.assertEqual(state["result"]["outcome"], "none")
        self.game.key("down", "a")
        for _ in range(600):
            self.game.step(6)
            plane = self.player()
            sinks = plane["velocity"][1]
            if sinks > 2:
                self.game.key("up", "a")
            else:
                self.game.key("down", "a")
            if self.game.state()["result"]["outcome"] != "none":
                break
        self.assert_outcome(self.game.state(), "success", "LANDED SAFELY")

    def test_air_combat(self):
        state = self.begin("air-combat", opponents=3, wingmen=1)
        self.assertEqual(len(state["aircraft"]), 5)
        self.assertEqual(state["mode"]["opponents_left"], 3)
        self.assertEqual(sorted(plane["iff"] for plane in state["aircraft"]), [0, 0, 1, 1, 1])
        self.game.command("damage", state["mode"]["opponents"][0], 100, state["player"])
        self.assertEqual(self.play(2)["mode"]["opponents_left"], 2)
        self.shoot_down_all(state["player"])
        state = self.play(3)
        self.assert_outcome(state, "success", "ALL ENEMIES ARE SHOT DOWN")
        self.assertEqual(state["result"]["aircraft_kills"], 3)
        self.assertGreater(state["result"]["score"], 900)  # 800, and up to 200 for the time
        self.assertEqual(state["result"]["medal"], "silver")
        self.assertIn("500 success, 300 kills, ", state["result"]["points"])

    def test_air_combat_by_real_guns(self):
        """the autopilot against a weaker one of the same kind"""
        self.begin("air-combat", aircraft="TEST_FIGHTER", opponent="TEST_FIGHTER", opponent_level=1)
        self.order("dogfight")
        state = self.play(600)
        self.assert_outcome(state, "success", "ALL ENEMIES ARE SHOT DOWN")
        self.assertEqual(state["result"]["aircraft_kills"], 1)

    def test_air_combat_begins_head_on(self):
        """who fires first would win the first pass, however bad he is"""
        for level in (1, 2, 3, 4):
            with self.subTest(level=level):
                self.begin("air-combat", aircraft="TEST_FIGHTER", opponent="TEST_FIGHTER", opponent_level=level)
                self.order("dogfight")
                self.assertEqual(self.play(30)["result"]["outcome"], "none")

    def test_air_combat_lost(self):
        state = self.begin("air-combat")
        self.game.command("damage", state["player"], 100, state["mode"]["opponents"][0])
        self.assert_outcome(self.play(3), "failure", "YOU WERE SHOT DOWN")

    def test_endurance(self):
        state = self.begin("endurance", opponents=2, minutes=0.5)
        self.order("circle", "altitude=1500", "speed=130")
        self.shoot_down_all(state["player"])
        state = self.play(20, lambda state: state["mode"]["opponents_left"] == 2)
        self.assertEqual(state["mode"]["opponents_left"], 2)  # others came
        self.play(40, lambda state: state["mode"]["seconds_left"] == 0)
        self.shoot_down_all(state["player"])
        self.game.step(600)
        self.assertEqual(self.game.state()["mode"]["status"], "NOW LAND")
        self.order("land", "name=TEST_ILS")
        state = self.play(900)
        self.assert_outcome(state, "success", "YOU SURVIVED AND LANDED")
        self.assertEqual(state["result"]["aircraft_kills"], 4)

    def test_intercept(self):
        state = self.begin("intercept", opponents=2, waves=2, escort=1, bombs=1)
        player = state["player"]
        for wave in (1, 2):
            state = self.play(20, lambda state: state["mode"]["wave"] == wave)
            self.assertEqual(state["mode"]["opponents_left"], 4)
            tasks = sorted(state["aircraft"][index]["pilot"]["task"] for index in state["mode"]["opponents"])
            self.assertEqual(tasks, ["bombing", "bombing", "dogfight", "dogfight"])
            self.shoot_down_all(player)
        self.assert_outcome(self.play(3), "success", "THE BASE IS SAFE")

    def test_intercept_lost(self):
        self.begin("intercept")
        for index, ground_obj in enumerate(self.game.command("ground-objects")["ground_objects"]):
            if ground_obj["name"] == "TEST_HOUSE":
                self.game.command("damage-ground", index, 100)
        self.assert_outcome(self.play(3), "failure", "TOO MUCH OF THE BASE IS DESTROYED")

    def test_close_air_support(self):
        state = self.begin("close-air-support", opponents=3, waves=1)
        player = state["player"]
        self.order("circle", "altitude=1500", "speed=130")
        state = self.play(20, lambda state: state["mode"]["opponents_left"] == 3)
        tank = state["mode"]["opponents"][0]
        begin = self.game.command("ground-objects")["ground_objects"][tank]
        self.assertEqual((begin["name"], begin["iff"]), ("TEST_FAST_TANK", 1))
        self.game.step(600)
        now = self.game.command("ground-objects")["ground_objects"][tank]
        self.assertLess(math.hypot(*now["position"]), math.hypot(*begin["position"]) - 100)  # to the base
        self.shoot_down_all(player)
        state = self.play(3)
        self.assert_outcome(state, "success", "THE BASE IS SAFE")
        self.assertEqual(state["result"]["ground_kills"], 3)

    def test_close_air_support_lost(self):
        self.begin("close-air-support")
        self.order("circle", "altitude=1500", "speed=130")
        self.assert_outcome(self.play(200), "failure", "TANKS ARE IN THE BASE")

    def test_ground_to_air(self):
        state = self.begin("ground-to-air", waves=1)
        self.assertIsNone(state["player"])
        self.assertEqual(state["vehicle"]["weapon"], "none")
        begin = state["vehicle"]["position"]

        self.game.key("down", "q")
        self.game.step(90)
        self.game.key("up", "q")
        self.game.key("press", "b")
        self.game.step(240)
        vehicle = self.game.state()["vehicle"]
        self.assertGreater(vehicle["speed"], 5)
        self.assertGreater(vehicle["position"][2], begin[2] + 5)

        self.play(20, lambda state: state["mode"]["wave"] == 1)
        self.shoot_down_all("vehicle")
        state = self.play(3)
        self.assert_outcome(state, "success", "THE BASE IS SAFE")
        self.assertEqual(state["result"]["aircraft_kills"], 1)

    def test_ground_to_air_lost(self):
        state = self.begin("ground-to-air")
        self.game.command("damage-ground", state["vehicle"]["ground_obj"], 100)
        self.assert_outcome(self.play(3), "failure", "YOUR VEHICLE IS DESTROYED")

    def test_race(self):
        self.begin("race", start="AIR", laps=1, opponents=1)
        passed = -1
        for _ in range(900):
            state = self.game.state()
            if state["result"]["outcome"] != "none":
                break
            racer = state["mode"]["race"]["racers"][0]
            if racer["passed"] != passed:
                passed = racer["passed"]
                x, _, z = racer["next_gate"]
                self.order("fly-over", f"x={x}", f"z={z}", "altitude=200", "speed=130")
            self.game.step(30)
        self.assertEqual(passed, 5)
        self.assert_outcome(self.game.state(), "success", "1 LAP IN ")

    def test_landing_practice(self):
        """from the menu to the result by hand, and one press for the next try"""
        game = self.game
        game.menu("open", "landing-practice")
        game.step(2)
        game.menu("set", "Field", "TEST_BASE")
        game.step(3)
        game.menu("set", "Runway", "TEST_ILS, heading 360, 2850 m")
        game.menu("set", "Aircraft", "TEST_JET")
        game.menu("press", "Fly")
        game.step(3)
        begin = self.player()
        self.assertEqual(self.game.state()["mode"]["name"], "landing-practice")
        self.assertAlmostEqual(begin["position"][2], -1250 - 5000, delta=10)
        self.assertAlmostEqual(begin["position"][1], -5000 * math.tan(math.radians(3)), delta=5)
        self.assertGreater(begin["velocity"][1], 2)

        # the autopilot comes down, and lets go of it above the runway
        self.order("land", "name=TEST_ILS")
        self.play(120, lambda state: state["aircraft"][state["player"]]["position"][2] > -1250 - 300)
        self.order("none")
        index = self.game.state()["player"]
        game.set(f"aircraft.{index}.throttle", 0)
        game.set(f"aircraft.{index}.wheel_brake", 1)
        for _ in range(400):
            if self.player()["on_ground"]:
                break
            game.set(f"aircraft.{index}.velocity", 0, 1, 60)
            game.step(2)
        state = self.play(120)
        self.assert_outcome(state, "success", "LANDED SAFELY")
        self.assertGreater(math.hypot(*self.player()["velocity"]), 1)  # nobody has to wait until it stands

        game.step(400)
        widgets = {widget["label"]: widget for widget in game.menu()["widgets"]}
        self.assertEqual(widgets["Result"]["value"], "SUCCESS, GOLD MEDAL")
        self.assertIn("smooth", widgets["Landing"]["value"])
        self.assertEqual(widgets["Points"]["value"], "500 success, 150 landing, 100 undamaged")
        self.assertTrue(widgets["Fly again"]["focused"])
        game.key("press", "Return")
        game.step(3)
        self.assertEqual(self.game.state()["mode"]["name"], "landing-practice")
        self.assertAlmostEqual(self.player()["position"][2], begin["position"][2], delta=10)
        self.assertEqual(game.menu()["screen"], "none")

    def test_lessons(self):
        for lesson, aircraft, text in (("first-flight", "TEST_JET", "BRAKE OFF"), ("landing", "TEST_JET", "POWER"),
                                       ("stall", "TEST_JET", "POWER OFF"), ("dogfight", "TEST_FIGHTER", "ENEMY")):
            with self.subTest(lesson=lesson):
                state = self.begin("lesson", lesson=lesson, aircraft=aircraft)
                self.assertEqual((state["mode"]["lesson"], state["mode"]["step"]), (lesson, 1))
                self.assertEqual(len(state["instruments"]["messages"]), 1)
                self.assertIn(text, state["instruments"]["messages"][0])
        self.game.command("damage", state["mode"]["opponents"][0], 100, state["player"])
        self.game.step()
        result = self.game.state()["result"]
        self.assertEqual((result["outcome"], result["score"]), ("success", 0))
        with self.assertRaises(harness.CommandError):
            self.game.command("mode", "lesson", "lesson=nothing")

    def test_supply(self):
        """a truck, the key HOME and its menu fill the tanks"""
        self.begin("free-flight")
        player = self.game.state()["player"]
        x, _, z = self.player()["position"]
        self.game.command("spawn-ground", "TEST_FUEL_TRUCK", x + 15, 0, z)
        self.game.step()
        self.game.set(f"aircraft.{player}.fuel", 100)
        self.game.key("press", "home")
        self.game.step(2)
        self.game.menu("set", "Fuel", 60)
        self.game.menu("press", "OK")
        self.assertAlmostEqual(self.player()["fuel"], 1200, delta=5)

    def test_carrier(self):
        """a catapult launches, and a wire stops who comes back"""
        self.begin("free-flight", start="CARRIER", aircraft="TEST_NAVY_JET")
        self.game.step(60)
        self.assertIn("ON THE CATAPULT", " ".join(self.game.state()["instruments"]["messages"]))
        self.assertAlmostEqual(self.player()["position"][2], 15, delta=3)
        self.game.key("down", "q")
        self.game.step(120)
        self.game.key("up", "q")
        self.assertLess(math.hypot(*self.player()["velocity"]), 0.5)  # the brake holds it
        self.game.key("press", "b")
        self.game.step(180)
        self.assertGreater(self.player()["velocity"][2], 45)
        self.order("circle", "altitude=400", "speed=100")
        self.game.step(1200)
        self.order("land", "name=TEST_CARRIER")
        messages = ""
        for _ in range(900):
            self.game.step(60)
            state = self.game.state()
            messages += " ".join(state["instruments"]["messages"])
            if state["result"]["outcome"] != "none":
                break
        self.assert_outcome(state, "success", "LANDED SAFELY")
        self.assertIn("CAUGHT THE WIRE", messages)
        self.assertLess(self.player()["position"][1], -20)  # on the deck

    def test_command_line(self):
        for args, name, aircraft in (
            (["-endurance", "TEST_JET", "TEST_BASE", 1, 3, 0], "endurance", 5),  # with the wingman and 3 opponents at once
            (["-intercept", "TEST_JET", "TEST_BASE", 0, 0, 1, 1, 2, 1], "intercept", 4),
        ):
            with self.subTest(args=args), harness.fixture_game(assets=self.assets, args=map(str, args)) as game:
                game.step()
                state = game.state()
                self.assertEqual(state["mode"]["name"], name)
                self.assertEqual(state["scenery"]["name"], "TEST_BASE")
                game.step(600)
                self.assertEqual(len(game.state()["aircraft"]), aircraft)
        with harness.fixture_game(assets=self.assets, args=["-freeflight", "TEST_JET", "TEST_BASE", "AIR"]) as game:
            game.step()
            state = game.state()
            self.assertEqual((state["scenery"]["name"], state["aircraft"][state["player"]]["name"]), ("TEST_BASE", "TEST_JET"))
            self.assertLess(state["aircraft"][state["player"]]["position"][1], -700)
        for args in (["-endurance", "UFO", "TEST_BASE", 0, 1, 1], ["-freeflight", "TEST_JET", "NOWHERE", "AIR"], ["-intercept", "TEST_JET", "NOWHERE", 0, 0, 0, 0, 1, 0], ["-endurance", "TEST_JET"]):
            with self.subTest(args=args), self.assertRaises(harness.GameError):
                harness.fixture_game(assets=self.assets, args=map(str, args))

    def test_refused(self):
        for args in (("chess",), ("race", "scenery=NOWHERE"), ("free-flight", "aircraft=UFO"), ("free-flight", "laps=x"), ("race", "rounds=1")):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                self.game.command("mode", *args)
        self.game.command("mode", "none")


if __name__ == "__main__":
    harness.main()
