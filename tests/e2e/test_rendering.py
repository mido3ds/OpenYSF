"""What things look like: light, night, fog, transparency, lamps, shadows, clouds and the horizon.

The models are made here and put beside a copy of tests/fixtures. The tests compare averages and counts of pixels and
allow for some error, because drivers don't round the same way.
"""
import math
import shutil
import tempfile
import unittest
from pathlib import Path

import harness

SIZE = WIDTH, HEIGHT = 160, 120
WHITE, RED, GREEN, BLUE = (255, 255, 255), (255, 0, 0), (0, 255, 0), (0, 0, 255)


def face(corners, color, normal=(0, 0, 0), bright=False, smooth=False):
    return {"corners": corners, "color": color, "normal": normal, "bright": bright, "smooth": smooth}


def quad(color, half=5, z=0, x=0, tilt=0, **kwargs):
    """A square that looks to the south, where the camera is. tilt: metres that its lower edge is ahead of the upper one."""
    normal = (0, tilt, -2 * half)
    return face([(x - half, -half, z - tilt / 2), (x - half, half, z + tilt / 2),
                 (x + half, half, z + tilt / 2), (x + half, -half, z - tilt / 2)], color, kwargs.pop("normal", normal), **kwargs)


def srf(faces, transparent=None, lamps=()):
    """transparent: {index of a face: 0 opaque .. 255 invisible}"""
    vertices = "".join(f"V {x} {y} {z}{' R' if f['smooth'] else ''}\n" for f in faces for x, y, z in f["corners"])
    text, first = "", 0
    for f in faces:
        count = len(f["corners"])
        text += "F\nC {} {} {}\n".format(*f["color"]) + ("B\n" if f["bright"] else "")
        text += "N {} {} {} {} {} {}\n".format(*f["corners"][0], *f["normal"])
        text += "V " + " ".join(str(first + i) for i in range(count)) + "\nE\n"
        first += count
    if transparent:
        text += "ZA" + "".join(f" {i} {alpha}" for i, alpha in transparent.items()) + "\n"
    if lamps:
        text += "ZL" + "".join(f" {i}" for i in lamps) + "\n"
    return "SURF\n" + vertices + text


def dnm(meshes):
    """meshes: [(name, animation class, srf, names of children), ...]"""
    text = "DYNAMODEL\nDNMVER 1\n"
    for name, _, body, _ in meshes:
        text += f"PCK {name}.srf {len(body.splitlines())}\n{body}\n"
    for name, animation, _, children in meshes:
        text += f'SRF "{name}"\nFIL {name}.srf\nCLA {animation}\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH {len(children)}\n'
        text += "".join(f'CLD "{child}"\n' for child in children) + "END\n"
    return text + "END\n"


def near(pixel, color, tolerance=12):
    return all(abs(a - b) <= tolerance for a, b in zip(pixel, color))


def mountain():
    """a scenery with grass, and a mountain of 900 m from 1000 to 5000 m north of its middle"""
    def height(x, z):
        return 900 if (x, z) == (2, 2) else 300 if 0 < x < 4 and 0 < z < 4 else 0

    lines = ["TerrMesh", "NBL 4 4", "TMS 1000.00 1000.00"]
    for z in range(5):
        lines += [f"BLO {height(x, z):.2f}" + (" R 1 0 128 0 1 0 128 0" if x < 4 and z < 4 else "") for x in range(5)]
    lines += ["END", "", ""]
    return "\n".join(["FIELD", "GND 0 128 0", "DEFAREA LAND", f'PCK "mountain.ter" {len(lines)}', *lines,
                      "TER", "FIL mountain.ter", "POS -2000.00 0.00 1000.00 0 0 0", "END", "ENDF", ""])


def brightness(pixels):
    return sum(map(sum, pixels)) / (3 * len(pixels))


class Rendering(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.assets = self.directory / "assets"
        shutil.copytree(harness.FIXTURES, self.assets)
        self.pictures = 0

    def add_ground_object(self, name, model, dat=""):
        file = f"ground/{name.lower()}.{'dnm' if model.startswith('DYNAMODEL') else 'srf'}"
        (self.assets / file).write_text(model)
        (self.assets / f"ground/{name.lower()}.dat").write_text(f"IDENTIFY {name}\n{dat}")
        with open(self.assets / "ground/ground_e2e.lst", "a") as out:
            out.write(f"ground/{name.lower()}.dat {file} aircraft/tetra.srf\n")

    def add_aircraft(self, name, faces):
        dat = (self.assets / "aircraft/plane.dat").read_text()
        (self.assets / f"aircraft/{name.lower()}.dnm").write_text(dnm([("body", 0, srf(faces), [])]))
        (self.assets / f"aircraft/{name.lower()}.dat").write_text(dat.replace("IDENTIFY TEST_PLANE", f"IDENTIFY {name}"))
        with open(self.assets / "aircraft/aircraft.lst", "a") as out:
            out.write("aircraft/{0}.dat aircraft/{0}.dnm aircraft/tetra.srf aircraft/tetra.srf\n".format(name.lower()))

    def game(self, **kwargs):
        game = harness.fixture_game(assets=self.assets, **{"size": SIZE, **kwargs})
        self.addCleanup(game.close)
        game.set("settings.hud", False)
        return game

    def eye_at(self, game, altitude):
        """look to the north from there: from the cockpit of the player, who is invisible and at (0, altitude, 0)"""
        game.set("aircraft.0.visible", False)
        game.set("aircraft.0.position", 0, 1 - altitude, -2)  # COCKPITP is 0m 1m 2m
        game.set("aircraft.0.attitude", 0, 0, 0)
        game.set("aircraft.0.velocity", 0, 0, 0)
        game.command("camera", "cockpit")

    def pixels(self, game):
        self.pictures += 1
        path = self.directory / f"{self.pictures}.png"
        game.screenshot(path)
        return harness.read_png(path)[2]

    def center(self, pixels, half=2):
        """average color around the center"""
        rows = range(HEIGHT // 2 - half, HEIGHT // 2 + half)
        area = [pixels[y * WIDTH + x] for y in rows for x in range(WIDTH // 2 - half, WIDTH // 2 + half)]
        return [sum(channel) / len(area) for channel in zip(*area)]

    def look_at(self, *names, altitude=1000, distance=20, **settings):
        """a game that looks at the ground objects"""
        game = self.game()
        for path, value in settings.items():
            game.set(path.replace("__", "."), value)
        self.eye_at(game, altitude)
        for name in names:
            game.command("spawn-ground", name, 0, -altitude, distance)
        game.step()
        return game

    def test_light_comes_from_above(self):
        self.add_ground_object("ROOF", srf([quad((200, 200, 200), tilt=10)]))
        self.add_ground_object("BELLY", srf([quad((200, 200, 200), tilt=-10)]))
        self.add_ground_object("ROOF_REVERSED", srf([{**(f := quad((200, 200, 200), tilt=10)), "corners": f["corners"][::-1]}]))
        roof, belly, reversed_roof = (self.center(self.pixels(self.look_at(name))) for name in ("ROOF", "BELLY", "ROOF_REVERSED"))
        self.assertGreater(roof[0], 180)
        self.assertLess(belly[0], 100)
        self.assertGreater(belly[0], 40, "it isn't black, the sky lights it")
        self.assertTrue(near(roof, reversed_roof), "N says where the front is, not the order of the vertices")

    def test_smooth_vertices(self):
        for smooth in (False, True):
            # a ridge that comes to the camera, its corners at the same places
            sides = [face([(0, -8, -4), (0, 8, -4), (x, 8, 4), (x, -8, 4)], (200, 200, 200), (x, 0, -8), smooth=smooth) for x in (-8, 8)]
            text = srf(sides).splitlines()
            # both faces take the vertices of the ridge from the first one
            text = "\n".join(line.replace("V 4 5 6 7", "V 0 1 6 7") for line in text) + "\n"
            self.add_ground_object(f"RIDGE_{smooth}".upper(), text, "MAXSPEED 40km/h\n")  # not as stained as a building
        changes = {}
        for name in ("RIDGE_FALSE", "RIDGE_TRUE"):
            game = self.look_at(name)
            game.set("settings.antialiasing", 0)
            game.set("settings.fog", False)
            game.set("settings.detail", 0)  # no panels
            side = [brightness([pixel]) for pixel in self.pixels(game)[HEIGHT // 2 * WIDTH:][40:WIDTH // 2 - 2]]
            changes[name] = abs(sum(side[:10]) - sum(side[-10:])) / 10
        self.assertGreater(changes["RIDGE_TRUE"], 2 * changes["RIDGE_FALSE"], "the light changes from one side of the surface to the other")

    def test_paint_mirrors_the_sky(self):
        # one looks along a dark roof, which mirrors the sky as far as it's painted. Buildings are bare
        for name, dat in ("BUILDING", ""), ("TRUCK", "MAXSPEED 40km/h\n"):
            self.add_ground_object(name, srf([quad((60, 20, 20), tilt=100)]), dat)
        building, truck = (self.center(self.pixels(self.look_at(name, distance=60))) for name in ("BUILDING", "TRUCK"))
        self.assertGreater(truck[2], building[2] + 15)
        self.assertGreater(truck[2] - building[2], truck[0] - building[0], "the sky is blue")

    def test_panels(self):
        # a slope of painted plates has lines, but not where nobody could see them
        self.add_ground_object("SHIP", srf([quad((180, 180, 180), half=12, tilt=24)]), "MAXSPEED 40km/h\n")

        def shades(distance, detail):
            """the darkest and the mean of the pixels around the middle"""
            game = self.look_at("SHIP", distance=distance, settings__detail=detail, settings__shadows=False)
            pixels = self.pixels(game)
            half = min(HEIGHT // 2, int(HEIGHT * 8 / distance))
            area = [brightness([pixels[y * WIDTH + x]]) for y in range(HEIGHT // 2 - half, HEIGHT // 2 + half) for x in range(WIDTH // 2 - half, WIDTH // 2 + half)]
            return min(area), sum(area) / len(area)

        (plain, plain_mean), (line, mean) = shades(3, 0), shades(3, 2)
        self.assertLess(line, plain - 10, "there are lines")
        self.assertLess(abs(mean - plain_mean), 5, "but it's as bright as before")
        (plain, _), (far, _) = shades(80, 0), shades(80, 2)
        self.assertLess(abs(far - plain), 5, "they fade before they flicker")

    def test_damage(self):
        self.add_aircraft("PLATE", [quad((220, 220, 220)), quad((220, 220, 220), half=1, z=10)])
        for detail in 0, 2:
            game = self.game()
            game.set("settings.detail", detail)
            index = game.command("spawn", "PLATE")["index"]

            def picture():
                self.eye_at(game, 1000)
                game.set(f"aircraft.{index}.position", 0, -1000, 14)
                game.set(f"aircraft.{index}.attitude", 0, 0, 0)
                game.step()
                return self.pixels(game)

            clean = picture()
            game.set(f"aircraft.{index}.visible", False)
            behind = picture()
            game.set(f"aircraft.{index}.visible", True)
            game.set(f"aircraft.{index}.position", 5000, -1000, 0)  # the smoke of the hit stays there
            game.command("damage", index, 0.9 * game.state()["aircraft"][index]["damage"]["strength"])
            game.step(2)
            hurt = picture()
            differs = [i for i, color in enumerate(hurt) if i % WIDTH < WIDTH // 2 and not near(color, clean[i], 25)]  # its smoke is at the right
            self.assertTrue(100 < len(differs) < len(clean) / 8, f"{len(differs)} pixels, and not all of it")
            self.assertTrue(any(near(hurt[i], behind[i]) and not near(clean[i], behind[i], 60) for i in differs), "one sees through a hole")
            self.assertTrue(any(max(hurt[i]) < max(clean[i]) / 2 for i in differs), "soot around it")
            game.command("respawn", index)
            game.step()
            self.assertFalse([i for i, color in enumerate(picture()) if not near(color, clean[i], 25)], "a new one is clean")
            game.close()

    def test_round_aircraft(self):
        # a barrel of 8 faces that shows its flat end. It gets as big as its circle if the file says that its light is round, but not at Detail Low
        def barrel(smooth):
            ring = [(4 * math.cos(math.radians(45 * i)), 4 * math.sin(math.radians(45 * i))) for i in range(8)]
            ends = [face([(x, y, z) for x, y in ring], (200, 60, 60), (0, 0, z)) for z in (-2, 2)]
            return ends + [face([(*a, -2), (*b, -2), (*b, 2), (*a, 2)], (200, 60, 60), (a[0] + b[0], a[1] + b[1], 0), smooth=smooth) for a, b in zip(ring, ring[1:] + ring[:1])]

        for name, smooth in ("HARD", False), ("ROUND", True):
            self.add_aircraft(name, barrel(smooth))
            sizes = []
            for detail in 0, 1, 2:
                game = self.game()
                game.set("settings.detail", detail)
                index = game.command("spawn", name)["index"]
                self.eye_at(game, 1000)
                game.set(f"aircraft.{index}.position", 0, -1000, 14)
                game.set(f"aircraft.{index}.attitude", 0, 0, 0)
                game.step()
                sizes.append(sum(red > 1.5 * green for red, green, _ in self.pixels(game)))
                game.close()
            octagon = sizes[0]
            self.assertGreater(octagon, 1000)
            for size in sizes[1:]:  # a circle is 11% bigger
                self.assertTrue(1.06 < size / octagon < 1.13 if smooth else 0.99 < size / octagon < 1.01, f"{name}: {sizes}")

    def test_glass(self):
        body = quad((90, 90, 90), half=40, z=30)
        self.add_ground_object("GLASS", srf([quad((0, 0, 255)), body]), "MAXSPEED 40km/h\n")
        self.add_ground_object("BLUE", srf([quad((0, 0, 255), half=5), quad((0, 0, 255), half=40, z=30)]), "MAXSPEED 40km/h\n")
        glass, paint = (self.center(self.pixels(self.look_at(name))) for name in ("GLASS", "BLUE"))
        self.assertLess(glass[2], 0.75 * paint[2], "one looks into the dark behind it")
        self.assertGreater(glass[2], glass[0], "it keeps its color")

    def test_walls_are_not_new(self):
        self.add_ground_object("WALL", srf([quad((200, 200, 200), half=6)]))
        self.add_ground_object("NEW_WALL", srf([quad((200, 200, 200), half=6)]), "MAXSPEED 40km/h\n")
        spots = {}
        for name in ("WALL", "NEW_WALL"):
            pixels = self.pixels(self.look_at(name))
            row = lambda y: pixels[y * WIDTH + 50:(y + 1) * WIDTH - 50]
            spots[name] = max(map(sum, row(30))) - min(map(sum, row(30)))
            self.assertGreater(brightness(row(30)), 1.1 * brightness(row(100)), "dirty where it stands on the ground")
            self.assertLess(abs(brightness(row(30)) / brightness(row(HEIGHT // 2 + 5)) - 1), 0.05, "but not up to its origin, which is in its middle")
        self.assertGreater(spots["WALL"], 1.5 * spots["NEW_WALL"])

    def test_shadows_in_the_cockpit(self):
        """a wall ahead of the pilot, and a plate that nobody sees, above the left half of the cockpit. The sun is behind and above"""
        wall = face([(-2, -1, 4), (-2, 3, 4), (2, 3, 4), (2, -1, 4)], (128, 128, 128), (0, 0, -1))
        plate = face([(-2, 3, 1), (-2, 3, 3), (0, 3, 3), (0, 3, 1)], (128, 128, 128), (0, -1, 0))
        (self.assets / "aircraft/cockpit.srf").write_text(srf([wall, plate]))
        planes = self.assets / "aircraft/aircraft.lst"
        planes.write_text(planes.read_text().replace("aircraft/tetra.srf aircraft/tetra.srf", "aircraft/tetra.srf aircraft/cockpit.srf", 1))
        game = self.game()
        self.eye_at(game, 1000)
        game.set("aircraft.0.visible", True)
        game.set("settings.light_dir", 0, -0.7, -0.7)

        def halves(detail=1, heading=0):
            game.set("settings.detail", detail)
            game.set("aircraft.0.attitude", heading, 0, 0)
            game.set("aircraft.0.velocity", 0, 0, 0)
            game.step()
            rows = [self.pixels(game)[y * WIDTH:(y + 1) * WIDTH] for y in (50, 60, 70)]
            return [brightness([p for row in rows for p in row[middle - 5:middle + 5]]) for middle in (40, 80, 120)]

        left, _, right = halves()
        self.assertLess(left, right - 30)
        self.assertGreater(left, 20)  # the sky and what lit walls scatter
        # the shadow moves over the wall when the aircraft turns
        turned = [halves(heading=heading) for heading in (-25, 25)]
        self.assertGreater(abs(turned[0][1] - turned[1][1]), 30, turned)
        left, _, right = halves(detail=0)
        self.assertAlmostEqual(left, right, delta=6)

    def test_buildings_have_windows(self):
        corners = [(-30, 0, 0), (30, 0, 0), (30, 0, 30), (-30, 0, 30)]
        block = [face([a, b, (b[0], 24, b[2]), (a[0], 24, a[2])], (200, 200, 200)) for a, b in zip(corners, corners[1:] + corners[:1])]
        self.add_ground_object("HOUSE", srf(block))
        self.add_ground_object("TRUCK", srf(block), "MAXSPEED 40km/h\n")
        share = {}
        for name in ("HOUSE", "TRUCK"):
            for detail in (0, 2):
                game = self.game()
                game.set("settings.detail", detail)
                self.eye_at(game, 12)
                game.command("spawn-ground", name, 0, 0, 40)
                game.step()
                for hour in (12, 24):
                    game.set("environment.hour", hour)
                    pixels = self.pixels(game)
                    wall = [sum(pixels[y * WIDTH + x]) / 3 for y in range(40, 80) for x in range(50, 110)]
                    middle = sorted(wall)[len(wall) * 3 // 4 if hour == 12 else len(wall) // 4]
                    share[name, detail, hour] = sum(abs(p - middle) > 40 for p in wall) / len(wall)
        self.assertTrue(0.1 < share["HOUSE", 2, 12] < 0.5, f"dark windows by day, {share}")
        self.assertTrue(0.03 < share["HOUSE", 2, 24] < 0.3, f"some are lit by night, {share}")
        for (name, detail, _), part in share.items():
            if name == "TRUCK" or detail == 0:
                self.assertEqual(part, 0, share)

    def test_what_shines_glows(self):
        """in front of the sky, at Detail High compared with Low"""
        flame = srf([quad((255, 60, 30), half=0.2, bright=True)])
        body = srf([quad((20, 20, 20), half=0.6, z=1)])
        (self.assets / "aircraft/flame.dnm").write_text(dnm([("body", 0, body, []), ("flame", 2, flame, [])]))
        dat = (self.assets / "aircraft/plane.dat").read_text().replace("TEST_PLANE", "FLAME")
        (self.assets / "aircraft/flame.dat").write_text(dat)
        (self.assets / "aircraft/aircraft_e2e.lst").write_text("aircraft/flame.dat aircraft/flame.dnm aircraft/tetra.srf aircraft/tetra.srf\n")
        self.add_ground_object("LAMP", srf([quad(WHITE, half=0.1, bright=True)], lamps=[0]))
        self.add_ground_object("WALL", srf([quad(WHITE, half=3)]))
        self.add_ground_object("SIGN", srf([quad(WHITE, half=3, bright=True)]))

        def glow(game, light):
            """how much brighter light() makes the sky beside it, at High. It doesn't at Low, that is how to know what is beside it"""
            pictures = []
            for is_there in (False, True):
                if is_there:
                    light()
                for detail in (0, 2):
                    game.set("settings.detail", detail)
                    pictures.append(self.pixels(game)[:WIDTH * HEIGHT // 2])
            beside = [(high, high_lit) for low, high, low_lit, high_lit in zip(*pictures) if low == low_lit]
            self.assertTrue(WIDTH * HEIGHT / 20 < len(beside) < WIDTH * HEIGHT / 2, "something is in the picture, but not everywhere")
            return brightness([lit for _, lit in beside]) - brightness([dark for dark, _ in beside])

        def spawn(name):
            return lambda: (game.command("spawn-ground", name, 0, -1002, 20), game.step())

        def flame(burner, distance=8):
            game.command("spawn", "FLAME")
            for path, value in (("throttle", 1), ("afterburner", burner), ("position", (0, -1002, distance)), ("velocity", (0, 0, 0))):
                game.set(f"aircraft.1.{path}", *(value if isinstance(value, tuple) else (value,)))
            game.step()

        for name, hour, light, is_glowing in (
                ("lamp by night", 24, spawn("LAMP"), True), ("lamp by day", 12, spawn("LAMP"), True), ("flame", 24, lambda: flame(1), True),
                ("fire", 24, lambda: (flame(0, distance=150), game.command("damage", 1, 1000), game.step(5)), True), ("no flame", 24, lambda: flame(0), False),
                ("white wall", 12, spawn("WALL"), False), ("sign", 24, spawn("SIGN"), False), ("HUD", 24, lambda: (game.set("aircraft.0.visible", 1), game.set("settings.hud", 1)), False)):
            with self.subTest(name):
                game = self.look_at(environment__hour=hour)
                found = glow(game, light)
                if is_glowing:
                    self.assertTrue(0.05 < found < 10, found)
                else:
                    self.assertAlmostEqual(found, 0, delta=0.01)

    def test_corners_are_darker(self):
        """at Detail High the ground at the foot of a wall gets less light of the sky, but nothing behind what hangs in the air does"""
        self.add_ground_object("WALL", srf([quad((200, 200, 200), half=3)]))
        changed = {}
        for name, altitude, distance in (("standing", 3, 25), ("hanging", 11, 15)):
            for detail in (1, 2):
                game = self.game()
                for path, value in (("settings.detail", detail), ("settings.shadows", 0), ("settings.antialiasing", 1)):
                    game.set(path, value)
                self.eye_at(game, 12)
                game.set("aircraft.0.attitude", 0, -20, 0)
                game.step()
                without = self.pixels(game)
                game.command("spawn-ground", "WALL", 0, -altitude, distance)
                game.step()
                pixels = self.pixels(game)
                rows = [brightness(pixels[i + 70:i + 90]) / brightness(without[i + 70:i + 90]) for i in range(0, WIDTH * HEIGHT, WIDTH)]
                foot = max(i for i, row in enumerate(rows) if row > 1.2) + 1
                changed[name, detail] = max(rows[foot:foot + 3]), min(rows[foot:foot + 3]), min(rows[foot + 20:])
        for (name, detail), (most, least, far) in changed.items():
            if name == "standing" and detail == 2:
                self.assertLess(most, 0.95, changed)
                self.assertGreater(least, 0.7, changed)
            else:
                self.assertAlmostEqual(least, 1, delta=0.005, msg=changed)
            self.assertAlmostEqual(far, 1, delta=0.005, msg=changed)

    def test_the_sun_glows(self):
        game = self.look_at(environment__hour=12)
        game.set("aircraft.0.attitude", 180, 60, 0)
        game.step()
        near_by, far = [y * WIDTH + x for x in range(70, 90) for y in range(50, 70)], [y * WIDTH + x for x in range(10) for y in range(10)]
        found = []
        for detail in (0, 2):
            game.set("settings.detail", detail)
            pixels = self.pixels(game)
            found.append([brightness([pixels[i] for i in area]) for area in (near_by, far)])
        low, high = found
        self.assertTrue(4 < high[0] - low[0] < 20, found)
        self.assertLess(high[1] - low[1], 2, found)

    def test_night_and_bright_faces(self):
        self.add_ground_object("WALL", srf([quad((200, 100, 50))]))
        self.add_ground_object("LAMP", srf([quad((200, 100, 50), bright=True)]))
        for name in ("WALL", "LAMP"):
            game = self.look_at(name)
            day = self.pixels(game)
            game.set("environment.night", 1)
            night = self.pixels(game)
            if name == "LAMP":
                self.assertTrue(near(self.center(day), (200, 100, 50)), self.center(day))
                self.assertTrue(near(self.center(night), (200, 100, 50)), self.center(night))
            else:
                self.assertLess(self.center(night)[0], self.center(day)[0] / 2)
                self.assertGreater(self.center(night)[0], 5)
            sky = slice(0, WIDTH * 10)
            self.assertLess(brightness(night[sky]), brightness(day[sky]) / 5)

    def test_hours(self):
        game = self.game()
        self.eye_at(game, 300)
        game.set("aircraft.0.attitude", 90, 0, 0)  # to the east
        game.step()

        def sky(hour, rows):
            game.set("environment.hour", hour)
            pixels = self.pixels(game)
            return [pixels[y * WIDTH + x] for y in rows for x in range(WIDTH)]

        horizon, high = range(HEIGHT // 2 - 8, HEIGHT // 2 - 1), range(0, 8)
        morning, noon, evening = (sky(hour, horizon) for hour in (6.1, 12, 17.9))
        self.assertGreater(brightness(morning), brightness(evening) + 20, "the sun rises in the east")
        self.assertGreater(sum(r - b for r, _, b in morning), sum(r - b for r, _, b in noon) + 40 * len(noon), "and it's red")
        self.assertGreater(brightness(sky(12, high)), 5 * brightness(sky(0, high)))
        stars = sky(0, high)
        self.assertGreater(max(map(max, stars)), 1.5 * brightness(stars), "stars")

    def test_ground_far_below(self):
        # the shadow texture ends somewhere, but no shadow begins there
        game = self.game()
        self.eye_at(game, 12000)
        game.set("environment.visibility", 200000)
        game.set("environment.hour", 16)
        game.set("aircraft.0.attitude", 90, 0, 0)
        game.step()
        with_shadows = self.pixels(game)
        game.set("settings.shadows", 0)
        without = self.pixels(game)
        self.assertLess(max(abs(a - b) for p, q in zip(with_shadows, without) for a, b in zip(p, q)), 12)

    def test_mountains(self):
        (self.assets / "scenery/mountain.fld").write_text(mountain())
        (self.assets / "scenery/sce_mountain.lst").write_text("MOUNTAIN scenery/mountain.fld scenery/starts.stp\n")
        game = self.game()
        game.command("load-scenery", "MOUNTAIN")
        game.set("settings.fog", 0)
        self.eye_at(game, 300)
        game.set("settings.shadows", 0)
        game.step()
        pixels = self.pixels(game)
        ground = [pixels[(HEIGHT - 5) * WIDTH + x] for x in range(WIDTH)]
        red, green, blue = (sum(channel) / len(ground) for channel in zip(*ground))
        self.assertGreater(green, max(red, blue), "grass where it's flat")
        slope = [pixels[y * WIDTH + x] for y in range(HEIGHT // 3, HEIGHT // 2) for x in range(WIDTH * 2 // 5, WIDTH * 3 // 5)]
        red, green, blue = (sum(channel) / len(slope) for channel in zip(*slope))
        self.assertLess(max(red, green, blue) - min(red, green, blue), 40, "gray rock on steep slopes")

        # Everybody sees the ground where it is for those who fly: a ray just above it meets nothing, one below it does.
        surface = game.command("surface", 0, 2600)
        game.command("spawn-ground", "TEST_TANK", 0, surface["y"], 2600)
        self.assertGreater(-surface["y"], 100)

        # low, medium and high show the same mountain
        for detail in (0, 2):
            game.set("settings.detail", detail)
            other = self.pixels(game)
            difference = sum(abs(a - b) for p, q in zip(pixels, other) for a, b in zip(p, q)) / (3 * len(pixels))
            self.assertLess(difference, 12)

    def test_transparent_faces(self):
        # blue glass, red glass behind it, and a white wall behind both. The order in the file must not matter.
        layers = [quad(BLUE, z=-2, bright=True), quad(RED, z=0, bright=True), quad(WHITE, z=2, bright=True)]
        colors = []
        for name, order in (("NEAR_FIRST", (0, 1, 2)), ("FAR_FIRST", (2, 1, 0))):
            self.add_ground_object(name, srf([layers[i] for i in order], transparent={order.index(0): 128, order.index(1): 128}))
            colors.append(self.center(self.pixels(self.look_at(name))))
        self.assertTrue(near(*colors, 3), colors)
        self.assertTrue(near(colors[0], (127, 63, 191), 20), colors)

    def test_transparent_faces_of_two_objects(self):
        self.add_ground_object("BLUE_GLASS", srf([quad(BLUE, z=-2, bright=True)], transparent={0: 128}))
        self.add_ground_object("RED_WALL", srf([quad(RED, z=2, bright=True)]))
        self.add_ground_object("INVISIBLE", srf([quad(GREEN, z=-4, bright=True)], transparent={0: 255}))
        colors = [self.center(self.pixels(self.look_at(*names))) for names in
                  (("BLUE_GLASS", "RED_WALL", "INVISIBLE"), ("INVISIBLE", "RED_WALL", "BLUE_GLASS"))]
        for color in colors:
            self.assertTrue(near(color, (127, 0, 128), 20), colors)

    def test_faces_at_the_same_place(self):
        # like the nose of concorde.dnm: a white shell with a green lining, which nobody sees from outside
        shell, lining = quad(WHITE, bright=True, tilt=3), quad(GREEN, bright=True, tilt=3)
        lining["normal"] = tuple(-v for v in lining["normal"])
        self.add_ground_object("SHELL", dnm([("shell", 0, srf([shell]), ["lining"]), ("lining", 0, srf([lining]), [])]))
        self.add_ground_object("LINING", dnm([("shell", 0, srf([lining]), ["lining"]), ("lining", 0, srf([shell]), [])]))
        self.add_ground_object("COPIES", srf([shell, {**lining, "normal": shell["normal"]}]))
        for name in ("SHELL", "LINING", "COPIES"):
            with self.subTest(name=name):
                pixels = self.pixels(self.look_at(name))
                self.assertFalse(any(near(pixel, GREEN, 60) for pixel in pixels))
                self.assertGreater(sum(near(pixel, WHITE) for pixel in pixels), 500)

    def test_nearly_the_same_place_far_away(self):
        # a stripe 5 cm above a surface, from 2 km. The usual depth buffer can't separate them.
        self.add_ground_object("STRIPE", srf([quad(GREEN, half=100, bright=True), quad(RED, half=80, z=-0.05, bright=True)]))
        game = self.look_at("STRIPE", distance=2000)
        self.assertTrue(all(pixel[0] > 2 * pixel[1] for pixel in [self.center(self.pixels(game), half=2)]))
        game.set("settings.fog", False)
        pixels = self.pixels(game)
        middle = [pixels[y * WIDTH + x] for y in range(HEIGHT // 2 - 4, HEIGHT // 2 + 4) for x in range(WIDTH // 2 - 4, WIDTH // 2 + 4)]
        self.assertTrue(all(near(pixel, RED) for pixel in middle), middle)

    def test_horizon(self):
        game = self.game()
        self.eye_at(game, 300)
        game.step()
        pixels = self.pixels(game)
        column = [pixels[y * WIDTH + 5] for y in range(HEIGHT)]
        top, above, below, bottom = column[0], column[HEIGHT // 2 - 4], column[HEIGHT // 2 + 1], column[-1]
        self.assertGreater(top[2], 1.5 * top[0], "SKY of field.fld is blue")
        self.assertLess(max(above) - min(above), 70, "gray at the horizon")
        self.assertGreater(bottom[1], 1.05 * max(bottom[0], bottom[2]), "GND of field.fld is green, so it is grass")
        self.assertTrue(near(below, above, 60), "the ground fades to the color of the sky")
        blues = [pixel[2] - pixel[0] for pixel in column[:HEIGHT // 2]]
        self.assertLess(max(b - a for a, b in zip(blues, blues[1:])), 15, "no step in the sky")

    def test_horizon_of_the_sub_window(self):
        game = self.game()
        self.eye_at(game, 300)
        game.step()
        game.set("sim.paused", True)
        without = self.pixels(game)
        for key in ("o", "1"):  # from the cockpit too
            game.key("press", key)
            game.step()
        pixels = self.pixels(game)
        left, upper = WIDTH - WIDTH // 3, HEIGHT - HEIGHT // 3
        beside = [i for i in range(WIDTH * HEIGHT) if i % WIDTH < left - 2 or i // WIDTH < upper - 2]  # its border has 2 pixels
        self.assertEqual([pixels[i] for i in beside], [without[i] for i in beside])
        top, bottom = pixels[upper * WIDTH + left + 5], pixels[-WIDTH + left + 5]
        self.assertGreater(top[2], 1.5 * top[0], "sky")
        self.assertGreater(bottom[1], 1.05 * max(bottom[0], bottom[2]), "grass")

    def sea(self, **kwargs):
        """a game on an endless sea with an island in the north, that begins 800 m away"""
        (self.assets / "scenery/field.fld").write_text(
            "FIELD\nGND 0 0 160\nSKY 0 128 192\nDEFAREA WATER\n"
            'PCK "island.pc2" 9\nPict2\nPLG\nCOL 0 128 0\nVER -9000 800\nVER 9000 800\nVER 9000 9000\nVER -9000 9000\nENDO\nENDPICT\n\n\n'
            'PC2\nFIL "island.pc2"\nPOS 0 0 0 0 0 0\nID 0\nEND\nENDF\n')
        game = self.game(**kwargs)
        self.eye_at(game, 500)
        return game

    def test_ground_covers_nothing(self):
        # flat land has no depth, so one sees what reaches below it, and paint on the ground doesn't cover it either
        def picture(name, color, left, right, altitude):
            return (f'PCK "{name}.pc2" 9\nPict2\nPLG\nCOL {color}\nVER {left} -50\nVER {right} -50\nVER {right} 90\nVER {left} 90\nENDO\nENDPICT\n\n\n',
                    f'PC2\nFIL "{name}.pc2"\nPOS 0 {altitude} 0 0 0 0\nID 0\nEND\n')

        # the stage is a picture above the ground, with no terrain below it
        pictures = zip(picture("stage", "255 0 0", 4, 50, 1), picture("road", "90 90 90", -50, 50, 0))
        (self.assets / "scenery/field.fld").write_text(
            "FIELD\nGND 0 128 0\nDEFAREA LAND\n" + "".join("".join(texts) for texts in pictures) + "ENDF\n")
        self.add_ground_object("SIGN", srf([quad(RED, bright=True)]))
        game = self.game()
        self.eye_at(game, 3)
        game.command("spawn-ground", "SIGN", 0, 0, 20)
        game.step()
        for samples in (0, 4):
            game.set("settings.antialiasing", samples)
            pixels = self.pixels(game)
            below = [pixels[y * WIDTH + WIDTH // 2] for y in range(HEIGHT // 2 + 25, HEIGHT // 2 + 50)]  # 1.0 to 4.2 m
            self.assertTrue(all(near(pixel, RED) for pixel in below), below)
            r, g, b = pixels[-WIDTH // 2]
            self.assertLess(max(r, g, b) - min(r, g, b), 40, "the road is gray")
            r, g, b = pixels[(HEIGHT // 2 + 25) * WIDTH + WIDTH // 2 + 70]
            self.assertGreater(r, 2 * max(g, b), "the stage is red")

    def test_water_covers_a_wreck(self):
        game = self.sea()
        game.set("settings.collision", False)  # of the eye, which falls too
        game.command("spawn", "TEST_PLANE")
        game.set("aircraft.1.position", 0, -5, 30)
        game.set("aircraft.1.velocity", 0, 0, 0)
        game.command("damage", 1, 10000)

        def contrast():  # of the wreck to the water around it, and how bright that is
            self.eye_at(game, 15)
            game.set("aircraft.0.attitude", 0, -25, 0)
            game.step()
            pictures = []
            for visible in (True, False):
                game.set("aircraft.1.visible", visible)
                pictures.append(self.pixels(game))
            return max((abs(brightness([a]) - brightness([b])), brightness([b])) for a, b in zip(*pictures))

        for _ in range(10):
            self.eye_at(game, 15)
            game.step(30)
        self.assertGreater(game.state()["aircraft"][1]["position"][1], 1)
        game.set("aircraft.1.position", 0, 15, 30)  # deeper than it sinks, so there is more water than wreck
        seen, water = contrast()
        self.assertTrue(2 < seen < water / 3, (seen, water))

    def test_water_mirrors_the_sun(self):
        game = self.sea()
        game.set("settings.light_dir", 0, -0.7, 0.7)  # in the north
        middle = {}
        for heading in (0, 180):
            game.set("aircraft.0.attitude", heading, -45, 0)
            game.set("environment.clouds", 0, 1000, 2000)
            game.step()
            middle[heading] = brightness([self.center(self.pixels(game), half=40)])
            game.set("environment.clouds", 1, 1000, 2000)
            middle[heading, "below clouds"] = brightness([self.center(self.pixels(game), half=40)])
        self.assertGreater(middle[0], middle[180] + 30, middle)
        self.assertLess(abs(middle[0, "below clouds"] - middle[180, "below clouds"]), (middle[0] - middle[180]) / 3, middle)

    def test_horizon_from_high_up(self):
        game = self.sea()
        game.set("environment.visibility", 40000)
        for altitude in (3000, 15000):
            self.eye_at(game, altitude)
            game.set("aircraft.0.attitude", 180, 0, 0)  # away from the island
            game.step()
            pixels = self.pixels(game)
            rows = [pixels[y * WIDTH + 10] for y in range(HEIGHT)]
            jumps = [max(abs(a - b) for a, b in zip(*two)) for two in zip(rows, rows[1:])]
            self.assertLess(max(jumps), 12, "the sky ends where the ground begins, without a line between them")

    def test_waves(self):
        game = self.sea()
        game.set("aircraft.0.attitude", 180, -30, 0)
        game.step()

        def picture():
            return [brightness([pixel]) for pixel in self.pixels(game)[-WIDTH * 20:]]

        before = picture()
        self.assertEqual(before, picture(), "they only move with the time of the world")
        self.assertGreater(max(before) - min(before), 3)
        for _ in range(60):
            self.eye_at(game, 500)
            game.set("aircraft.0.attitude", 180, -30, 0)
            game.step()
        self.assertNotEqual(before, picture())

    def test_coast(self):
        game = self.sea()
        game.set("aircraft.0.attitude", 0, -22, 0)
        game.step()
        pixels = self.pixels(game)
        column = [pixels[y * WIDTH + WIDTH // 2] for y in range(HEIGHT // 4, HEIGHT)]  # from near the horizon to the camera
        land = [red > blue for red, _, blue in column]
        self.assertTrue(land[len(land) // 4], column)
        self.assertFalse(land[-1], column)
        # a beach is between them, that is brighter than the grass
        coast = len(land) - 1 - land[::-1].index(True)
        self.assertGreater(brightness(column[coast - 3:coast + 1]), brightness(column[coast - 25:coast - 15]) + 15, column)
        self.assertGreater(column[coast + 6][1], column[-1][1] + 10, "shallow water is green")

    def test_coast_after_a_move(self):
        # the land map around the camera is drawn again over some frames, a screenshot doesn't show the one of before
        game = self.sea(size=(640, 480))
        game.set("aircraft.0.attitude", 0, -22, 0)
        for z in (-300, -100):  # less than a step of the smallest level
            game.set("aircraft.0.position", 0, -500, z)
            game.step()
            pixels = self.pixels(game)
        game.command("frame-time", 30)
        self.assertEqual(pixels, self.pixels(game))

    def test_visibility(self):
        self.add_ground_object("SIGN", srf([quad(RED, half=100, bright=True)]))
        game = self.look_at("SIGN", altitude=150, distance=1000)  # the haze is near the sea
        red = []
        for visibility in (20000, 1000, 400):
            game.set("environment.visibility", visibility)
            color = self.center(self.pixels(game))
            red.append(color[0] - color[1])
        self.assertGreater(red[0], 230)
        self.assertTrue(5 < red[1] < 40, red)  # 5% of it is left at the visibility
        self.assertLess(abs(red[2]), 25, red)
        game.set("settings.fog", False)
        self.assertTrue(near(self.center(self.pixels(game)), RED))

    def test_lamps_of_aircraft(self):
        def lamp(animation, x, color):
            return f"lamp{animation}", animation, srf([quad(color, half=0.02, x=x, bright=True)], lamps=[0]), []

        colors = {30: (255, 0, 0), 33: (255, 255, 0), 34: (255, 0, 255)}
        body = srf([quad((20, 20, 20), half=2, z=3)])
        lamps = [lamp(animation, x, color) for x, (animation, color) in enumerate(colors.items(), -1)]
        (self.assets / "aircraft/lamps.dnm").write_text(dnm([("body", 0, body, []), *lamps]))
        dat = (self.assets / "aircraft/plane.dat").read_text().replace("TEST_PLANE", "LAMPS")
        (self.assets / "aircraft/lamps.dat").write_text(dat)
        (self.assets / "aircraft/aircraft_e2e.lst").write_text("aircraft/lamps.dat aircraft/lamps.dnm aircraft/tetra.srf aircraft/tetra.srf\n")

        game = self.game()
        self.eye_at(game, 1000)
        game.command("spawn", "LAMPS")
        found = {}
        for gear, switch in ((1, 1), (0, 1), (1, 0)):
            game.set("aircraft.1.gear", gear)
            game.set("aircraft.1.landing_lights", switch)
            game.set("aircraft.1.position", 0, -1000, 8)
            game.set("aircraft.1.velocity", 0, 0, 0)
            game.step()
            pixels = self.pixels(game)
            found[gear, switch] = {animation: sum(near(pixel, color, 40) for pixel in pixels) for animation, color in colors.items()}
        self.assertGreater(min(found[1, 1].values()), 5, "a sprite is much bigger than its lamp")
        self.assertGreater(min(found[0, 1][30], found[0, 1][33]), 5, "the gear has nothing to do with these")
        self.assertLess(found[0, 1][34], 5, "lights of the gear are off when it is up")
        self.assertGreater(found[1, 0][30], 5, "navigation lights have another switch")
        self.assertLess(max(found[1, 0][33], found[1, 0][34]), 5, "landing lights are switched off")

    def test_far_lamps_only_at_night(self):
        faces = [quad((0, 255, 0), half=0.02, bright=True), quad((20, 20, 20), half=5, z=1)]
        self.add_ground_object("WITH_LAMP", srf(faces, lamps=[0]))
        self.add_ground_object("WITHOUT", srf(faces))
        found = {}
        for night in (0, 1):
            for distance in (10, 1500):
                on, off = (self.pixels(self.look_at(name, distance=distance, environment__night=night, settings__fog=False))
                           for name in ("WITH_LAMP", "WITHOUT"))
                found[night, distance] = max(abs(p - q) for a, b in zip(on, off) for p, q in zip(a, b))
        self.assertGreater(min(found[0, 10], found[1, 10], found[1, 1500]), 100, found)
        self.assertLess(found[0, 1500], 15, found)

    def test_shadow(self):
        game = self.game()
        game.command("spawn", "TEST_PLANE")
        self.eye_at(game, 30)
        game.set("aircraft.0.attitude", 0, -45, 0)
        for altitude, z in ((5, 25), (40, 7)):  # the second one is above the picture, and only its shadow is in it
            game.set("aircraft.1.position", 0, -altitude, z)
            game.step()
            game.set("settings.shadows", True)
            with_shadow = self.pixels(game)
            game.set("settings.shadows", False)
            without = self.pixels(game)
            changed = [(a, b) for a, b in zip(with_shadow, without) if a != b]
            self.assertGreater(len(changed), WIDTH * HEIGHT / 500)
            self.assertGreater(sum(brightness([b]) for _, b in changed), 1.5 * sum(brightness([a]) for a, _ in changed))
            self.assertTrue(all(b[1] > b[0] for _, b in changed), "only the green ground gets darker")

    def test_shadow_on_a_deck(self):
        with open(self.assets / "ground/ground_e2e.lst", "a") as out:
            out.write("crash/ship.dat crash/ship.srf crash/ship.srf\n")
        game = self.game()
        game.command("spawn", "TEST_PLANE")
        game.command("spawn-ground", "TEST_SHIP", 0, 0, 0)
        game.set("settings.antialiasing", 0)
        self.eye_at(game, 50)
        game.set("aircraft.0.attitude", 0, -45, 0)
        game.set("aircraft.1.position", 0, -25, 25)  # 5 m above the deck
        game.step()
        with_shadow = self.pixels(game)
        game.set("settings.shadows", False)
        changed = [(a, b) for a, b in zip(with_shadow, self.pixels(game)) if a != b]
        self.assertGreater(len(changed), WIDTH * HEIGHT / 500)
        self.assertTrue(all(max(b) - min(b) < 30 and brightness([a]) < brightness([b]) for a, b in changed), "the gray deck gets darker")

    def test_clouds(self):
        game = self.game()
        self.eye_at(game, 100)
        game.step()
        sky, ground = slice(0, WIDTH * 5), slice(-WIDTH * 5, None)

        def blue(pixels):
            return sum(pixel[2] - pixel[0] for pixel in pixels) / len(pixels)

        clear = self.pixels(game)
        game.set("environment.clouds", 1, 600, 900)
        self.assertLess(blue(self.pixels(game)[sky]), blue(clear[sky]) / 2, "no blue sky under an overcast")

        self.eye_at(game, 2000)
        game.step()
        above = self.pixels(game)[ground]
        self.assertLess(max(max(pixel) - min(pixel) for pixel in above), 40, "nor green ground above it")
        self.assertGreater(brightness(above), 150)

        self.eye_at(game, 750)
        game.step()
        shades = [sum(pixel) / 3 for pixel in set(self.pixels(game))]
        self.assertLess(max(shades) - min(shades), 25, "inside there is nothing to see")

        game.set("environment.clouds", 0.5, 600, 900)
        self.eye_at(game, 2000)
        game.step()
        pixels = self.pixels(game)[WIDTH * 80:]
        green = sum(pixel[2] < min(pixel[:2]) - 10 for pixel in pixels) / len(pixels)
        self.assertTrue(0.05 < green < 0.95, f"{green} of the ground can be seen between them")

    def test_clouds_up_to_the_horizon(self):
        game = self.sea()
        game.set("environment.visibility", 5000)  # the air is clear up there all the same
        game.set("environment.clouds", 1, 500, 1000)
        for pitch in (-90, -12):
            self.eye_at(game, 9000)
            game.set("aircraft.0.attitude", 0, pitch, 0)
            game.step()
            pixels = self.pixels(game)
            r, g, b = self.center(pixels, half=10)
            self.assertLess(b - r, 40, "it's white and not the sea")
            self.assertGreater(g, 120)

    def test_clouds_throw_shadows(self):
        game = self.game()
        self.eye_at(game, 500)  # below them
        game.set("aircraft.0.attitude", 0, -90, 0)
        lights = {}
        for clouds in (0, 0.5):
            game.set("environment.clouds", clouds, 2000, 2600)
            found = []
            for z in range(-12000, 12001, 2000):
                game.set("aircraft.0.position", 0, -500, z)
                game.step()
                found.append(brightness([self.center(self.pixels(game), half=10)]))
            lights[clouds] = found
        ratios = [a / b for a, b in zip(lights[0.5], lights[0])]
        self.assertGreater(max(ratios), 0.9, "the sun shines between them")
        self.assertLess(min(ratios), 0.7, "and not below them")

    def test_near_things_are_in_front_of_clouds(self):
        game = self.game()
        game.command("spawn", "TEST_PLANE")
        self.eye_at(game, 750)
        game.set("aircraft.0.attitude", 0, 0, 0)
        game.set("environment.clouds", 1, 600, 900)
        seen = {}
        for distance in (15, 400):
            game.set("aircraft.1.position", 0, -750, distance)
            game.step()
            pixels = self.pixels(game)
            seen[distance] = sum(abs(brightness([pixel]) - brightness([pixels[0]])) > 15 for pixel in pixels)
        self.assertGreater(seen[15], 50, "one sees a little way in a cloud")
        self.assertEqual(seen[400], 0, "but not far")

    def test_anti_aliasing(self):
        triangle = face([(-8, -5, 0), (7, 6, 0), (8, -4, 0)], WHITE, (0, 0, -1), bright=True)
        self.add_ground_object("TRIANGLE", srf([triangle]))
        game = self.look_at("TRIANGLE")
        colors = {}
        for samples in (0, 4, 0, 16):  # a driver may have fewer than 16
            game.set("settings.antialiasing", samples)
            pixels = self.pixels(game)
            edge = [pixel for pixel in pixels if not near(pixel, WHITE, 3) and min(pixel) > 180]
            colors[samples] = len(edge)
            self.assertGreater(sum(near(pixel, WHITE, 3) for pixel in pixels), 1000)
        self.assertEqual(colors[0], 0)
        self.assertGreater(colors[4], 20)
        self.assertGreater(colors[16], 20)

    def test_ridge_hides_what_is_behind_it(self):
        # the slope behind a ridge isn't visible, also not in the pixels that both slopes only touch
        ridge = [(-7, 3, 5), (7, 4, 5)]
        front = face([(-7, -5, 0), *ridge, (7, -5, 0)], WHITE, (0, 5, -8), bright=True)
        back = face([(-7, -5, 10), *ridge, (7, -5, 10)], (0, 0, 0), (0, 5, 8), bright=True)
        self.add_ground_object("RIDGE", srf([front, back]))
        game = self.look_at("RIDGE")
        for samples in (0, 4):
            game.set("settings.antialiasing", samples)
            pixels = self.pixels(game)
            self.assertGreater(sum(near(pixel, WHITE, 3) for pixel in pixels), 1000)
            top = pixels[:WIDTH * HEIGHT // 2]
            self.assertGreater(min(map(sum, top)) / 3, 100, "the sky and the front are bright")

    def test_wide_lines(self):
        # a core profile on macOS draws lines of one pixel, whatever width it is asked for
        game = self.game()
        game.set("settings.hud", True)
        game.set("settings.hud_always", True)
        game.step()
        pictures = {}
        for width in (1, 3, 6):
            game.set("settings.hud_line_width", width)
            pictures[width] = self.pixels(game)
        self.assertGreater(sum(a != b for a, b in zip(pictures[1], pictures[3])), 500)
        self.assertGreater(sum(a != b for a, b in zip(pictures[3], pictures[6])), 500)

    def test_frame_time(self):
        game = self.game()
        self.pixels(game)  # the camera moves when something is drawn
        before = game.state()
        self.assertGreater(game.command("frame-time", 3)["ms"], 0)
        self.assertEqual(game.state(), before)
        for bad in ("0", "-1", "x"):
            self.assertFalse(game.raw(f"frame-time {bad}")["ok"], bad)

    def test_driver_has_nothing_to_say(self):
        game = self.game()
        game.set("settings.hud", True)
        game.set("settings.hud_always", True)
        game.set("settings.debug_ui", True)
        game.set("environment.clouds", 0.5, 600, 900)
        game.step()
        self.pixels(game)
        self.assertNotIn("error", game.log().lower())


harness.main()
