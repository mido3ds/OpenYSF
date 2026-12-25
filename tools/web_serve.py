#!/usr/bin/env python3
"""Serves the page of a browser build to this computer and to phones in the same Wi-Fi or Tailscale network, until Ctrl+C.

    python3 tools/web_serve.py [<directory>] [<port>]

`python3 -m http.server` does nearly the same, but it looks up its own name first, which can take half a minute.
"""
import http.server
import ipaddress
import os
import socket
import socketserver
import sys
from pathlib import Path

PAGE = "open-ysf.html"
PACKED = (("br", ".br"), ("gzip", ".gz"))  # by tools/web_compress.js, the smallest first


class Server(http.server.ThreadingHTTPServer):
    def server_bind(self):
        socketserver.TCPServer.server_bind(self)  # without the lookup of HTTPServer
        self.server_name, self.server_port = self.server_address


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    packed = None  # encoding of the file that is sent, and the size that it has without it

    def do_GET(self):
        path, mark, query = self.path.partition("?")
        self.path = ("/" + PAGE if path == "/" else path) + mark + query
        super().do_GET()

    def translate_path(self, path):
        file = super().translate_path(path)
        accepted = [encoding.strip() for encoding in self.headers.get("Accept-Encoding", "").split(",")]
        for encoding, suffix in PACKED:
            # an older one is of the build before
            if encoding in accepted and os.path.isfile(file) and os.path.isfile(file + suffix) and os.path.getmtime(file + suffix) >= os.path.getmtime(file):
                self.packed = encoding, os.path.getsize(file)
                return file + suffix
        return file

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
    directory = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "build-web/bin/Release")
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 8000
    if not (directory / PAGE).is_file():
        sys.exit(f"no {PAGE} in {directory}, build it first")
    server = Server(("0.0.0.0", port), lambda *args: Handler(*args, directory=directory))
    print(f"on this computer:   http://localhost:{port}/")
    if wifi := address_towards("192.0.2.1"):
        print(f"in the same Wi-Fi:  http://{wifi}:{port}/")
    tailscale = address_towards("100.100.100.100")  # its own name server
    if tailscale and ipaddress.ip_address(tailscale) in ipaddress.ip_network("100.64.0.0/10"):
        print(f"over Tailscale:     http://{tailscale}:{port}/")
    print("Everybody in these networks can open it, and gets your YSFLIGHT files with it, until you press Ctrl+C.", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
