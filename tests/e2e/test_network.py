"""Multiplayer: a server and clients, each its own process, on the loopback of this computer."""
import math
import os
import signal
import socket
import subprocess
import tempfile
import time
import unittest

import harness


def far(a, b):
    return math.dist(a["position"], b["position"])


class Party(unittest.TestCase):
    """a server and two clients, that advance together"""

    def setUp(self):
        self.server = self.start(args=["--host", "--port", "0", "--name", "Host"])
        self.address = f"127.0.0.1:{self.net(self.server)['port']}"
        self.anna = self.start(args=["--join", self.address, "--name", "Anna"])
        self.bob = self.start()
        self.bob.command("net", "join", self.address, "name=Bob")
        self.games = [self.server, self.anna, self.bob]
        self.wait(lambda: all(len(self.net(game)["players"]) == 3 and len(game.state()["aircraft"]) == 3 for game in self.games))

    def start(self, **kwargs):
        game = harness.fixture_game(**kwargs)
        self.addCleanup(game.close)
        return game

    def net(self, game):
        return game.command("net", "status")["network"]

    def step(self, frames):
        for _ in range(frames):
            for game in self.games:
                game.step(1)

    def wait(self, done, frames=900):
        for _ in range(0, frames, 10):
            if done():
                return
            self.step(10)
        self.assertTrue(done(), [self.net(game) for game in self.games])

    def fly(self, game, x):
        game.set("aircraft.0.position", x, -800, 0)
        game.set("aircraft.0.attitude", 0, 0, 0)
        game.set("aircraft.0.velocity", 0, 0, 80)
        game.set("aircraft.0.throttle", 0.7)

    def own(self, game):
        state = game.state()
        return state["aircraft"][state["player"]]

    def seen(self, game, owner):
        """the aircraft of another player: the nearest one that this game doesn't fly"""
        others = [aircraft for aircraft in game.state()["aircraft"] if aircraft["is_remote"]]
        return min(others, key=lambda aircraft: far(aircraft, self.own(owner)))

    def test_command_line_of_the_manual(self):
        server = self.start(args=["-server", "Carl", "TEST_FIELD_TURNED", "-netport", "0"])
        port = self.net(server)["port"]
        client = self.start(args=["-client", "Dora", f"127.0.0.1:{port}"])
        self.games += [server, client]
        self.wait(lambda: len(self.net(client)["players"]) == 2)
        self.assertEqual({player["name"] for player in self.net(server)["players"]}, {"Carl", "Dora"})
        self.assertEqual(client.state()["scenery"]["name"], "TEST_FIELD_TURNED")

    def test_realistic_flight_of_the_server(self):
        server = self.start(args=["--realistic", "1", "--host", "--port", "0"])
        client = self.start(args=["--realistic", "0", "--join", f"127.0.0.1:{self.net(server)['port']}"])
        self.games = [server, client]
        self.wait(lambda: len(client.state()["aircraft"]) == 2)
        self.assertTrue(server.state()["realistic"] and client.state()["realistic"])
        client.command("net", "leave")
        client.step(1)
        self.assertTrue(client.state()["realistic"])  # as long as this flight goes on
        client.command("load-scenery", "TEST_FIELD")
        self.assertFalse(client.state()["realistic"])

    def test_fly_and_chat(self):
        self.fly(self.server, 0)
        self.fly(self.anna, 300)
        self.fly(self.bob, -300)
        self.step(90)
        for game, owner in ((self.anna, self.bob), (self.bob, self.anna), (self.server, self.anna), (self.anna, self.server)):
            seen, flown = self.seen(game, owner), self.own(owner)
            self.assertLess(far(seen, flown), 12, (seen["position"], flown["position"]))
            self.assertGreater(seen["velocity"][2], 60)

        # by the keyboard
        self.anna.key("press", "F12")
        self.anna.step(1)
        self.anna.command("text", "hell\u00f6 G")  # G doesn't touch the gear
        gear = self.own(self.anna)["controls"]["gear"]["command"]
        self.anna.key("press", "G")
        self.anna.step(1)
        self.assertEqual(self.own(self.anna)["controls"]["gear"]["command"], gear)
        self.assertEqual(self.net(self.anna)["chat_line"], "hello G")  # the HUD has no letters with accents
        self.anna.key("press", "Return")
        self.wait(lambda: all("Anna: hello G" in self.net(game)["chat"] for game in self.games))
        self.assertEqual(self.net(self.anna)["chat_line"], "")
        with tempfile.TemporaryDirectory() as directory:
            self.anna.screenshot(f"{directory}/anna.png")  # draws names and lines

        self.server.command("net", "kick", self.net(self.bob)["player"])
        self.wait(lambda: self.net(self.bob)["role"] == "none")
        self.assertIn("sent you away", self.net(self.bob)["error"])
        self.anna.command("net", "leave")
        self.wait(lambda: len(self.server.state()["aircraft"]) == 1)
        self.assertEqual([player["name"] for player in self.net(self.server)["players"]], ["Host"])
        self.assertEqual(len(self.anna.state()["aircraft"]), 1)

    def test_bad_network(self):
        for game in self.games:
            game.set("network.loss", 0.1)
            game.set("network.latency", 0.06)
            game.set("network.jitter", 0.03)
        self.fly(self.server, 0)
        self.fly(self.anna, 300)
        self.fly(self.bob, -300)
        self.step(120)
        self.assertLess(far(self.seen(self.bob, self.anna), self.own(self.anna)), 25)
        self.anna.command("net", "chat", "can you hear me")
        self.wait(lambda: "Anna: can you hear me" in self.net(self.bob)["chat"])

    def test_damage_and_weather(self):
        self.server.set("environment.night", 1)
        index = next(i for i, aircraft in enumerate(self.server.state()["aircraft"]) if aircraft["is_remote"])
        self.server.command("damage", index, 1000)
        self.wait(lambda: any(self.own(game)["damage"]["destroyed"] for game in (self.anna, self.bob)))
        victim = next(game for game in (self.anna, self.bob) if self.own(game)["damage"]["destroyed"])
        victim.key("press", "Return")
        self.wait(lambda: not any(a["damage"]["destroyed"] for game in self.games for a in game.state()["aircraft"]))
        self.assertTrue(all(len(game.state()["aircraft"]) == 3 for game in self.games))

    def test_commands(self):
        for args in (("leave", "now", "please", "x", "y"), ("chat",), ("kick", 99), ("lock", "x"), ("join",), ("host", "port=x"), ("dance",)):
            with self.subTest(args=args), self.assertRaises(harness.CommandError):
                self.server.command("net", *args)


class Alone(unittest.TestCase):
    def test_off_by_default(self):
        with harness.fixture_game() as game:
            self.assertEqual(game.state()["network"]["role"], "none")
            with self.assertRaises(harness.CommandError):
                game.command("net", "chat", "hello")

    def test_no_server(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as deaf, harness.fixture_game() as game:
            deaf.bind(("127.0.0.1", 0))
            game.command("net", "join", f"127.0.0.1:{deaf.getsockname()[1]}")
            game.step(11 * 60)
            network = game.state()["network"]
            self.assertEqual((network["role"], network["error"]), ("none", "no answer"))
            self.assertTrue(deaf.recv(2048).startswith(b"OYSF"))

    def test_bad_arguments(self):
        for args in (["--join"], ["--join", ":5"], ["--host", "--dedicated"], ["--port", "70000"], ["--bind", "here"], ["--port", "-1"]):
            with self.subTest(args=args):
                done = subprocess.run([harness.EXE, *args], capture_output=True, timeout=30)
                self.assertEqual(done.returncode, 1)
                self.assertIn(b"usage", done.stderr)


@unittest.skipIf(os.name == "nt", "Windows can't send Ctrl+C to one process")
class Dedicated(unittest.TestCase):
    def test_play_on_a_dedicated_server(self):
        with tempfile.TemporaryFile() as log:
            server = subprocess.Popen(
                [harness.EXE, "--assets", str(harness.FIXTURES), "--dedicated", "--port", "0", "--scenery", "TEST_FIELD_TURNED",
                 "--realistic", "0"],
                stdout=subprocess.DEVNULL, stderr=log)
            self.addCleanup(server.kill)

            def read():
                log.seek(0)
                return log.read().decode(errors="replace")

            def wait(done, what):
                end = time.monotonic() + 30
                while not done():
                    self.assertIsNone(server.poll(), read())
                    self.assertLess(time.monotonic(), end, f"{what}\n{read()}")
                    time.sleep(0.02)

            wait(lambda: "server at 127.0.0.1:" in read(), "it doesn't start")
            port = read().split("server at 127.0.0.1:")[1].split(",")[0]
            with harness.fixture_game(args=["--realistic", "1"]) as anna, harness.fixture_game() as bob:
                for game, name in ((anna, "Anna"), (bob, "Bob")):
                    game.command("net", "join", f"127.0.0.1:{port}", f"name={name}")

                def both_see_two():
                    states = [anna.state(), bob.state()]
                    anna.step(1)
                    bob.step(1)
                    return all(len(state["aircraft"]) == 2 and len(state["network"]["players"]) == 2 for state in states)

                wait(both_see_two, "they don't see each other")
                self.assertEqual(anna.state()["network"]["role"], "client")
                self.assertFalse(anna.state()["realistic"])  # as the server flies

                server.send_signal(signal.SIGINT)
                self.assertEqual(server.wait(20), 0, read())
                for _ in range(100):
                    anna.step(1)
                    time.sleep(0.005)
                    if anna.state()["network"]["role"] == "none":
                        break
                self.assertEqual(anna.state()["network"]["error"], "the server was closed")


if __name__ == "__main__":
    harness.main()
