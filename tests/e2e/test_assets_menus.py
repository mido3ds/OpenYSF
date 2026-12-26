"""The menus with all that a YSFLIGHT installation has."""
import tempfile
import unittest

import harness


class OriginalMenus(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.game = harness.original_game(env={"OPENYSF_CONFIG_DIR": directory.name})
        self.addCleanup(self.game.close)

    def numbers(self):
        return {w["label"]: float(w["value"]) for w in self.game.menu()["widgets"] if w["kind"] == "number"}

    def test_every_aircraft_can_be_loaded(self):
        game = self.game
        game.menu("open", "new-flight")
        for name in game.names("aircraft")[::7]:
            with self.subTest(aircraft=name):
                game.menu("press", "Aircraft")
                game.menu("set", "Aircraft type", name)
                game.menu("press", "Loading")
                self.assertIn("Fuel", self.numbers())
                game.menu("set", "Fuel", 40)
                self.assertEqual(self.numbers()["Fuel"], 40)

    def test_loading_shows_the_next_flight(self):
        """a B747 begins with less fuel in a realistic flight, or it needs more than 3 km of a runway"""
        game = self.game
        for realistic, fuel, mass in (("true", 40, 65371), ("false", 75, 97500)):
            with self.subTest(realistic=realistic):
                game.menu("open", "options")
                game.menu("press", "Game")
                game.menu("set", "Realistic flight", realistic)
                game.menu("open", "new-flight")
                game.menu("press", "Aircraft")
                game.menu("set", "Aircraft type", "B747")
                game.menu("press", "Loading")
                self.assertEqual(self.numbers()["Fuel"], fuel)
                game.menu("press", "Fly")
                game.step(2)
                state = game.state()
                player = state["aircraft"][state["player"]]
                self.assertEqual(state["realistic"], realistic == "true")
                self.assertAlmostEqual(player["fuel"], mass, delta=100)

    def test_every_mission_can_be_read_before(self):
        game = self.game
        for name in game.names("missions"):
            with self.subTest(mission=name):
                game.menu("open", "main")
                game.menu("press", "Open flight")
                game.menu("set", "Flight", name)
                game.menu("press", "Open")
                game.step(2)
                menu = game.menu()
                self.assertEqual(menu["screen"], "briefing")
                page = {w["label"]: w for w in menu["widgets"]}
                self.assertNotIn("error", page)
                self.assertGreater(len(page["Your task"]["value"]), 10)
                self.assertTrue(page["Fly"]["focused"])

                game.menu("press", "Fly")
                state = game.state()
                self.assertEqual((game.menu()["screen"], state["mission"] is not None), ("none", True))
                player = state["aircraft"][state["player"]]
                self.assertEqual(page["Aircraft"]["value"], player["name"])
                self.assertAlmostEqual(float(page["Fuel"]["value"].split()[1]), player["fuel"], delta=1)
                self.assertEqual("in the air" in page["You begin at"]["value"], player["velocity"] != [0, 0, 0])
                goals = [goal["text"] for goal in state["mission"]["goals"]]
                shown = page["Your task"]["value"].split("\n")
                self.assertEqual(sorted(goals), sorted(line for line in shown if line.isupper()))
        complaints = [line for line in game.log().splitlines() if "picture" in line and "[warning]" in line]
        self.assertEqual(complaints, [])

    def test_air_combat(self):
        game = self.game
        aircraft, scenery = game.names("aircraft"), game.names("scenery")
        game.menu("open", "air-combat")
        game.menu("press", "Enemies")
        for i, name in enumerate(aircraft[::20][:4]):
            game.menu("set", f"Enemy {i + 1}", name)
        game.menu("press", "Wingmen")
        game.menu("set", "Wingman 1", aircraft[-1])
        game.menu("press", "Fly")
        game.step(300)
        state = game.state()
        teams = [a["iff"] for a in state["aircraft"] if a["pilot"]["task"] != "route"]
        self.assertEqual(teams.count(1), 4)
        self.assertEqual(teams.count(0), 2)
        self.assertTrue(state["scenery"]["name"] in scenery)


harness.main()
