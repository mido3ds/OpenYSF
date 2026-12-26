"""The way of packets from a page to the dedicated server and back, by tools/web_serve.py. No browser and no game: a small program answers in place of it."""
import os
import random
import socket
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

import harness
import web_serve

# sends back what it gets, with the last byte first. "quit" ends it
GAME = f"""#!{sys.executable}
import socket, sys
game = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
game.bind((sys.argv[sys.argv.index("--bind") + 1], int(sys.argv[sys.argv.index("--port") + 1])))
packet = b""
while packet != b"quit":
    packet, visitor = game.recvfrom(2000)
    game.sendto(packet[::-1], visitor)
"""


class Page:
    """the WebSocket of a browser"""

    def __init__(self, port, **headers):
        host = f"127.0.0.1:{port}"
        headers = {"Host": host, "Origin": f"http://{host}", "Upgrade": "websocket", "Connection": "Upgrade",
            "Sec-WebSocket-Key": "dGhlIHNhbXBsZSBub25jZQ==", "Sec-WebSocket-Version": "13", **headers}
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=10)
        self.socket.sendall("\r\n".join(["GET /play HTTP/1.1", *(f"{name}: {value}" for name, value in headers.items() if value), "", ""]).encode())
        self.stream = self.socket.makefile("rb")
        self.status = int(self.stream.readline().split()[1])
        self.headers = {}
        while line := self.stream.readline().strip():
            name, _, value = line.decode().partition(": ")
            self.headers[name] = value

    def send(self, content, first=0x82, mask=b"\x01\x02\x03\xff"):
        size = [len(content)] if len(content) < 126 else [126, *len(content).to_bytes(2, "big")]
        self.socket.sendall(bytes([first, 0x80 | size[0], *size[1:]]) + mask + bytes(byte ^ mask[i % 4] for i, byte in enumerate(content)))

    def receive(self):
        first, size = self.stream.read(2)
        assert first == 0x82, first
        return self.stream.read(int.from_bytes(self.stream.read(2), "big") if size == 126 else size)

    def ask(self, content):
        """again and again until there is an answer, as the game does it, because what comes before the program has begun is lost"""
        self.socket.settimeout(0.2)
        for _ in range(50):
            self.send(content)
            try:
                return self.receive()
            except TimeoutError:
                self.stream = self.socket.makefile("rb")  # one that had a timeout reads no more
        raise AssertionError("no answer")

    def is_closed(self):
        self.socket.settimeout(10)
        try:
            while self.socket.recv(4096):
                pass
        except ConnectionError:
            pass  # it closed with some of our bytes unread
        return True

    def close(self):
        self.stream.close()
        self.socket.close()


@unittest.skipIf(os.name == "nt", "no scripts as programs")
class TestRelay(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        exe = Path(directory.name) / "game"
        exe.write_text(GAME)
        exe.chmod(0o755)
        self.flight = web_serve.Flight(exe)
        self.addCleanup(self.flight.end)
        self.handler = type("Handler", (web_serve.Handler,), {"flight": self.flight})
        self.server = web_serve.Server(("127.0.0.1", 0), self.handler)
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def open(self, **headers):
        page = Page(self.server.server_port, **headers)
        self.addCleanup(page.close)
        return page

    def wait(self, done):
        for _ in range(200):
            if done():
                return
            time.sleep(0.05)
        self.fail("it never happened")

    def test_packets(self):
        anna, bob = self.open(), self.open()
        self.assertEqual(anna.status, 101)
        self.assertEqual(anna.headers["Sec-WebSocket-Accept"], "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")  # the example of RFC 6455
        self.assertEqual(anna.ask(b"anna"), b"anna"[::-1])
        self.assertEqual(bob.ask(b"bob 1"), b"bob 1"[::-1])
        for size in (1, 125, 126, 1200):
            packet = random.randbytes(size)
            anna.send(packet)
            bob.send(packet[::-1])
            self.assertEqual(anna.receive(), packet[::-1])
            self.assertEqual(bob.receive(), packet)  # each gets his own
        anna.send(b"")  # nothing to pass on
        anna.send(b"x", first=0x8A)  # a pong
        anna.send(b"last")
        self.assertEqual(anna.receive(), b"tsal")

    def test_too_many_packets(self):
        page = self.open()
        page.ask(b"hello")
        time.sleep(1.1)
        for _ in range(1000):
            page.send(b"flood")
        page.socket.settimeout(0.5)
        answers = 0
        try:
            while page.receive():
                answers += 1
        except TimeoutError:
            pass
        self.assertTrue(100 < answers < 700, answers)

    def test_who_may_not_come(self):
        self.handler.flight = None  # started without --game
        self.assertEqual(self.open().status, 404)
        self.handler.flight = self.flight
        self.assertEqual(self.open(Origin="https://example.org").status, 403)
        self.assertEqual(self.open(Origin=None).status, 403)
        self.assertEqual(self.open(Upgrade=None).status, 400)
        self.assertIsNone(self.flight._process)
        self.flight.VISITORS_MAX = 2
        pages = [self.open(), self.open()]
        self.assertEqual([page.status for page in pages], [101, 101])
        self.assertEqual(self.open().status, 503)
        pages[0].close()
        self.wait(lambda: self.flight._visitors == 1)
        self.assertEqual(self.open().status, 101)

    def test_garbage(self):
        good = self.open()
        good.ask(b"hello")
        for what in (
            b"\x82\x04abcd",  # without a mask
            b"\x02\x84" + bytes(8),  # the first piece of one
            b"\x82\xfe\x04\xb1" + bytes(4 + 1201),
            b"\x82\xff" + b"\xff" * 8,
            random.Random(1).randbytes(5000),
        ):
            with self.subTest(what=what[:12]):
                page = self.open()
                page.socket.sendall(what)
                self.assertTrue(page.is_closed())
        self.wait(lambda: self.flight._visitors == 1)
        good.send(b"still here")
        self.assertEqual(good.receive(), b"ereh llits")

    def test_game_runs_only_for_visitors(self):
        self.flight.STAYS = 0.3
        page = self.open()
        page.ask(b"hello")
        first = self.flight._process
        page.send(b"", first=0x88)  # the page closes it
        self.assertTrue(page.is_closed())
        page = self.open()  # and is loaded again
        page.ask(b"hello")
        time.sleep(0.6)
        self.assertIs(self.flight._process, first)
        page.close()
        self.wait(lambda: self.flight._process is None)
        self.assertIsNotNone(first.returncode)

        page = self.open()
        page.ask(b"hello")
        second = self.flight._process
        page.send(b"quit")  # a game that crashed
        second.wait(10)
        page.send(b"is anybody there")
        self.open().ask(b"hello")
        self.assertIsNot(self.flight._process, second)


if __name__ == "__main__":
    harness.main()
