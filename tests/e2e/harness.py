"""What all the end-to-end tests share. A test file ends with `harness.main()`.

Environment, set by ctest:
    OPENYSF_EXE    the game, build/bin/Debug/open-ysf if not set
    OPENYSF_SHARD  "2/4" runs the third of 4 parts of what shard() is given
    OPENYSF_REALISTIC  "1" flies with realistic flight, "0" as before if not set
    OPENYSF_WEB    build-web/bin/Release/open-ysf.html, to test the game on that page
"""
import os
import struct
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from openysf_client import DEFAULT_EXE, CommandError, Game, GameError  # noqa: E402, F401

EXE = os.environ.get("OPENYSF_EXE") or str(DEFAULT_EXE)
FIXTURES = ROOT / "tests/fixtures"
EXIT_SKIPPED = 77  # SKIP_RETURN_CODE in CMakeLists.txt
REALISTIC = os.environ.get("OPENYSF_REALISTIC", "0")

os.environ.pop("OPENYSF_CONFIG_DIR", None)  # the options of the user stay out of the tests, and what tests set out of them
os.environ["OPENYSF_MAPS_DIR"] = os.devnull  # none, those of the repository belong to the original files


def _game(args=(), env=None, **kwargs):
    """flies as REALISTIC says if neither args nor the options of the user do"""
    if env and "OPENYSF_CONFIG_DIR" in env:
        settings = Path(env["OPENYSF_CONFIG_DIR"]) / "settings.cfg"
        if not settings.exists():
            settings.parent.mkdir(parents=True, exist_ok=True)
            settings.write_text(f"realistic_flight {'true' if REALISTIC == '1' else 'false'}\n")
    else:
        args = ["--realistic", REALISTIC, *args]  # the last one of a kind counts
    return Game(args=args, env=env, **{"size": (320, 240), **kwargs})


def fixture_game(args=(), **kwargs):
    """the game with the made up data of tests/fixtures, on a page if OPENYSF_WEB is one"""
    if os.environ.get("OPENYSF_WEB"):
        from web_game import WebGame
        return WebGame(**{"assets": FIXTURES, "size": (320, 240), "args": args, "realistic": REALISTIC, **kwargs})
    return _game(args, **{"assets": FIXTURES, **kwargs})


def original_game(args=(), **kwargs):
    """The game with the user's own YSFLIGHT files, skips the test without them.
    Keep these tests in files of their own (test_assets_*.py), so that ctest reports the file as skipped."""
    try:
        return _game(args, **{**kwargs, "env": {"OPENYSF_MAPS_DIR": "", **(kwargs.get("env") or {})}})
    except GameError as err:
        if "OpenYSF needs the data files of YSFLIGHT" in str(err):
            raise unittest.SkipTest("no YSFLIGHT files, set OPENYSF_ASSETS_DIR") from None
        raise


def shard(items):
    index, count = map(int, os.environ.get("OPENYSF_SHARD", "0/1").split("/"))
    return items[index::count]


def read_png(path):
    """(width, height, [(r, g, b), ...]) of an 8 bit RGB or RGBA image"""
    data = Path(path).read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    chunks, pos = {}, 8
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        chunks[kind] = chunks.get(kind, b"") + data[pos + 8:pos + 8 + length]
        pos += 12 + length
    width, height, depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
    assert depth == 8 and color_type in (2, 6) and interlace == 0, "not a simple RGB image"

    size = 3 if color_type == 2 else 4  # bytes of a pixel
    raw, stride = zlib.decompress(chunks[b"IDAT"]), width * size
    pixels, above = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride if kind else 0):
            left, up = row[i - size] if i >= size else 0, above[i]
            corner = above[i - size] if i >= size else 0
            if kind == 1:
                predicted = left
            elif kind == 2:
                predicted = up
            elif kind == 3:
                predicted = (left + up) // 2
            else:
                predicted = min((left, up, corner), key=lambda value: abs(left + up - corner - value))
            row[i] = (row[i] + predicted) & 0xFF
        pixels += zip(row[0::size], row[1::size], row[2::size])
        above = row
    return width, height, pixels


def difference(path_a, path_b):
    """part of the pixels that differ, 0 to 1"""
    a, b = read_png(path_a), read_png(path_b)
    assert a[:2] == b[:2], "the pictures have different sizes"
    return sum(p != q for p, q in zip(a[2], b[2])) / len(a[2])


def main():
    result = unittest.main(module="__main__", exit=False, verbosity=2).result
    if not result.wasSuccessful():
        sys.exit(1)
    if result.skipped and result.testsRun <= len(result.skipped):
        sys.exit(EXIT_SKIPPED)
    sys.exit(0 if result.testsRun else 1)
