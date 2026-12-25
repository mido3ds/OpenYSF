"""The game on a page of headless Chrome, driven like the one of tools/openysf_client.py.

    OPENYSF_WEB=build-web/bin/Release/open-ysf.html python3 tests/e2e/test_rendering.py

A page has no stdin and no files. So it asks this server for the files of `assets`, and then again and again for the next command.
"""
import http.server
import json
import os
import queue
import sys
import threading
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]

from openysf_client import Game, GameError  # noqa: E402
from web_run import Browser, Server  # noqa: E402


class WebGame(Game):
    def __init__(self, exe=None, assets=None, headless=True, size=(640, 480), timeout=60, env=None, args=(), realistic="", cut=None, silent=None, inject=None):
        """like those of Game, but without assets it takes the ones that the page was built with. cut: name of a file whose download ends in the middle.
        silent: name of one that stops there, and nobody says that it ended.
        realistic: "1" or "0", only where no OPENYSF_CONFIG_DIR of `env` has the option.
        inject: a script that runs before that of the page. OPENYSF_CONFIG_DIR of `env` is a directory of the page, only /config stays when it's loaded again.
        Not headless: it draws to the page, and plays sound that nobody hears"""
        if args:
            raise ValueError("the page doesn't know these")
        self.timeout = timeout
        self._page = Path(exe or os.environ["OPENYSF_WEB"]).resolve()
        if not self._page.is_file():
            raise GameError(f"no page {self._page}, build it first")
        self._assets = Path(assets).resolve() if assets else None
        self._cut, self._silent, self._inject = cut, silent, inject
        self._has_ended = threading.Event()
        self._commands, self._replies = queue.Queue(), queue.Queue()
        self._log_text = ""
        self._server = Server(self._handler())
        env = {**os.environ, **(env or {})}
        query = {
            "control": 1, **({"size": f"{size[0]}x{size[1]}"} if headless else {"window": 1}),
            "depth": env.get("OPENYSF_DEPTH", ""), "config": env.get("OPENYSF_CONFIG_DIR", ""),
            "realistic": "" if env.get("OPENYSF_CONFIG_DIR") else realistic,
        }
        self._browser = Browser(f"http://127.0.0.1:{self._server.server_port}/{self._page.name}?{urllib.parse.urlencode(query)}", size)
        try:
            self.command("help")
        except BaseException:
            self.close()
            raise

    def _handler(game):
        class Handler(http.server.SimpleHTTPRequestHandler):
            protocol_version = "HTTP/1.1"  # keeps connections, a new one for each request uses up the ports of the computer

            def __init__(self, *args):
                super().__init__(*args, directory=game._page.parent)

            def _send(self, content):
                self.send_response(200)
                self.send_header("Content-Length", str(len(content)))
                self.end_headers()
                self.wfile.write(content)

            def do_GET(self):
                path = urllib.parse.unquote(self.path.partition("?")[0]).lstrip("/")
                if path == "control/next":
                    self._send(json.dumps(game._commands.get()).encode())
                elif path == "control/files":
                    files = sorted(game._assets.rglob("*")) if game._assets else None
                    self._send(json.dumps(files and [str(file.relative_to(game._assets)) for file in files if file.is_file()]).encode())
                elif path.startswith("control/assets/"):
                    self._send((game._assets / path.removeprefix("control/assets/")).read_bytes())
                elif path == game._page.name and game._inject:
                    self._send((game._page.parent / path).read_bytes().replace(b"<head>", b"<head><script>" + game._inject.encode() + b"</script>"))
                elif path in (game._cut, game._silent):
                    content = (game._page.parent / path).read_bytes()
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(content)))
                    self.end_headers()
                    self.wfile.write(content[:len(content) // 2])
                    if path == game._silent:
                        game._has_ended.wait()
                    self.close_connection = True
                else:
                    super().do_GET()

            def do_POST(self):
                content = self.rfile.read(int(self.headers["Content-Length"]))
                if self.path == "/control/reply":
                    game._replies.put(content)
                else:
                    game._log_text += content.decode(errors="replace")
                    if self.path == "/control/error":
                        game._replies.put(None)
                self._send(b"")

            def log_message(self, *_):
                pass

        return Handler

    def log(self):
        return self._log_text

    def _ask(self, command, timeout=None):
        self._commands.put(command)
        try:
            reply = self._replies.get(timeout=timeout or self.timeout)
        except queue.Empty:
            raise GameError(f"no reply to {command} after {timeout or self.timeout} s\n{self.log()[-2000:]}") from None
        if reply is None:
            self._replies.put(None)
            raise GameError(f"the page stopped before it answered {command}\n{self.log()[-4000:]}")
        return reply

    def raw(self, line, timeout=None):
        return json.loads(self._ask({"line": line if isinstance(line, str) else line.decode()}, timeout))

    def script(self, code):
        """the value of an expression of JavaScript on the page"""
        return json.loads(self._ask({"script": code}))

    def reload(self):
        self._commands.put({"script": "location.reload(), new Promise(() => {})"})  # this page doesn't ask for commands anymore
        self.command("help")

    def screenshot(self, path):
        reply = self.command("screenshot", "/screenshot.png")
        Path(path).write_bytes(self._ask({"file": reply["path"]}))
        return {**reply, "path": os.path.abspath(path)}

    def close(self):
        self._has_ended.set()
        self._commands.put({"end": True})
        self._browser.close()
        self._server.shutdown()
        self._server.server_close()
        if missing := [line for line in self._log_text.splitlines() if "PROGRAMS" in line]:
            raise GameError("\n".join(missing))
        return 0
