"""Terrains, pictures on them, and what the ground is, with made up sceneries."""
import base64
import shutil
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

import harness

# A blue square of 2 km on the ground, and in it a red one that is only seen from less than 1000 m. Then a quad whose
# color goes from black in the south to white in the north, 2 km to the east. To the west is one with a texture, and a white one.
SHAPES = """FIELD
TEXMAN TEXTURE "sign"
TEXMAN TEXTUREFORMAT .png
TEXMAN TEXTUREFILTER NEAREST
TEXMAN TEXTUREDATA 1
TEXMAN {png}
TEXMAN ENDTEXTURE
GND 0 128 0
SKY 0 0 255

PCK "shapes.pc2" 50
Pict2
QDR
COL 0 0 255
VER -1000.00 -1000.00
VER 1000.00 -1000.00
VER 1000.00 1000.00
VER -1000.00 1000.00
ENDO
QDR
DST 1000.00
COL 255 0 0
VER -100.00 -100.00
VER 100.00 -100.00
VER 100.00 100.00
VER -100.00 100.00
ENDO
GQS
COL 0 0 0
CL2 255 255 255
VER 2000.00 -100.00
VER 2000.00 100.00
VER 2200.00 -100.00
VER 2200.00 100.00
ENDO
QDR
TXL "sign"
COL 255 255 255
VER -2200.00 -100.00
TXC 0.00 0.00
VER -2000.00 -100.00
TXC 1.00 0.00
VER -2000.00 100.00
TXC 1.00 1.00
VER -2200.00 100.00
TXC 0.00 1.00
ENDO
QDR
COL 255 255 255
VER -3200.00 -100.00
VER -3000.00 -100.00
VER -3000.00 100.00
VER -3200.00 100.00
ENDO
ENDPICT

PC2
FIL "shapes.pc2"
POS 0.00 0.00 0.00 0 0 0
ID 0
END
"""


def png_with_palette():
    """5 pixels, the first 3 are red and the others green"""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", 5, 1, 8, 3, 0, 0, 0))
        + chunk(b"PLTE", bytes([255, 0, 0, 0, 255, 0]))
        + chunk(b"IDAT", zlib.compress(bytes([0, 0, 0, 0, 1, 1])))
        + chunk(b"IEND", b"")
    )


def is_runway(color):
    """hills.fld has a dark gray one, the glass of the cockpit gives it a tint"""
    return max(color) < 70 and max(color) - min(color) < 20


class Scenery(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.directory = Path(directory.name)
        cls.assets = cls.directory / "assets"
        shutil.copytree(harness.FIXTURES, cls.assets)
        (cls.assets / "scenery/shapes.fld").write_text(SHAPES.format(png=base64.b64encode(png_with_palette()).decode()))
        (cls.assets / "scenery/sce_more.lst").write_text(
            "HILLS scenery/hills.fld scenery/hills.stp\n"
            "SHAPES scenery/shapes.fld scenery/starts.stp\n"
        )

    def game(self, scenery):
        game = harness.fixture_game(assets=self.assets)
        self.addCleanup(game.__exit__, None, None, None)
        game.command("load-scenery", scenery)
        game.set("settings.hud", False)
        game.set("settings.fog", False)
        game.command("camera", "cockpit")
        return game

    def color_ahead(self, game, position, pitch=-90):
        """what is in the middle of the picture, seen from there"""
        game.set("aircraft.0.visible", False)
        x, y, z = position
        game.set("aircraft.0.position", x, y, z)
        game.set("aircraft.0.velocity", 0, 0, 0)
        game.set("aircraft.0.attitude", 0, pitch, 0)
        game.step()
        game.screenshot(self.directory / "picture.png")
        width, height, pixels = harness.read_png(self.directory / "picture.png")
        return pixels[height // 2 * width + width // 2]

    def test_surface(self):
        game = self.game("HILLS")
        plateau = game.command("surface", 1150, 580)
        self.assertAlmostEqual(plateau["y"], -80, places=2)
        self.assertEqual((plateau["area"], plateau["region"]), ("land", "runway"))
        self.assertEqual(game.command("surface", 5000, 0)["area"], "water")

    def test_runway_on_a_plateau(self):
        game = self.game("HILLS")
        for height in (4, 100, 5000):
            with self.subTest(height=height):
                self.assertTrue(is_runway(self.color_ahead(game, (1500, -80 - height, 500))))
                self.assertFalse(is_runway(self.color_ahead(game, (1500, -80 - height, 800))))
        self.assertTrue(is_runway(self.color_ahead(game, (1500, -85, 350), pitch=-3)))

        # not from below, the wall of the plateau is in front of it
        self.assertFalse(is_runway(self.color_ahead(game, (1500, -40, -500), pitch=5)))

    def test_shapes(self):
        game = self.game("SHAPES")
        red, _, blue = self.color_ahead(game, (0, -500, 0))
        self.assertGreater(red, blue)
        red, _, blue = self.color_ahead(game, (0, -1500, 0))
        self.assertGreater(blue, red, "seen from farther than its DST")

        south, middle, north = (self.color_ahead(game, (2100, -200, z))[0] for z in (-90, 0, 90))
        self.assertLess(south + 50, middle)
        self.assertLess(middle + 50, north)

    def test_texture(self):
        game = self.game("SHAPES")
        red, green, _ = self.color_ahead(game, (-2180, -200, 0))
        self.assertGreater(red, green + 100)
        red, green, _ = self.color_ahead(game, (-2020, -200, 0))
        self.assertGreater(green, red + 100)
        red, green, blue = self.color_ahead(game, (-3100, -200, 0))
        self.assertLess(max(red, green, blue) - min(red, green, blue), 60, "the next shape has no texture")


harness.main()
