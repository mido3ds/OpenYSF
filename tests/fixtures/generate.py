#!/usr/bin/env python3
"""Writes the images and sounds of this directory. Everything is made up here, nothing comes from YSFLIGHT.

The text files next to it are written by hand. Together they look like a YSFLIGHT installation to open-ysf --assets.
"""
import math
import struct
import wave
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
RATE = 8000


def write_png(path, width, height, color_type, pixel):
    """color_type: 0 is gray, 4 is gray and alpha. pixel(x, y) returns the bytes of one pixel."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    rows = b"".join(b"\0" + b"".join(pixel(x, y) for x in range(width)) for y in range(height))
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(rows))
        + chunk(b"IEND", b"")
    )


def write_wav(path, frequency):
    """a tenth of a second that loops without a click"""
    count = RATE // 10
    cycles = round(frequency * count / RATE)
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(1)
        out.setframerate(RATE)
        out.writeframes(bytes(128 + round(40 * math.sin(2 * math.pi * cycles * i / count)) for i in range(count)))


# checkers for the ground, a round spot for lights
write_png(HERE / "misc/groundtile.png", 16, 16, 0, lambda x, y: bytes([255 if (x // 4 + y // 4) % 2 else 200]))
write_png(HERE / "misc/rwlight.png", 8, 8, 4, lambda x, y: bytes([255, 255 if math.hypot(x - 3.5, y - 3.5) < 4 else 0]))

for i in range(10):
    write_wav(HERE / f"sound/engine{i}.wav", 100 + 40 * i)
    write_wav(HERE / f"sound/prop{i}.wav", 50 + 20 * i)
write_wav(HERE / "sound/burner.wav", 600)
