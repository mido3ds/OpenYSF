"""Runs a program that Emscripten made in a page of headless Chrome, as if it were one of this computer.

    python3 tests/web_run.py build-web/bin/Release/open-ysf-tests-page.js test_weather

What it prints goes to stdout and stderr, and its exit code is that of this script. 77 without Chrome.
It sees the environment variables that begin with OPENYSF_. CHROME is the browser to take.
"""
import functools
import http.server
import json
import os
import shutil
import signal
import socketserver
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

EXIT_SKIPPED = 77  # SKIP_RETURN_CODE in CMakeLists.txt
TIMEOUT = 600  # seconds

BROWSERS = (
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    "google-chrome", "google-chrome-stable", "chromium", "chromium-browser",
)

# {0}: name of the program, {1}: its arguments, {2}: its environment
PAGE = """<!doctype html>
<meta charset="utf-8">
<canvas id="canvas" width="64" height="64"></canvas>
<script>
// one after the other, and also when the program is stuck after it
function tell(kind, text) {{
	const request = new XMLHttpRequest();
	request.open("POST", "/" + kind, false);
	request.send(text);
}}
var Module = {{
	canvas: document.getElementById("canvas"),
	arguments: {1},
	preRun: [() => Object.assign(ENV, {2})],
	print: text => tell("stdout", text),
	printErr: text => tell("stderr", text),
	onExit: code => tell("exit", code),
	onAbort: () => tell("exit", 134),
}};
onerror = (message, file, line, column, error) => {{ tell("stderr", error?.stack ?? message); tell("exit", 1); }};
onunhandledrejection = event => {{ tell("stderr", event.reason?.stack ?? event.reason); tell("exit", 1); }};
</script>
<script src="{0}"></script>
"""


def find_browser():
    wanted = os.environ.get("CHROME")
    return next(filter(None, map(shutil.which, [wanted] if wanted else BROWSERS)), None)


class Browser:
    """headless Chrome at a page, with a profile of its own that is gone afterwards"""

    def __init__(self, url, size=(640, 480)):
        browser = find_browser()
        if browser is None:
            raise FileNotFoundError("no Chrome, set CHROME to where it is")
        self._profile = tempfile.TemporaryDirectory(prefix="openysf_chrome_", ignore_cleanup_errors=True)
        self._process = subprocess.Popen(
            [
                browser, "--headless=new", f"--user-data-dir={self._profile.name}", f"--window-size={size[0]},{size[1]}",
                "--no-first-run", "--no-default-browser-check", "--disable-background-networking", "--disable-component-update",
                "--disable-sync", "--mute-audio", "--use-mock-keychain", "--force-device-scale-factor=1", "--autoplay-policy=no-user-gesture-required",
                "--enable-unsafe-swiftshader",  # draws without a graphics card
                url,
            ],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        )

    def is_running(self):
        return self._process.poll() is None

    def close(self):
        try:
            os.killpg(self._process.pid, signal.SIGKILL)  # with its helpers. It takes 10 s to end by itself, and nothing has to be saved
        except ProcessLookupError:
            pass
        self._process.wait()
        self._profile.cleanup()


class Server(http.server.ThreadingHTTPServer):
    """for this computer only, on any free port"""

    def __init__(self, handler):
        super().__init__(("127.0.0.1", 0), handler)
        threading.Thread(target=self.serve_forever, daemon=True).start()

    def server_bind(self):
        socketserver.TCPServer.server_bind(self)  # that of HTTPServer asks the network for our name, which can take half a minute
        self.server_name, self.server_port = self.server_address

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):  # the browser may go at any time
            super().handle_error(request, client_address)


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # keeps connections, a new one for each request uses up the ports of the computer
    page = b""
    exit_code = None
    is_done = threading.Event()

    def do_GET(self):
        if self.path == "/":
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(self.page)))
            self.end_headers()
            self.wfile.write(self.page)
        else:
            super().do_GET()

    def do_POST(self):
        text = self.rfile.read(int(self.headers["Content-Length"])).decode(errors="replace")
        if self.path == "/exit":
            if Handler.exit_code is None:  # the first one is why, the others only follow
                Handler.exit_code = int(text)
            self.is_done.set()
        else:
            print(text, file=sys.stdout if self.path == "/stdout" else sys.stderr, flush=True)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *_):
        pass


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    program = Path(sys.argv[1]).resolve()
    env = {name: value for name, value in os.environ.items() if name.startswith("OPENYSF_")}
    Handler.page = PAGE.format(program.name, json.dumps(sys.argv[2:]), json.dumps(env)).encode()
    if find_browser() is None:
        print("no Chrome, set CHROME to where it is", file=sys.stderr)
        sys.exit(EXIT_SKIPPED)

    server = Server(functools.partial(Handler, directory=program.parent))
    browser = Browser(f"http://127.0.0.1:{server.server_port}/")
    try:
        for _ in range(TIMEOUT):
            if Handler.is_done.wait(1):
                break
            if not browser.is_running():
                sys.exit("the browser has closed")
        else:
            sys.exit(f"the page didn't finish in {TIMEOUT} s")
    finally:
        browser.close()
        server.shutdown()
    sys.exit(Handler.exit_code)


if __name__ == "__main__":
    main()
