"""maps/ of the repository together with the user's own YSFLIGHT files, which have the ILS and the buildings."""
import os
import tempfile
import unittest
from pathlib import Path

import harness

IS_PAGE = bool(os.environ.get("OPENYSF_WEB"))
# Chrome on Android, whatever the GPU could do. What is bigger stays empty there, and says so only to those who ask
SMALL_TEXTURES = """(() => {
    const max = 4096, gl = WebGL2RenderingContext.prototype;
    const { getParameter, texStorage2D } = gl;
    gl.getParameter = function (name) { return name === this.MAX_TEXTURE_SIZE ? max : getParameter.call(this, name); };
    gl.texStorage2D = function (target, levels, format, x, y) { if (Math.max(x, y) <= max) { texStorage2D.call(this, target, levels, format, x, y); } };
    gl.getError = () => 0; // else the screenshot fails, and nobody sees what is missing
})()"""


@unittest.skipUnless(IS_PAGE, "only browsers have these limits")
class Page(unittest.TestCase):
    def test_mountains_where_textures_have_to_be_small(self):
        from web_game import WebGame
        with tempfile.TemporaryDirectory() as directory:
            pictures = [Path(directory) / name for name in ("all.png", "small.png")]
            for picture, inject in zip(pictures, ("", SMALL_TEXTURES)):
                with WebGame(size=(320, 240), inject=inject) as game:
                    game.command("load-scenery", "NICE")
                    game.step()
                    ground = game.command("surface", -41199, 26030)["y"]
                    game.set("aircraft.0.position", -41199, ground - 300, 26030)
                    game.step()
                    game.screenshot(picture)
            self.assertLess(harness.difference(*pictures), 0.01)


@unittest.skipIf(IS_PAGE, "not with a page")
class Maps(unittest.TestCase):
    def test_menu_and_saved_flight(self):
        with tempfile.TemporaryDirectory() as directory, harness.original_game() as game:
            game.menu("open", "new-flight")
            game.menu("set", "Field", "NICE")
            game.menu("set", "Start position", "CANNES_17")
            game.menu("press", "Fly")
            game.step(2)
            state = game.state()
            self.assertEqual((state["scenery"]["name"], state["aircraft"][state["player"]]["on_ground"]), ("NICE", True))
            path = Path(directory) / "flight.yfs"
            game.command("save-mission", path)
            game.command("load-scenery", "OCEAN")
            game.step(2)
            game.command("load-mission", path)
            game.step(2)
            self.assertEqual(game.state()["scenery"]["name"], "NICE")

    def test_computers_fly_over_the_alps(self):
        """from Levaldigi, 379 m above the sea, to Nice and back"""
        for start, runway in (("LEVALDIGI_21", "22L-NICE"), ("NICE_04R", "21-LEVALDIGI")):
            with self.subTest(runway=runway), harness.original_game() as game:
                game.set("settings.traffic", 0)
                game.command("load-scenery", "NICE")
                game.step()
                game.command("remove", 0)
                game.command("spawn", "F-16C_FIGHTINGFALCON")
                game.command("player", 0)
                game.command("start", start)
                game.step()
                game.command("pilot", 0, "heading", "altitude=1200")
                game.step(60 * 60)
                game.command("pilot", 0, "land", f"name={runway}")
                for _ in range(40):
                    game.step(60 * 60)
                    aircraft = game.state()["aircraft"][0]
                    if aircraft["pilot"]["phase"] in ("taxi in", "arrived") or aircraft["pilot"]["task"] == "none":
                        break
                x, _, z = aircraft["position"]
                self.assertEqual((aircraft["on_ground"], aircraft["damage"]["taken"]), (True, 0))
                touchdown = next(r for r in game.command("runways")["runways"] if r["name"] == runway)["touchdown"]
                self.assertLess(((x - touchdown[0]) ** 2 + (z - touchdown[2]) ** 2) ** 0.5, 3000)


harness.main()
