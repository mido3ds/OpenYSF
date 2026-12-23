"""Explosions, smoke, clouds, turbulence and landing lights, as they look and as scripts see them.

The fixtures have no pictures of smoke, so all but one test use the ones that the game makes up.
"""
import shutil
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

import harness

SIZE = WIDTH, HEIGHT = 160, 120


def count_fire(pixels):
    return sum(red > 180 and red > blue + 60 for red, _, blue in pixels)


def write_gray_png(path, size, value, rows=None):
    """rows: only these have that value, the others are black"""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 0, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + bytes([value if rows is None or y in rows else 0]) * size
                                                          for y in range(size)))) + chunk(b"IEND", b""))


class Effects(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.pictures = 0

    def game(self, **kwargs):
        """The player is invisible and looks to the north from 100 m above the ground."""
        game = harness.fixture_game(**{"size": SIZE, **kwargs})
        self.addCleanup(game.close)
        game.set("settings.hud", False)
        self.eye_at(game, 100)
        game.step()
        return game

    def eye_at(self, game, altitude, z=0, pitch=0):
        game.set("aircraft.0.visible", False)
        game.set("aircraft.0.position", 0, 1 - altitude, z - 2)  # COCKPITP is 0m 1m 2m
        game.set("aircraft.0.attitude", 0, pitch, 0)
        game.set("aircraft.0.velocity", 0, 0, 0)
        game.command("camera", "cockpit")

    def pixels(self, game):
        self.pictures += 1
        path = self.directory / f"{self.pictures}.png"
        game.screenshot(path)
        return harness.read_png(path)[2]

    def explode(self, game):
        index = game.command("spawn-ground", "TEST_TANK", 0, -100, 40)["index"]
        game.step()
        self.assertEqual(count_fire(self.pixels(game)), 0)
        game.command("damage-ground", index, 1000)
        game.step(20)
        return count_fire(self.pixels(game))

    def test_explosion(self):
        game = self.game()
        self.assertEqual(game.state()["effects"], {"particles": 0, "trail_points": 0})
        self.assertGreater(self.explode(game), 200)
        self.assertGreater(game.state()["effects"]["particles"], 20)

        game.step(4 * 60)
        pixels = self.pixels(game)
        self.assertLess(count_fire(pixels), 100, "only the wreck still burns")
        self.assertGreater(sum(max(pixel) < 80 for pixel in pixels[:WIDTH * 55]), 100, "black smoke in the sky")
        game.step(80 * 60)
        self.assertEqual(game.state()["effects"]["particles"], 0)

    def test_pictures_of_the_user(self):
        assets = self.directory / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        sheet = assets / "misc/particle_tile.png"
        fire = {}
        for name, value in (("dark", 1), ("white", 255), ("black", 0)):
            write_gray_png(sheet, 64, value)
            fire[name] = self.explode(self.game(assets=assets))
        self.assertEqual(fire["dark"], 0, "there is nearly nothing in that picture")
        self.assertGreater(fire["white"], 200)
        self.assertGreater(fire["black"], 200, "nobody draws a black picture, that is a damaged file")

        # some systems read what is there, and give no error
        sheet.write_bytes(sheet.read_bytes()[:50])
        self.assertGreater(self.explode(self.game(assets=assets)), 200)

        for broken in (b"", b"not a picture"):
            sheet.write_bytes(broken)
            game = self.game(assets=assets)
            self.assertGreater(self.explode(game), 200)
            self.assertIn("particle_tile.png", game.log())

    def test_flames_have_no_outline(self):
        assets = self.directory / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        write_gray_png(assets / "misc/particle_tile.png", 64, 255, rows=range(32, 40))  # the pictures of fire end at their edges
        game = self.game(assets=assets)
        index = game.command("spawn-ground", "TEST_TANK", 0, -100, 40)["index"]
        game.step()
        game.command("damage-ground", index, 1000)
        game.step(8)
        pixels = self.pixels(game)
        self.assertGreater(count_fire(pixels), 200)
        jumps = [abs(a[0] - b[0]) for a, b in zip(pixels[:WIDTH * 50], pixels[1:])]  # above the tank
        self.assertLess(max(jumps), 25)

    def test_trail_of_a_damaged_aircraft(self):
        game = self.game()
        index = game.command("spawn", "TEST_PLANE")["index"]
        game.set(f"aircraft.{index}.position", -60, -110, 80)
        game.set(f"aircraft.{index}.attitude", 270, 0, 0)  # to the east
        game.set(f"aircraft.{index}.velocity", 100, 0, 0)
        game.command("damage", index, 5)
        game.step(90)
        self.assertGreater(game.state()["effects"]["trail_points"], 10)
        with_smoke = self.pixels(game)
        game.command("load-scenery", "TEST_FIELD")
        self.assertEqual(game.state()["effects"], {"particles": 0, "trail_points": 0}, "it stays in its scenery")
        self.eye_at(game, 100)
        self.assertGreater(sum(a != b for a, b in zip(with_smoke, self.pixels(game))), 100)

    def test_clouds_with_a_volume(self):
        game = self.game()
        self.eye_at(game, 2000, pitch=-30)
        game.step()
        clear = self.pixels(game)
        game.set("environment.clouds", 0.5, 600, 1200)
        solid = self.pixels(game)
        game.set("settings.solid_clouds", False)
        flat = self.pixels(game)
        for name, a, b in (("solid", clear, solid), ("flat", clear, flat), ("their difference", solid, flat)):
            self.assertGreater(sum(p != q for p, q in zip(a, b)), WIDTH * HEIGHT / 20, name)

        game.set("settings.solid_clouds", True)
        game.set("wind", 50, 0, 0)
        game.step(20 * 60)
        self.eye_at(game, 2000, pitch=-30)
        game.step()
        self.assertGreater(sum(p != q for p, q in zip(solid, self.pixels(game))), WIDTH * HEIGHT / 20, "they go with the wind")

        # some places are inside one, where there is nothing to see
        colors = []
        for z in range(0, 20000, 500):
            self.eye_at(game, 750, z=z)
            game.step()
            colors.append(len(set(self.pixels(game))))
        self.assertLess(min(colors), 100, colors)  # thousands outside, only shades of the fog inside
        self.assertGreater(max(colors), 100, colors)

    def test_turbulence(self):
        def fly(turbulence):
            game = harness.fixture_game()
            self.addCleanup(game.close)
            game.set("environment.turbulence", turbulence)
            game.set("aircraft.0.position", 0, -1500, 0)
            game.set("aircraft.0.velocity", 0, 0, 200)
            loads = []
            for _ in range(100):
                game.step(3)
                loads.append(game.state()["aircraft"][0]["g"])
            return loads

        def shaking(loads):
            return sum(abs(a - b) for a, b in zip(loads, loads[1:]))

        calm, rough = fly(0), fly(6)
        self.assertGreater(shaking(rough), 2 * shaking(calm))
        self.assertEqual(rough, fly(6), "the same gusts each time")

    def test_landing_lights(self):
        assets = self.directory / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        shutil.copytree(harness.FIXTURES / "systems/aircraft", assets / "aircraft", dirs_exist_ok=True)
        game = self.game(assets=assets)
        index = game.command("spawn", "TEST_SYSTEMS")["index"]
        game.set(f"aircraft.{index}.position", 0, -10, 20)
        game.set(f"aircraft.{index}.attitude", 0, 0, 0)
        self.eye_at(game, 60, pitch=-20)
        ground = slice(WIDTH * 60, None)
        added = {}
        for night in (0, 1):
            game.set("environment.night", night)
            found = []
            for light in (0, 1):
                game.set(f"aircraft.{index}.landing_lights", light)
                game.step()
                game.set(f"aircraft.{index}.position", 0, -10, 20)
                found.append(self.pixels(game)[ground])
            added[night] = sum(b[1] > a[1] + 10 for a, b in zip(*found))
        self.assertGreater(added[1], 200, "green ground in front of it")
        self.assertLess(added[0], added[1] / 4, "nobody sees that by day")

    def test_driver_has_nothing_to_say(self):
        game = self.game()
        game.set("environment.clouds", 0.5, 50, 300)
        game.set("environment.night", True)
        self.explode(game)
        for word in ("unloadable", "GL_INVALID", "opengl error", "particle_tile.png"):
            self.assertNotIn(word, game.log())


harness.main()
