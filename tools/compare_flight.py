#!/usr/bin/env python3
"""Does another build of open-ysf fly as this one, to the last bit? And how long does a step of its simulation take?

    python3 tools/compare_flight.py record <open-ysf> <out.json> [<argument of the game>...]
    python3 tools/compare_flight.py compare <before.json> <after.json>
    python3 tools/compare_flight.py time <open-ysf> [<argument of the game>...]

`record` flies all aircraft of the user's own YSFLIGHT files by a script, and lets computers fight, land and fly missions. What it writes
comes from these files, so it stays on this computer. With `--assets tests/fixtures` it flies the made up ones.
`compare` ignores what only the second one knows of.
"""
import json
import sys
import time

from openysf_client import CommandError, Game

SECONDS = 60  # steps
MODES = (
    ("air-combat", "aircraft=F-15C_EAGLE", "opponents=2", "wingmen=1"),
    ("air-combat", "aircraft=P-51_MUSTANG", "opponents=2", "wingmen=1"),
    ("close-air-support", "aircraft=A-10A_THUNDERBOLT2", "wingmen=1"),
    ("intercept", "aircraft=F-14_TOMCAT", "opponents=2"),
)
MISSIONS = ("P51vsA6M5.yfs", "SpitfireVsFw190.yfs", "PiratesAttack.yfs", "IFR_Short_Misawa_to_Hachinohe.yfs")


def fly(game, name, out):
    """in the air, into a stall, and on the ground until it takes off"""
    index = game.command("spawn", name)["index"]
    game.command("player", "none")
    game.step(1)  # stands on its wheels
    height = game.state()["aircraft"][index]["altitude"]

    def control(seconds, **values):
        for key, value in values.items():
            game.set(f"aircraft.{index}.{key}", *(value if isinstance(value, tuple) else (value,)))
        game.step(seconds * SECONDS)
        out.append(game.state()["aircraft"][index])

    control(4, position=(0, -3000, 0), attitude=(0, 0, 0), velocity=(0, 0, 130), gear=0, wheel_brake=0, throttle=0.8, engine_speed=0.8)
    control(1, aileron=0.5)
    control(6, aileron=0, elevator=-0.5, throttle=1, afterburner=1)
    control(3, elevator=0.1, rudder=0.6, flap=1, spoiler=1)
    control(8, rudder=0, flap=0, spoiler=0, throttle=0, afterburner=0, elevator=-1)
    control(8)
    control(6, elevator=0)
    control(4, position=(0, -1000, 0), attitude=(0, 0, 0), velocity=(0, 0, 20), angular_velocity=(0, 0, 0), nozzle=1, throttle=0.8, engine_speed=0.8)
    control(4, elevator=0.5, aileron=0.2, throttle=1)
    control(1, position=(0, -height, 0), attitude=(0, 0, 0), velocity=(0, 0, 0), angular_velocity=(0, 0, 0), elevator=0, aileron=0,
            nozzle=0, gear=1, throttle=0, engine_speed=0)
    control(12, throttle=1, elevator=-0.3)
    control(12)
    control(8, throttle=0, elevator=0, wheel_brake=1)
    game.command("remove", index)


def watch(game, seconds, out):
    for _ in range(seconds // 10):
        game.step(10 * SECONDS)
        out.append(game.state())


def record(exe, path, *args):
    flights = {}
    with Game(exe, size=(64, 48), timeout=600, args=args) as game:
        game.set("settings.traffic", 0)
        game.set("settings.collision", 0)  # else some are gone after the stall, and don't take off
        game.command("remove", 0)
        for name in game.names("aircraft"):
            fly(game, name, flights.setdefault(name, []))
            print(name, flush=True)

    def begin(what, command, seconds):
        with Game(exe, size=(64, 48), timeout=600, args=args) as game:
            try:
                command(game)
            except CommandError as err:
                print(f"{what} is left out: {err}")
                return
            watch(game, seconds, flights.setdefault(what, []))
            print(what, flush=True)

    for mode in MODES:
        begin(" ".join(mode), lambda game: game.command("mode", *mode), 120)
    for mission in MISSIONS:
        begin(mission, lambda game: game.command("load-mission", mission), 120)
    begin("traffic", lambda game: game.command("load-scenery", "AOMORI"), 240)
    with open(path, "w") as file:
        json.dump(flights, file)


def differences(before, after, path=""):
    if isinstance(before, dict) and isinstance(after, dict):
        for key, value in before.items():
            yield from differences(value, after[key], f"{path}/{key}") if key in after else [(f"{path}/{key}", value, "nothing")]
    elif isinstance(before, list) and isinstance(after, list) and len(before) == len(after):
        for i, (a, b) in enumerate(zip(before, after)):
            yield from differences(a, b, f"{path}/{i}")
    elif before != after:
        yield path, before, after


def compare(before_path, after_path):
    with open(before_path) as before, open(after_path) as after:
        before, after = json.load(before), json.load(after)
    changed = 0
    for name, flight in before.items():
        first = next(differences(flight, after.get(name)), None)
        if first:
            changed += 1
            print(f"{name}{first[0]}: {str(first[1])[:60]} -> {str(first[2])[:60]}")
    print(f"{changed} of {len(before)} flights differ")
    return changed > 0


def measure(exe, *args):
    """milliseconds of a step with 20 aircraft around a mountain, half of them low, the best of some tries"""
    with Game(exe, size=(64, 48), timeout=600, args=args) as game:
        game.set("settings.traffic", 0)
        game.command("load-scenery", "HAWAII")
        game.set("wind", 10, 0, 5)  # in calm air nobody looks for the ground below him
        game.command("remove", 0)
        for i, name in enumerate(game.names("aircraft")[::4][:20]):
            game.command("spawn", name)
            altitude = 5000 if i % 2 else 2700
            game.set(f"aircraft.{i}.position", 126000 + 400 * i, -altitude - 50 * i, -65000)
            game.set(f"aircraft.{i}.velocity", 0, 0, 130)
            game.set(f"aircraft.{i}.gear", 0)
            game.set(f"aircraft.{i}.throttle", 0.8)
        game.step(1)  # until then they still stand on the runway where they were spawned, and would take off from it
        for i in range(20):
            try:
                game.command("pilot", i, "circle", f"altitude={5000 if i % 2 else 2700}")
            except CommandError:
                pass  # nobody flies helicopters
        game.step(600)
        best = float("inf")
        for _ in range(7):
            begin = time.perf_counter()
            game.step(600)
            best = min(best, (time.perf_counter() - begin) / 600)
        flying = sum(not a["damage"]["destroyed"] for a in game.state()["aircraft"])
    print(f"{best * 1000:.3f} ms, {flying} aircraft")


if __name__ == "__main__":
    commands = {"record": record, "compare": compare, "time": measure}
    if len(sys.argv) < 3 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    sys.exit(commands[sys.argv[1]](*sys.argv[2:]))
