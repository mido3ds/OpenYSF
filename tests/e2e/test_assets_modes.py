"""Game modes with the original aircraft and sceneries: all begin, and what they bring fits."""
import math
import unittest

import harness


class OriginalModes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = harness.original_game()
        cls.addClassCleanup(cls.game.close)
        cls.game.command("set", "settings.traffic", 0)

    def begin(self, name, **settings):
        self.game.command("mode", name, *(f"{key.replace('_', '-')}={value}" for key, value in settings.items()))
        self.game.step()
        return self.game.state()

    def test_race_courses(self):
        for scenery, gates, longest in (("RACING_VALLEY", 28, 60000), ("RACING_DESERT", 22, 80000)):
            with self.subTest(scenery=scenery):
                state = self.begin("race", scenery=scenery, aircraft="F-18C_HORNET", opponents=2)
                race = state["mode"]["race"]
                self.assertEqual(race["gates"], gates)
                x, _, z = state["aircraft"][state["player"]]["position"]
                gate = race["racers"][0]["next_gate"]
                self.assertLess(math.hypot(gate[0] - x, gate[2] - z), 5000)

                self.game.step(60 * 60)
                state = self.game.state()
                for racer in state["mode"]["race"]["racers"][1:]:
                    self.assertGreater(racer["passed"], 0)
                    self.assertFalse(state["aircraft"][racer["aircraft"]]["damage"]["destroyed"])

    def test_race_of_slow_jets(self):
        """their real wings carry less than the original ones, and still nobody misses gates by wide turns or hits a hill"""
        for aircraft, gates in (("A-10A_THUNDERBOLT2", 9), ("A-6_INTRUDER", 8)):
            with self.subTest(aircraft=aircraft):
                self.begin("race", scenery="RACING_VALLEY", aircraft=aircraft, opponent=aircraft, opponents=3, laps=9, opponent_level=2)
                self.game.step(60 * 240)
                state = self.game.state()
                for racer in state["mode"]["race"]["racers"][1:]:
                    self.assertGreaterEqual(racer["passed"], gates)
                    self.assertFalse(state["aircraft"][racer["aircraft"]]["damage"]["destroyed"])

    def test_opponents_fit_to_the_player(self):
        for aircraft, jets in (("F-15C_EAGLE", True), ("P-51_MUSTANG", False)):
            with self.subTest(aircraft=aircraft):
                state = self.begin("air-combat", scenery="AOMORI", aircraft=aircraft, opponents=5)
                names = {state["aircraft"][index]["name"] for index in state["mode"]["opponents"]}
                old = {"A6M5_ZERO", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "P-51_MUSTANG"}
                self.assertEqual(bool(names & old), not jets, names)

    def test_waves(self):
        for name, settings in (("intercept", {"heavy": 1, "escort": 1}), ("ground-to-air", {}), ("close-air-support", {})):
            with self.subTest(mode=name):
                self.begin(name, scenery="AOMORI", aircraft="F-15C_EAGLE", opponents=3, **settings)
                self.game.step(60 * 10)
                mode = self.game.state()["mode"]
                self.assertEqual(mode["wave"], 1)
                self.assertEqual(mode["opponents_left"], 5 if settings else 3)
                self.assertGreater(mode["facilities"], 10)
                self.assertEqual(mode["facilities_lost"], 0)

    def test_islands_and_seas(self):
        for scenery in ("ATOLL", "PACIFIC_ATOLL"):  # its airfield is a ground object, high in a mountain
            with self.subTest(scenery=scenery):
                state = self.begin("ground-to-air", scenery=scenery)
                self.assertEqual(state["mode"]["facilities"], 2)
                self.assertLess(state["vehicle"]["position"][1], -500)
        for mode, scenery in (("ground-to-air", "OCEAN"), ("close-air-support", "OCEAN"), ("close-air-support", "ATOLL"), ("intercept", "SMALL")):
            with self.subTest(mode=mode, scenery=scenery):
                state = self.begin(mode, scenery=scenery, aircraft="F-15C_EAGLE")
                self.assertNotIn("mode", state)  # nobody can play it there, and it says why
                self.assertIn("take another one", " ".join(state["instruments"]["messages"]))

    def test_landing_practice(self):
        state = self.begin("landing-practice", scenery="RACING_DESERT", aircraft="F-15C_EAGLE")
        self.assertEqual(state["mode"]["name"], "landing-practice")
        for scenery, aircraft, runway, why in (
            ("RACING_DESERT", "F-15C_EAGLE", 1, "HILLS ARE BEFORE THIS RUNWAY"),
            ("AOMORI", "CONCORDE", 6, "FAR TOO SHORT"),
            ("OCEAN", "F-18C_HORNET", 0, "NO SUCH RUNWAY ON LAND"),  # there are only ships
        ):
            with self.subTest(scenery=scenery):
                state = self.begin("landing-practice", scenery=scenery, aircraft=aircraft, runway=runway)
                self.assertNotIn("mode", state)
                self.assertIn(why, " ".join(state["instruments"]["messages"]).upper())

    def test_carrier(self):
        state = self.begin("free-flight", scenery="OCEAN", aircraft="F-18C_HORNET", start="ON_CARRIER_1")
        player = state["player"]
        self.game.step(60)
        self.assertIn("ON THE CATAPULT", " ".join(self.game.state()["instruments"]["messages"]))
        begin = self.game.state()["aircraft"][player]["position"]
        self.game.key("down", "q")
        self.game.step(120)
        self.game.key("up", "q")

        def on_ship():
            place = self.game.state()["aircraft"][player]["position"]
            ships = self.game.command("ground-objects")["ground_objects"]
            return min((math.dist(place, ship["position"]) for ship in ships if ship["name"] == "AIRCRAFTCARRIER"))

        place = on_ship()
        self.game.command("set", f"aircraft.{player}.afterburner", 1)
        self.game.step(300)  # stronger than the brakes, but a bar holds it
        self.assertAlmostEqual(on_ship(), place, delta=0.1)
        self.game.key("press", "b")  # who stands on a ship has the brakes on
        self.game.step(240)
        plane = self.game.state()["aircraft"][player]
        self.assertGreater(math.dist(begin, plane["position"]), 50)
        self.assertGreater(math.hypot(*plane["velocity"]), 60)
        self.game.command("pilot", player, "circle", "altitude=600", "speed=150")
        self.game.step(60 * 30)
        plane = self.game.state()["aircraft"][player]
        self.assertFalse(plane["damage"]["destroyed"], plane["damage"])
        self.assertLess(plane["position"][1], -100)


if __name__ == "__main__":
    harness.main()
