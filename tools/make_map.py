#!/usr/bin/env python3
"""Makes a map of a real place for maps/: heights and coasts from the Copernicus DEM, runways from OurAirports. See docs/maps.md

    python3 -I tools/make_map.py NICE --center 44.015 7.25 --size 100 130 --spacing 500 --magvar 3 \\
        --heights <directory> --runways <directory> --airport LFMN=NICE --airport LFMD=CANNES --airport LIMZ=LEVALDIGI

Needs numpy, tifffile and imagecodecs, the game and its tests don't.
--heights has Copernicus_DSM_COG_10_*_DEM.tif and _WBM.tif, a degree without them is sea. --runways has runways.csv.
Everything here is in metres: x to the east, z to the north, heights up, and headings are clockwise.
"""
import argparse
import csv
import math
from pathlib import Path

import numpy as np
import tifffile

EARTH = 6371000 # radius
FOOT = 0.3048
SAMPLES = 8    # of the heights along each side of the square around a corner of a cell that counts for it
WINDOW = 0.4   # how big that square is, in cells. The mean of a whole one makes round hills of the Alps, a single height is noise
LOW = 6        # land below that is flat and at sea level: there the game has villages, bends coasts and draws runways
BORDER = 3000  # the ground goes down to 0 on the last metres of the map
BEYOND = 100e3 # how far flat land goes on around it
TILE = 10000   # the land is cut into squares of about that size, else each question for a coast would go through all of it

GREEN, MEADOW, ROCK, SNOW = (74, 100, 42), (104, 106, 60), (122, 118, 110), (232, 236, 242)
SEA, PAVED, TAXIWAY, PAINT, YELLOW = (0, 48, 120), (58, 58, 58), (76, 76, 74), (200, 200, 200), (190, 150, 20)


class Projection:
    """Transverse Mercator of a sphere: angles stay right, and so do lengths up to 0.1 % on 300 km.
    shortcut: the earth is flatter than a sphere, which makes 0.3 % along one axis, take an ellipsoid when somebody lays charts over it"""

    def __init__(self, lat, lon):
        self.lat, self.lon = math.radians(lat), math.radians(lon)

    def to_map(self, lat, lon):
        lat, lon = math.radians(lat), math.radians(lon) - self.lon
        return EARTH * math.atanh(math.cos(lat) * math.sin(lon)), EARTH * (math.atan2(math.tan(lat), math.cos(lon)) - self.lat)

    def to_earth(self, x, z):
        x, z = x / EARTH, z / EARTH + self.lat
        return np.degrees(np.arcsin(np.sin(z) / np.cosh(x))), np.degrees(self.lon + np.arctan2(np.sinh(x), np.cos(z)))


class Earth:
    """the files of whole degrees, read when somebody needs them"""

    def __init__(self, directory):
        self.directory, self.tiles = Path(directory), {}

    def _tile(self, lat, lon, kind):
        key = lat, lon, kind
        if key not in self.tiles:
            name = f"Copernicus_DSM_COG_10_{'N' if lat >= 0 else 'S'}{abs(lat):02}_00_{'E' if lon >= 0 else 'W'}{abs(lon):03}_00_{kind}.tif"
            path = self.directory / name
            if not path.exists():
                print(f"no {name}, take it for sea")
            self.tiles[key] = tifffile.imread(path) if path.exists() else None
        return self.tiles[key]

    def at(self, lat, lon, kind):
        """the nearest pixel of each place. The middle of the first one is the north-west corner of its degree"""
        out = np.zeros(lat.shape, np.float32)
        row, column = np.rint(lat * 3600).astype(int), np.rint(lon * 3600).astype(int)
        south, west = (row - 1) // 3600, column // 3600
        for tile_lat, tile_lon in set(zip(south.ravel().tolist(), west.ravel().tolist())):
            here = (south == tile_lat) & (west == tile_lon)
            tile = self._tile(tile_lat, tile_lon, kind)
            if tile is None:
                out[here] = 0 if kind == "DEM" else 1
            else:
                y, x = (tile_lat + 1) * 3600 - row[here], column[here] - tile_lon * 3600
                out[here] = tile[y, x * tile.shape[1] // 3600]
        return out


def direction(heading):
    return np.array((math.sin(math.radians(heading)), math.cos(math.radians(heading))))


class Airport:
    """Its runways, and what OurAirports doesn't know and is made up: a taxiway beside one of them, and an apron with buildings"""
    TAXIWAY, APRON = 180, (150, 200) # from the middle of the runway, and its width and half of its length

    def __init__(self, name, ident, directory, projection):
        self.name, self.runways = name, []
        with open(Path(directory) / "runways.csv", newline="", encoding="utf-8") as file:
            for row in csv.DictReader(file):
                if row["airport_ident"] != ident or row["closed"] == "1" or not row["le_latitude_deg"] or not row["he_latitude_deg"]:
                    continue
                ends = [np.array(projection.to_map(float(row[f"{end}_latitude_deg"]), float(row[f"{end}_longitude_deg"]))) for end in ("le", "he")]
                way = ends[1] - ends[0]
                self.runways.append({
                    "names": (row["le_ident"], row["he_ident"]), "center": (ends[0] + ends[1]) / 2, "heading": math.degrees(math.atan2(*way)),
                    "half": float(row["length_ft"]) * FOOT / 2, "width": float(row["width_ft"]) * FOOT, "is_lit": row["lighted"] == "1",
                    "height": (float(row["le_elevation_ft"]) + float(row["he_elevation_ft"])) / 2 * FOOT,
                })
        if not self.runways:
            raise SystemExit(f"no runway of {ident} has a place")
        self.height = float(np.mean([runway["height"] for runway in self.runways]))
        self.height = 0 if self.height < LOW else round(self.height, 1)

    def choose_side(self, is_land):
        """of which runway the apron is, and at which side: on land, away from the other runways, and beside a long one"""
        def cost(runway, side):
            apron = self.boxes(runway, side)[-2:]
            places = np.concatenate([box_points(box, 30) for box in apron])
            others = [box_points(((other["center"]), other["heading"], (-other["width"], -other["half"]), (other["width"], other["half"])), 30)
                for other in self.runways if other is not runway]
            hits = sum(in_box(box, points).sum() for box in apron for points in others)
            return hits > 0, round(float(np.mean(is_land(places) < 0.99)), 2), -runway["half"]
        self.main, self.side = min(((runway, side) for runway in self.runways for side in (-1, 1)), key=lambda pair: cost(*pair))

    def boxes(self, main, side):
        """(center, heading, lowest and highest corner) of all that has to be flat, the last two are the taxiway and the apron"""
        out = [(r["center"], r["heading"], (-r["width"] / 2 - 60, -r["half"] - 200), (r["width"] / 2 + 60, r["half"] + 200)) for r in self.runways]
        near, far = self.TAXIWAY - 30, self.TAXIWAY + self.APRON[0] + 80
        for x, z in ((self.TAXIWAY + 30, main["half"]), (far, self.APRON[1] + 100)):
            out.append((main["center"], main["heading"], (min(side * near, side * x), -z), (max(side * near, side * x), z)))
        return out


def box_points(box, step):
    center, heading, low, high = box
    x, z = (np.linspace(a, b, max(int((b - a) / step) + 2, 2)) for a, b in zip(low, high))
    x, z = (values.ravel() for values in np.meshgrid(x, z))
    front, right = direction(heading), direction(heading + 90)
    return center + x[:, None] * right + z[:, None] * front


def in_box(box, points):
    center, heading, low, high = box
    x, z = (points - center) @ direction(heading + 90), (points - center) @ direction(heading)
    return (x >= low[0]) & (x <= high[0]) & (z >= low[1]) & (z <= high[1])


############################ coasts ############################

def coasts(land):
    """Closed lines around all land, which is where the numbers are above 0.5, in rows and columns: https://en.wikipedia.org/wiki/Marching_squares"""
    land = np.pad(land, 1)
    is_land = land > 0.5
    count = is_land[:-1, :-1].astype(int) + is_land[1:, :-1] + is_land[:-1, 1:] + is_land[1:, 1:]
    after = {} # from where the line enters a square to where it leaves it
    for z, x in np.argwhere((count > 0) & (count < 4)).tolist():
        corners = ((z, x), (z, x + 1), (z + 1, x + 1), (z + 1, x))
        crossed = [(a, b) for a, b in zip(corners, corners[1:] + corners[:1]) if is_land[a] != is_land[b]]
        if not is_land[crossed[0][0]]:
            crossed = crossed[1:] + crossed[:1]
        for i in range(0, len(crossed), 2):
            after[tuple(sorted(crossed[i]))] = tuple(sorted(crossed[i + 1]))

    def place(edge):
        a, b = edge
        part = (0.5 - land[a]) / (land[b] - land[a])
        return np.array((a[1] + (b[1] - a[1]) * part, a[0] + (b[0] - a[0]) * part)) - 1

    while after:
        first = edge = next(iter(after))
        line = []
        while edge in after:
            line.append(place(edge))
            edge = after.pop(edge)
        assert edge == first
        yield np.clip(np.array(line), 0, np.array(land.shape[::-1]) - 3)


def area_of(line):
    x, z = line.T
    return 0.5 * float(np.sum(x * np.roll(z, -1) - z * np.roll(x, -1)))


def simplified(line, tolerance, stays):
    """https://en.wikipedia.org/wiki/Ramer-Douglas-Peucker_algorithm of a closed line. stays: points that no other square may miss"""
    count = len(line)
    keep = stays.copy()
    if keep.sum() < 2:
        keep[0] = keep[np.argmax(np.linalg.norm(line - line[0], axis=1))] = True
    ends = np.flatnonzero(keep)
    parts = list(zip(ends, np.append(ends[1:], ends[0] + count)))
    while parts:
        a, b = parts.pop()
        if b - a < 2:
            continue
        way, between = line[b % count] - line[a], line[np.arange(a + 1, b) % count] - line[a]
        length = np.linalg.norm(way)
        away = np.abs(way[0] * between[:, 1] - way[1] * between[:, 0]) / length if length > 0 else np.linalg.norm(between, axis=1)
        if away.max() > tolerance:
            middle = a + 1 + int(away.argmax())
            keep[middle % count] = True
            if middle < count:
                parts += [(a, middle), (middle, b)]
            else: # it went around
                parts += [(middle - count, b - count)]
                parts += [(a, middle)]
    return line[keep]


def land_polygons(is_land, half):
    """what is land, in squares. Where the map ends it goes on straight to the outside"""
    out = []
    step = 30.0
    tiles = [np.linspace(-side, side, max(round(2 * side / TILE), 1) + 1) for side in half]
    for low_x, high_x in zip(tiles[0], tiles[0][1:]):
        for low_z, high_z in zip(tiles[1], tiles[1][1:]):
            corner, size = np.array((low_x, low_z)), np.array((high_x - low_x, high_z - low_z))
            counts = np.ceil(size / step).astype(int)
            x, z = np.meshgrid(np.linspace(low_x, high_x, counts[0] + 1), np.linspace(low_z, high_z, counts[1] + 1))
            for line in coasts(is_land(np.stack((x, z), -1))):
                line = corner + line * size / counts
                if area_of(line) < 20000:
                    if area_of(line) < -20000:
                        print(f"a lake of {-area_of(line) / 1e6:.2f} km2 at {line[0].round()} became land")
                    continue
                on_side = np.isclose(line, corner) | np.isclose(line, corner + size)
                at_side = on_side.any(1)
                stays = at_side & (~np.roll(at_side, 1) | ~np.roll(at_side, -1) | on_side.all(1))
                out.append(beyond(simplified(line, 18, stays), half))
    return out


def beyond(line, half):
    """moves what is at the border of the map to the outside"""
    sign = np.where(np.isclose(np.abs(line), half), np.sign(line), 0)
    out = []
    for i, (point, away) in enumerate(zip(line, sign)):
        before, after = sign[i - 1], sign[(i + 1) % len(line)]
        if away.any() and not (before * away).any():
            out.append(point)
        out.append(point + away * BEYOND)
        if away.any() and not (after * away).any():
            out.append(point)
    return np.array(out)


############################ heights ############################

def node_heights(earth, projection, half, spacing, land):
    """Mean heights around each corner of a cell, [z][x]. Those in the sea are so far below it that the ground reaches 0 at the coast."""
    counts = [round(2 * side / spacing) for side in half]
    width, depth = counts[0] + 1, counts[1] + 1
    heights, shares = np.zeros((depth, width), np.float32), np.zeros((depth, width), np.float32)
    inner = ((np.arange(SAMPLES) + 0.5) / SAMPLES - 0.5) * WINDOW
    x = ((np.arange(width)[:, None] + inner) * spacing - half[0]).ravel()
    for row in range(depth):
        z = (row + inner) * spacing - half[1]
        places = np.stack(np.meshgrid(x, z), -1)
        on_land = land(places) > 0.5
        above = np.where(on_land, np.maximum(earth.at(*projection.to_earth(places[..., 0], places[..., 1]), "DEM"), 0), 0)
        squares = lambda values: values.reshape(SAMPLES, width, SAMPLES).sum((0, 2))
        shares[row] = squares(on_land) / SAMPLES**2
        heights[row] = squares(above) / np.maximum(squares(on_land), 1)

    in_sea = shares < 0.5
    lowest = np.zeros_like(heights)
    dry = np.where(in_sea, 0, heights)
    for dz, dx in ((0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (1, -1), (-1, 1), (-1, -1)):
        other = dry[np.clip(np.arange(depth) + dz, 0, depth - 1)][:, np.clip(np.arange(width) + dx, 0, width - 1)]
        z, x = np.nonzero(in_sea & (other > 0))
        if len(z) == 0:
            continue
        # how much of the way from the other corner to this one is land
        way = (np.arange(12) + 0.5) / 12
        places = np.stack(((x[:, None] + dx * (1 - way)) * spacing - half[0], (z[:, None] + dz * (1 - way)) * spacing - half[1]), -1)
        wet = land(places) <= 0.5
        share = np.where(wet.any(1), wet.argmax(1), 12) / 12
        np.minimum.at(lowest, (z, x), -other[z, x] * (1 - share) / np.maximum(share, 0.1))
    return np.where(in_sea, np.minimum(lowest, -1), heights), in_sea


def shape_heights(heights, in_sea, airports, half, spacing):
    heights[~in_sea & (heights < LOW)] = 0
    # not the end of the world, but hills that end
    depth, width = heights.shape
    x, z = (half[i] - np.abs(np.arange(count) * spacing - half[i]) for i, count in enumerate((width, depth)))
    part = np.clip(np.minimum(x[None, :], z[:, None]) / BORDER, 0, 1)
    heights = np.where(heights > 0, heights * part * part * (3 - 2 * part), heights)
    for airport in airports:
        for box in airport.boxes(airport.main, airport.side):
            cells = np.floor((box_points(box, spacing / 4) + half) / spacing).astype(int)
            for dz in (0, 1):
                for dx in (0, 1):
                    heights[cells[:, 1] + dz, cells[:, 0] + dx] = airport.height
    return heights


def colors(heights, spacing):
    """of each cell: what grows there, the game finds cliffs by itself"""
    middle = (heights[:-1, :-1] + heights[1:, :-1] + heights[:-1, 1:] + heights[1:, 1:]) / 4
    steps = (1500, 2100, 2500, 3000)
    return np.stack([np.interp(middle, steps, [color[i] for color in (GREEN, MEADOW, ROCK, SNOW)]) for i in range(3)], -1).round().astype(int)


def terrain_lines(heights, spacing):
    depth, width = heights.shape
    paint = colors(heights, spacing)
    yield from ("TerrMesh", "SPEC FALSE", f"NBL {width - 1} {depth - 1}", f"TMS {spacing:.2f} {spacing:.2f}")
    for z in range(depth):
        for x in range(width):
            text = f"{heights[z, x]:.1f}".removesuffix(".0")
            if z + 1 < depth and x + 1 < width and heights[z:z+2, x:x+2].max() > 0:
                color = "1 {} {} {}".format(*paint[z, x])
                yield f"BLO {text} R {color} {color}"
            else:
                yield f"BLO {text}"
    yield "END"


############################ airports ############################

# lines of the letters on runways, x and y from 0 to 1
LETTERS = {
    "0": "00 10 11 01 00", "1": "50 51", "2": "01 11 1h 0h 00 10", "3": "01 11 10 00|0h 1h", "4": "01 0h 1h|11 10", "5": "11 01 0h 1h 10 00",
    "6": "11 01 00 10 1h 0h", "7": "01 11 10", "8": "00 10 11 01 00|0h 1h", "9": "00 10 11 01 0h 1h", "L": "01 00 10", "R": "00 01 11 1h 0h 10", "C": "11 01 00 10",
}
PLACES = {"0": 0.0, "h": 0.5, "5": 0.5, "1": 1.0}


def shape(kind, color, points, *lines):
    return [kind, "COL {} {} {}".format(*color), *(f"VER {x:.2f} {z:.2f}" for x, z in points), *lines, "SPEC FALSE", "ENDO"]


def quad(x0, z0, x1, z1):
    return [(x0, z0), (x1, z0), (x1, z1), (x0, z1)]


def runway_lines(runway):
    """around its middle, z along it"""
    half, side = runway["half"], runway["width"] / 2
    paint = []
    for z in np.arange(-half + 100, half - 130, 50):
        paint += quad(-0.45, z, 0.45, z + 30)
    for x in (-side + 1, side - 1.9):
        paint += quad(x, -half, x + 0.9, half)
    for sign, name in ((1, runway["names"][0]), (-1, runway["names"][1])):
        at = lambda points: [(sign * x, sign * z) for x, z in points]
        for x in np.arange(3, side - 3, 3.6):
            paint += at(quad(x, -half + 6, x + 1.8, -half + 36) + quad(-x - 1.8, -half + 6, -x, -half + 36))
        if side > 15:
            paint += at(quad(6, -half + 300, 12, -half + 345) + quad(-12, -half + 300, -6, -half + 345))
        rows = [name.rstrip("LCR"), name[len(name.rstrip("LCR")):]]
        for text, z in zip(rows, (-half + 48 + (12 if rows[1] else 0), -half + 48)):
            for i, letter in enumerate(text):
                for stroke in LETTERS[letter].split("|"):
                    corners = [np.array(((i - (len(text) - 1) / 2) * 6 - 1.8 + 3.6 * PLACES[p[0]], z + 9 * PLACES[p[1]])) for p in stroke.split()]
                    for a, b in zip(corners, corners[1:]):
                        way = (b - a) / np.linalg.norm(b - a) * 0.45
                        across = np.array((way[1], -way[0]))
                        paint += at([a - way - across, a - way + across, b + way + across, b + way - across])
    lines = shape("QDR", PAVED, quad(-side, -half, side, half)) + shape("QDR", PAINT, paint)
    if runway["is_lit"]:
        along = np.linspace(-half, half, int(2 * half / 60) + 1)
        across = np.linspace(-side, side, 10)
        lines += shape("PST", (255, 255, 160), [(x, z) for z in along for x in (-side - 2, side + 2)])
        lines += shape("PST", (0, 255, 0), [(x, z) for z in (-half - 3, half + 3) for x in across])
        lines += shape("PST", (255, 0, 0), [(x, z) for z in (-half + 1, half - 1) for x in across])
        lines += shape("APL", (255, 255, 255), [(x, sign * z) for sign in (-1, 1) for z in np.arange(half + 30, half + 200, 30) for x in (-1.5, 0, 1.5)])
    return lines


def apron_lines(airport):
    side, half, middle = airport.side, airport.main["half"] - 12, airport.TAXIWAY
    wide, long = airport.APRON
    ways = [quad(side * (middle - 11.5), -half, side * (middle + 11.5), half), quad(side * middle, -long, side * (middle + wide), long)]
    ways += [quad(0, z - 11.5, side * middle, z + 11.5) for z in (-half + 11.5, 0, half - 11.5)]
    yellow = [quad(side * middle - 0.2, -half, side * middle + 0.2, half)] + [quad(0, z - 0.2, side * middle, z + 0.2) for z in (-half + 11.5, 0, half - 11.5)]
    lights = [(side * (middle + x), z) for z in np.arange(-half, half, 60) for x in (-13, 13)]
    return shape("QDR", TAXIWAY, sum(ways, [])) + shape("QDR", YELLOW, sum(yellow, [])) + shape("PST", (0, 0, 255), lights)


def pack(name, lines):
    lines = list(lines)
    return [f'PCK "{name}" {len(lines)}', *lines, ""]


def pos(place, height, heading):
    return f"POS {place[0]:.2f} {height:.2f} {place[1]:.2f} {-heading * 65536 / 360:.2f} 0.00 0.00"


def glide_is_free(runway, sign, height_at):
    """may one come down there with 3 degrees, 10 km before the runway"""
    away = np.arange(600, 10000, 50.0)
    places = runway["center"] - sign * direction(runway["heading"]) * (runway["half"] - 300 + away[:, None])
    return bool(np.all(height_at(places) + np.minimum(0.04 * away, 45) < runway["height"] + away * math.tan(math.radians(3))))


def airport_lines(airport, height_at):
    main, side, up = airport.main, airport.side, airport.height
    along, across = direction(main["heading"]), direction(main["heading"] + 90)
    packed, placed = pack(f"{airport.name}.pc2", ["Pict2", *apron_lines(airport), "ENDPICT"]), []
    ground = [("PC2", main["center"], main["heading"], f'FIL "{airport.name}.pc2"', "ID 0")]

    def thing(name, x, z, heading, *lines):
        ground.append(("GOB", main["center"] + x * side * across + z * along, main["heading"] + heading, "ID 0", *lines, f"NAM {name}", "IFF 0", "FLG 0"))
    edge = airport.TAXIWAY + airport.APRON[0]
    thing("TERMINAL_SHORT", edge + 50, -60, 90 * side)
    thing("TOWER1", edge + 20, 60, 0)
    thing("HANGAR1", edge + 30, 140, -90 * side)
    thing("FUEL_TRUCK", edge - 20, 190, 0)

    def region(kind, tag, center, heading, x, z):
        ground.append(("RGN", center, heading, "ARE {:.2f} {:.2f} {:.2f} {:.2f}".format(-x, -z, x, z), f"ID {kind}", *([f'TAG "{tag}"'] if tag else [])))
    starts = []
    for i, runway in enumerate(airport.runways):
        file, (first, last) = f"{airport.name}{i}.pc2", runway["names"]
        packed += pack(file, ["Pict2", *runway_lines(runway), "ENDPICT"])
        ground.append(("PC2", runway["center"], runway["heading"], f'FIL "{file}"', "ID 0"))
        region(1, f"{airport.name}{first}-{last}", runway["center"], runway["heading"], runway["width"] / 2, runway["half"])
        for sign, name in ((1, first), (-1, last)):
            heading, front, right = runway["heading"] + (90 - 90 * sign), sign * direction(runway["heading"]), sign * direction(runway["heading"] + 90)
            end = runway["center"] - front * runway["half"]
            has_ils = runway["is_lit"] and glide_is_free(runway, sign, height_at)
            print(f"{airport.name} {name}: heading {heading % 360:.1f}, {2 * runway['half']:.0f} x {runway['width']:.0f} m at {up} m, {'ILS' if has_ils else 'no ILS'}")
            if has_ils: # it stands 50 m beside where it leads to, see ground/ils.acp
                ground.append(("GOB", end + front * 300 + right * 50, heading + 180, "ID 0", f'TAG "{name}-{airport.name}"', "NAM ILS", "IFF 0", "FLG 0"))
            if runway["is_lit"]:
                ground.append(("GOB", end + front * 300 - right * (runway["width"] / 2 + 20), heading + 180, "ID 0", "NAM PAPI_LEFT", "IFF 0", "FLG 0"))
            starts.append((f"{airport.name}_{name}", end + front * 40, up + 1, heading, 0))
            starts.append((f"{airport.name}_{name}_FINAL", end - front * 9000, up + 500, heading, 90))
    half = max(main["half"], airport.APRON[1]) + 60
    center = main["center"] + across * side * (edge + 80) / 2
    region(2, "", main["center"] + across * side * (airport.TAXIWAY + airport.APRON[0] / 2), main["heading"], airport.APRON[0] / 2, airport.APRON[1])
    region(4, airport.name, center, main["heading"], (edge + 80) / 2 + main["width"], half)
    region(10, "", main["center"] + across * side * (edge + 20) + along * 60, main["heading"], 1, 1)
    for kind, place, heading, first, *rest in ground:
        height = up + 45 if kind == "RGN" and "ID 10" in rest else up
        # the file or the box of it comes before its place, all else after it
        lines = [first, pos(place, height, heading), *rest] if kind in ("PC2", "RGN") else [pos(place, height, heading), first, *rest]
        placed += [kind, *lines, "END"]
    return packed, placed, starts


def start_lines(name, place, height, heading, speed):
    return [f"N {name}", f"C POSITION {place[0]:.2f}m {height:.2f}m {place[1]:.2f}m", f"C ATTITUDE {-heading:.2f}deg 0.00deg 0.00deg",
        f"C INITSPED {speed:.2f}m/s", f"C CTLTHROT {0.6 if speed else 0:.2f}", f"C CTLLDGEA {'FALSE' if speed > 100 else 'TRUE'}", ""]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("name")
    parser.add_argument("--center", type=float, nargs=2, required=True, metavar=("LATITUDE", "LONGITUDE"))
    parser.add_argument("--size", type=float, nargs=2, required=True, metavar=("WIDTH", "DEPTH"), help="km from west to east, and from south to north")
    parser.add_argument("--spacing", type=float, required=True, help="metres between two heights")
    parser.add_argument("--heights", required=True, metavar="DIRECTORY")
    parser.add_argument("--runways", metavar="DIRECTORY")
    parser.add_argument("--airport", action="append", default=[], metavar="IDENT=NAME")
    parser.add_argument("--magvar", type=float, default=0, help="degrees that magnetic north is east of true north")
    parser.add_argument("--out", default=Path(__file__).resolve().parent.parent / "maps", metavar="DIRECTORY")
    args = parser.parse_args()

    projection, earth = Projection(*args.center), Earth(args.heights)
    half = np.array([round(size * 1000 / args.spacing) * args.spacing / 2 for size in args.size])
    airports = [Airport(name, ident, args.runways, projection) for ident, name in (text.split("=") for text in args.airport)]

    def is_land(places):
        """0 to 1, soft within some metres. The water of the files is 1 for the sea, 2 for lakes and 3 for rivers"""
        lat, lon = projection.to_earth(places[..., 0], places[..., 1])
        pixel = 1 / 3600
        return sum(earth.at(lat + dy * pixel, lon + dx * pixel, "WBM") != 1 for dy in (-0.5, 0.5) for dx in (-0.5, 0.5)) / 4

    for airport in airports:
        airport.choose_side(is_land)
    # nobody lands in the sea because a corner of the runway was cut off
    strips = [box for airport in airports for box in airport.boxes(airport.main, airport.side)[:len(airport.runways)]]

    def land(places):
        out = is_land(places)
        flat = places.reshape(-1, 2)
        for center, heading, low, high in strips:
            if np.linalg.norm(flat - center, axis=1).min() < 5000:
                out = np.maximum(out, in_box((center, heading, (low[0] + 20, low[1] + 140), (high[0] - 20, high[1] - 140)), flat).reshape(out.shape))
        return out

    heights = shape_heights(*node_heights(earth, projection, half, args.spacing, land), airports, half, args.spacing)

    def height_at(places):
        return np.maximum(earth.at(*projection.to_earth(places[..., 0], places[..., 1]), "DEM"), 0)

    polygons = land_polygons(land, half)
    # What is sea says the color of the ground. Lines with AREA would say it too, but the game leaves each cell that they go through as flat as it is in the file.
    lines = ["FIELD", f"FLDNAME {args.name}", "GND {} {} {}".format(*SEA), "SKY 23 106 189", "GNDSPECULAR TRUE", "DEFAREA LAND", "BASEELV 0.00m", f"MAGVAR {args.magvar:.2f}deg", "CANRESUME TRUE"]
    lines += pack("land.pc2", ["Pict2", *(line for polygon in polygons for line in shape("PLG", GREEN, polygon)), "ENDPICT"])
    lines += pack("heights.ter", terrain_lines(heights, args.spacing))
    placed = ["PC2", 'FIL "land.pc2"', pos((0, 0), 0, 0), "ID 0", "END", "TER", 'FIL "heights.ter"', pos(-half, 0, 0), "ID 0", "END"]
    starts = []
    for airport in airports:
        packed, there, begins = airport_lines(airport, height_at)
        lines += packed
        placed += there
        starts += begins
    middle = airports[0].runways[0]["center"] if airports else np.zeros(2)
    for name, heading in (("NORTH", 180), ("SOUTH", 0), ("EAST", 270), ("WEST", 90)):
        starts.append((f"{name}10000_01", middle - direction(heading) * 15000, 3048, heading, 136))

    out = Path(args.out) / "scenery"
    out.mkdir(parents=True, exist_ok=True)
    file = args.name.lower()
    (out / f"{file}.fld").write_text("\n".join(lines + placed) + "\n")
    (out / f"{file}.stp").write_text("\n".join(line for start in starts for line in start_lines(*start)))
    (out / f"sce_{file}.lst").write_text(f"{args.name} scenery/{file}.fld scenery/{file}.stp\n")
    print(f"{heights.shape[1] - 1} x {heights.shape[0] - 1} cells, {len(polygons)} pieces of land with {sum(map(len, polygons))} corners, up to {heights.max():.0f} m")


if __name__ == "__main__":
    main()
