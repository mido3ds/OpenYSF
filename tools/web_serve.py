#!/usr/bin/env python3
"""Serves the page of a browser build to this computer and to phones in the same Wi-Fi, until Ctrl+C.

    python3 tools/web_serve.py [<directory>] [<port>]

`python3 -m http.server` does nearly the same, but it looks up its own name first, which can take half a minute.
"""
import http.server
import socket
import socketserver
import sys
from pathlib import Path

PAGE = "open-ysf.html"


class Server(http.server.ThreadingHTTPServer):
    def server_bind(self):
        socketserver.TCPServer.server_bind(self)  # without the lookup of HTTPServer
        self.server_name, self.server_port = self.server_address


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        path, mark, query = self.path.partition("?")
        self.path = ("/" + PAGE if path == "/" else path) + mark + query
        super().do_GET()

    def list_directory(self, path):
        self.send_error(404)

    def log_message(self, *_):
        pass


def address_in_network():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect(("192.0.2.1", 9))  # sends nothing, but the system chooses which address it would send from
            return probe.getsockname()[0]
        except OSError:
            return None


def main():
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "build-web/bin/Release")
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 8000
    if not (directory / PAGE).is_file():
        sys.exit(f"no {PAGE} in {directory}, build it first")
    server = Server(("", port), lambda *args: Handler(*args, directory=directory))
    print(f"on this computer:            http://localhost:{port}/")
    if address := address_in_network():
        print(f"on a phone in the same Wi-Fi: http://{address}:{port}/")
    print("Everybody in this network can open it, and gets your YSFLIGHT files with it, until you press Ctrl+C.", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
