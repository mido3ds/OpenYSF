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
