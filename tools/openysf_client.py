"""Starts open-ysf and drives it by its control protocol. Python standard library only.

    with Game(assets="tests/fixtures") as game:
        game.key("press", "G")
        game.step(60)
        print(game.state()["aircraft"][0]["position"])
        game.screenshot("picture.png")

`python3 tools/openysf_client.py` lists all the commands of the game.
"""
import json
import os
import queue
import subprocess
import tempfile
import threading
from pathlib import Path

DEFAULT_EXE = Path(__file__).resolve().parent.parent / "build/bin/Debug" / ("open-ysf.exe" if os.name == "nt" else "open-ysf")


class GameError(Exception):
    """the game doesn't start, died, or doesn't answer"""


class CommandError(Exception):
    """the game refused a command, and still runs"""


def quote(arg):
    """an argument as the protocol wants it"""
    arg = str(arg)
    if "\n" in arg or "\r" in arg:
        raise ValueError("a command is one line")
    if arg and not any(c.isspace() or c == '"' for c in arg):
        return arg
    return '"' + arg.replace("\\", "\\\\").replace('"', '\\"') + '"'


class Game:
    def __init__(self, exe=None, assets=None, headless=True, size=(640, 480), timeout=60, env=None, args=()):
        """timeout: seconds to wait for each reply, and for the start. args: more of the command line"""
        self.timeout = timeout
        exe = exe or os.environ.get("OPENYSF_EXE") or DEFAULT_EXE
        args = [str(exe), "--control", *map(str, args)]
        if headless:
            args += ["--headless", "--size", f"{size[0]}x{size[1]}"]
        if assets:
            args += ["--assets", str(assets)]

        # a file and not a pipe: nobody has to read it to keep the game running
        self._log = tempfile.TemporaryFile()
        try:
            self.process = subprocess.Popen(
                args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self._log, env={**os.environ, **(env or {})},
            )
        except OSError as err:
            self._log.close()
            raise GameError(f"can't run {exe}: {err}") from err

        self._replies = queue.Queue()
        self._reader = threading.Thread(target=self._read_replies, daemon=True)
        self._reader.start()
        try:
            self.command("help")  # answers when everything is loaded
        except BaseException:
            self.close()
            raise

    def _read_replies(self):
        for line in self.process.stdout:
            self._replies.put(line)
        self._replies.put(None)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def log(self):
        """what the game printed to stderr so far"""
        self._log.seek(0)  # reading to the end leaves it where the game goes on writing
        return self._log.read().decode(errors="replace")

    def raw(self, line, timeout=None):
        """send one line as it is, return the reply even if it is an error"""
        data = line if isinstance(line, bytes) else line.encode()
        try:
            self.process.stdin.write(data + b"\n")
            self.process.stdin.flush()
        except (OSError, ValueError):
            pass  # it is gone, the end of the replies says so
        try:
            reply = self._replies.get(timeout=timeout or self.timeout)
        except queue.Empty:
            self.process.kill()  # the next reply would be for this command
            raise GameError(f"no reply to {line!r} after {timeout or self.timeout} s\n{self.log()[-2000:]}") from None
        if reply is None:
            self._replies.put(None)
            code = self.process.wait()
            raise GameError(f"the game exited with {code} before it answered {line!r}\n{self.log()[-4000:]}")
        try:
            return json.loads(reply)
        except ValueError:
            raise GameError(f"the reply to {line!r} isn't JSON: {reply!r}") from None

    def line(self, line, timeout=None):
        """send one line as it is, return the reply without "ok" """
        reply = self.raw(line, timeout)
        if not reply.pop("ok"):
            raise CommandError(f"{line}: {reply['error']}")
        return reply

    def command(self, *args, timeout=None):
        """command("load-scenery", "SMALL_MAP")"""
        return self.line(" ".join(quote(arg) for arg in args), timeout)

    def state(self):
        return self.command("state")

    def step(self, count=1, dt=None):
        """run count frames of dt seconds, 1/60 if not given"""
        return self.command("step", count, *([] if dt is None else [dt]))

    def key(self, action, name):
        """action: down, up or press"""
        self.command("key", action, name)

    def set(self, path, *values):
        self.command("set", path, *(int(v) if isinstance(v, bool) else v for v in values))

    def menu(self, *args):
        """menu(), menu("open", "options"), menu("press", "Fly"), menu("set", "Volume", 50): the screen and its widgets"""
        return self.command("menu", *args)

    def names(self, kind):
        """kind: aircraft, scenery, starts or ground"""
        return self.command("list", kind)["names"]

    def screenshot(self, path):
        return self.command("screenshot", os.path.abspath(path))

    def close(self):
        """end the game, and return its exit code"""
        for last in (lambda: self.process.stdin.write(b"quit\n"), self.process.stdin.close):
            try:
                last()
            except (OSError, ValueError):
                pass  # it is gone already
        try:
            self.process.wait(10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
        self._reader.join()
        self.process.stdout.close()
        self._log.close()
        return self.process.returncode


if __name__ == "__main__":
    with Game() as game:
        reply = game.command("help")
    for command in reply["commands"]:
        print(f"{command['name']} {command['args']}\n    {command['help']}")
    print("\nset")
    for prop in reply["set"]:
        print(f"    {prop['path'].replace('aircraft.', 'aircraft.<index>.')}: {prop['values']} from {prop['min']} to {prop['max']}")
