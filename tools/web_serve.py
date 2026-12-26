#!/usr/bin/env python3
"""Serves the page of a browser build to this computer and to phones in the same Wi-Fi or Tailscale network, until Ctrl+C.

    python3 tools/web_serve.py [<directory>] [<port>] [--game <open-ysf> [<argument>...]]

With --game all who open the page can fly together. <open-ysf> is a game of this computer, of the same version as the page. It runs as a dedicated
server with these arguments, for example --scenery HAWAII, as long as somebody is there.
"""
import base64
import hashlib
import http.server
import ipaddress
import os
import select
import signal
import socket
import socketserver
import subprocess
import sys
import threading
import time
import urllib.parse
from pathlib import Path

PAGE = "open-ysf.html"
PACKED = (("br", ".br"), ("gzip", ".gz"))  # by tools/web_compress.js, the smallest first


class Flight:
    """the dedicated server that all visitors play at. Only this computer can reach it"""
    VISITORS_MAX = 16  # the game itself has room for one more
    STAYS = 60  # seconds without anybody, so who loads the page again finds the same flight

    def __init__(self, exe, arguments=()):
        self._command = [str(exe), "--dedicated", *arguments]
        self._lock = threading.Lock()
        self._process, self._port, self._visitors, self._left_at = None, 0, 0, 0

    def enter(self):
        """port of the game, None if it's full"""
        with self._lock:
            if self._visitors >= self.VISITORS_MAX:
                return None
            if self._process is None or self._process.poll() is not None:
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                    probe.bind(("127.0.0.1", 0))
                    self._port = probe.getsockname()[1]
                self._process = subprocess.Popen([*self._command, "--bind", "127.0.0.1", "--port", str(self._port)], stdin=subprocess.DEVNULL)
            self._visitors += 1
            return self._port

    def leave(self):
        with self._lock:
            self._visitors -= 1
            self._left_at = time.monotonic()
        timer = threading.Timer(self.STAYS, self._end_if_empty)
        timer.daemon = True
        timer.start()

    def _end_if_empty(self):
        with self._lock:
            if not self._visitors and time.monotonic() - self._left_at >= self.STAYS:
                self._end()

    def _end(self):
        if self._process:
            self._process.terminate()
            self._process.wait()
            self._process = None

    def end(self):
        with self._lock:
            self._end()


PACKET_MAX = 1200  # NET_PACKET_MAX of src/net_codec.h


def take_messages(buffer):
    """the complete messages of a WebSocket at the begin of a bytearray, as (opcode, content). ValueError at what our page never sends"""
    messages = []
    while len(buffer) >= 2:
        opcode, size, begin = buffer[0], buffer[1] & 0x7F, 2
        if not opcode & 0x80 or not buffer[1] & 0x80 or size == 127:
            raise ValueError("in pieces, without a mask or too long")
        if size == 126:
            size, begin = int.from_bytes(buffer[2:4], "big"), 4
        if size > PACKET_MAX:
            raise ValueError("too long")
        end = begin + 4 + size
        if len(buffer) < end:
            break
        mask = (bytes(buffer[begin:begin + 4]) * (size // 4 + 1))[:size]
        content = int.from_bytes(buffer[begin + 4:end], "big") ^ int.from_bytes(mask, "big")
        messages.append((opcode & 0x7F, content.to_bytes(size, "big")))
        del buffer[:end]
    return messages


def pass_on(browser, game):
    """packets between the WebSocket of a page and the UDP socket of a game, until one of them ends. As UDP does it: what can't leave now is lost"""
    BINARY, CLOSE = 2, 8
    SILENCE_MAX = 30  # seconds
    PACKETS_MAX = 300  # in a second, a game sends less than 100
    received, to_send = bytearray(), b""
    heard_at = second = time.monotonic()
    packets = 0
    while True:
        readable, _, _ = select.select([browser, game], [browser] if to_send else [], [], 1)
        now = time.monotonic()
        if now - heard_at > SILENCE_MAX:
            return
        if now - second >= 1:
            second, packets = now, 0
        if browser in readable:
            data = browser.recv(65536)
            if not data:
                return
            heard_at = now
            received += data
            for opcode, content in take_messages(received):
                if opcode == CLOSE:
                    return
                packets += 1
                if opcode == BINARY and content and packets <= PACKETS_MAX:
                    try:
                        game.send(content)
                    except OSError:
                        pass  # it hasn't begun yet, or has just ended
        if game in readable:
            try:
                packet = game.recv(PACKET_MAX)
            except OSError:
                packet = b""
            if packet and not to_send:
                size = len(packet)
                to_send = bytes([0x80 | BINARY, size] if size < 126 else [0x80 | BINARY, 126, size >> 8, size & 0xFF]) + packet
        if to_send:
            try:
                to_send = to_send[browser.send(to_send):]
            except BlockingIOError:
                pass


class Server(http.server.ThreadingHTTPServer):
    def server_bind(self):
        socketserver.TCPServer.server_bind(self)  # without the lookup of HTTPServer
        self.server_name, self.server_port = self.server_address

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):  # a browser may go at any time
            super().handle_error(request, client_address)


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    packed = None  # encoding of the file that is sent, and the size that it has without it
    flight = None

    def do_GET(self):
        path, mark, query = self.path.partition("?")
        if path == "/play":
            return self._play()
        self.path = ("/" + PAGE if path == "/" else path) + mark + query
        super().do_GET()

    def _play(self):
        key = self.headers.get("Sec-WebSocket-Key")
        if self.flight is None:
            return self.send_error(404)
        if not key or self.headers.get("Upgrade", "").lower() != "websocket":
            return self.send_error(400)
        if urllib.parse.urlsplit(self.headers.get("Origin", "")).netloc != self.headers.get("Host"):
            return self.send_error(403)  # the page of somebody else
        port = self.flight.enter()
        if port is None:
            return self.send_error(503)
        self.close_connection = True
        try:
            self.send_response(101)
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            self.send_header("Sec-WebSocket-Accept", base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode())
            self.end_headers()
            self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 32768)  # what waits here is too old when it arrives
            self.connection.setblocking(False)
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as game:
                game.connect(("127.0.0.1", port))
                game.setblocking(False)
                pass_on(self.connection, game)
        except (ValueError, OSError):
            pass  # not our page, or it's gone
        finally:
            self.flight.leave()

    def translate_path(self, path):
        file = super().translate_path(path)
        accepted = [encoding.strip() for encoding in self.headers.get("Accept-Encoding", "").split(",")]
        for encoding, suffix in PACKED:
            # an older one is of the build before
            if encoding in accepted and os.path.isfile(file) and os.path.isfile(file + suffix) and os.path.getmtime(file + suffix) >= os.path.getmtime(file):
                self.packed = encoding, os.path.getsize(file)
                return file + suffix
        return file

    def send_head(self):
        # only the same date is the same file: another build may be older than what the browser has
        file, since = self.translate_path(self.path), self.headers["If-Modified-Since"]
        if since and os.path.isfile(file) and since != self.date_time_string(os.path.getmtime(file)):
            del self.headers["If-Modified-Since"]
        return super().send_head()

    def guess_type(self, path):
        return super().guess_type(os.path.splitext(path)[0] if self.packed else path)

    def end_headers(self):
        if self.packed:
            self.send_header("Content-Encoding", self.packed[0])
            self.send_header("X-Uncompressed-Length", str(self.packed[1]))  # page.js shows how much of it has arrived
            self.packed = None  # the next request may come by the same connection
        self.send_header("Vary", "Accept-Encoding")
        self.send_header("Cache-Control", "no-cache")  # ask each time if there is a newer one, else old scripts meet a new game after a build
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404)

    def log_message(self, *_):
        pass


def address_towards(target):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect((target, 9))  # sends nothing, but the system chooses which address it would send from
            return probe.getsockname()[0]
        except OSError:
            return None


def main():
    arguments, game = sys.argv[1:], []
    if "--game" in arguments:
        at = arguments.index("--game")
        arguments, game = arguments[:at], arguments[at + 1:]
        if not game or not os.access(game[0], os.X_OK):
            sys.exit("--game needs the path of open-ysf")
    directory = Path(arguments[0] if arguments else Path(__file__).resolve().parents[1] / "build-web/bin/Release")
    port = int(arguments[1]) if len(arguments) > 1 else 8000
    if not (directory / PAGE).is_file():
        sys.exit(f"no {PAGE} in {directory}, build it first")
    if game:
        Handler.flight = Flight(os.path.abspath(game[0]), game[1:])
    server = Server(("0.0.0.0", port), lambda *args: Handler(*args, directory=directory))
    print(f"on this computer:   http://localhost:{port}/")
    if wifi := address_towards("192.0.2.1"):
        print(f"in the same Wi-Fi:  http://{wifi}:{port}/")
    tailscale = address_towards("100.100.100.100")  # its own name server
    if tailscale and ipaddress.ip_address(tailscale) in ipaddress.ip_network("100.64.0.0/10"):
        print(f"over Tailscale:     http://{tailscale}:{port}/")
    print("Everybody in these networks can open it, and gets your YSFLIGHT files with it, until you press Ctrl+C.", flush=True)
    if game:
        print("They can fly together and write to each other.", flush=True)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit())
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        if Handler.flight:
            Handler.flight.end()


if __name__ == "__main__":
    main()
