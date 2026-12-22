#!/usr/bin/env python3
"""Model Context Protocol server that starts and controls OpenYSF, over stdio. Python standard library only.

    python3 tools/mcp/server.py [path of open-ysf]

The game is found by that argument, then the environment variable OPENYSF_EXE, then build/bin/Debug/open-ysf.
"""
import base64
import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from openysf_client import CommandError, Game, GameError  # noqa: E402

PROTOCOL_VERSIONS = ("2025-06-18", "2025-03-26", "2024-11-05")

exe = sys.argv[1] if len(sys.argv) > 1 else None
game = None


class ToolError(Exception):
    """what the model should read about a call that didn't work"""


def running():
    if game is None:
        raise ToolError("the game isn't running, call start first")
    return game


def text(value):
    return [{"type": "text", "text": value if isinstance(value, str) else json.dumps(value)}]


def start(assets=None, width=1028, height=680, headless=True):
    global game
    stop()
    game = Game(exe, assets=assets, headless=headless, size=(width, height))
    return text(game.state())


def stop():
    global game
    if game is None:
        return text("the game wasn't running")
    code, game = game.close(), None
    return text(f"the game exited with {code}")


def command(line):
    if "\n" in line or "\r" in line:
        raise ToolError("one command only")
    return text(running().line(line))


def step(count=1, dt=None):
    return text(running().step(count, dt))


def state():
    return text(running().state())


def press_key(name, action="press"):
    running().key(action, name)
    return text("the next step sees it")


def screenshot():
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "screenshot.png"
        running().screenshot(path)
        data = path.read_bytes()
    return [{"type": "image", "data": base64.b64encode(data).decode(), "mimeType": "image/png"}]


def tool(function, description, required=(), **properties):
    schema = {"type": "object", "properties": properties, "required": list(required), "additionalProperties": False}
    return function.__name__, (function, {"name": function.__name__, "description": description, "inputSchema": schema})


TOOLS = dict([
    tool(start, "Start the game, or start it again. Returns its state. Simulated time only advances by the step tool.",
         assets={"type": "string", "description": "Directory of YSFLIGHT files, if not the one the game was built with"},
         width={"type": "integer", "minimum": 1, "maximum": 8192, "description": "of the screenshots, default 1028"},
         height={"type": "integer", "minimum": 1, "maximum": 8192, "description": "of the screenshots, default 680"},
         headless={"type": "boolean", "description": "Hide the window, default true"}),
    tool(stop, "End the game."),
    tool(command, "Send one line of the control protocol. The command `help` lists all of them: load aircraft and sceneries, "
         "move the camera, change the world.",
         ["line"], line={"type": "string", "description": "for example: load-scenery SMALL_MAP"}),
    tool(step, "Run the simulation. Keys and mouse take effect here.",
         count={"type": "integer", "minimum": 1, "maximum": 1000000, "description": "Number of frames, default 1"},
         dt={"type": "number", "minimum": 0.0001, "maximum": 1, "description": "Seconds of each frame, default 1/60"}),
    tool(state, "Everything about the world now: time, aircraft, camera, scenery. SI units, degrees, +y is down."),
    tool(press_key, "Press a key of the keyboard. It is seen by the next step.",
         ["name"], name={"type": "string", "description": "SDL key name: A, F10, Tab, Left, Space"},
         action={"type": "string", "enum": ["press", "down", "up"], "description": "press (default) lasts one frame, down holds the key until up"}),
    tool(screenshot, "Picture of the game as the last step left it."),
])


def check_arguments(schema, arguments):
    """the part of JSON Schema that TOOLS uses"""
    types = {"string": str, "integer": int, "number": (int, float), "boolean": bool}
    for name in schema["required"]:
        if name not in arguments:
            raise ToolError(f"missing argument '{name}'")
    for name, value in arguments.items():
        prop = schema["properties"].get(name)
        if prop is None:
            raise ToolError(f"unknown argument '{name}'")
        if not isinstance(value, types[prop["type"]]) or (isinstance(value, bool) and prop["type"] != "boolean"):
            raise ToolError(f"'{name}' must be of type {prop['type']}")
        if not prop.get("minimum", value) <= value <= prop.get("maximum", value) or value not in prop.get("enum", [value]):
            raise ToolError(f"'{name}' is out of range")


def call_tool(function, schema, arguments):
    try:
        check_arguments(schema, arguments)
        return {"content": function(**arguments), "isError": False}
    except GameError as err:
        stop()  # it is dead or stuck
        return {"content": text(str(err)), "isError": True}
    except (ToolError, CommandError) as err:
        return {"content": text(str(err)), "isError": True}


class RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def handle(method, params):
    if method == "initialize":
        asked = params.get("protocolVersion")
        return {
            "protocolVersion": asked if asked in PROTOCOL_VERSIONS else PROTOCOL_VERSIONS[0],
            "capabilities": {"tools": {}},
            "serverInfo": {"name": "openysf", "version": "0.1.0"},
        }
    if method == "ping":
        return {}
    if method == "tools/list":
        return {"tools": [description for _, description in TOOLS.values()]}
    if method == "tools/call":
        name, arguments = params.get("name"), params.get("arguments") or {}
        if not isinstance(name, str) or name not in TOOLS or not isinstance(arguments, dict):
            raise RpcError(-32602, f"no tool {name!r}")
        function, description = TOOLS[name]
        return call_tool(function, description["inputSchema"], arguments)
    raise RpcError(-32601, f"no method {method!r}")


def respond(message):
    """the response to one message, None for a notification"""
    ok = isinstance(message, dict) and message.get("jsonrpc") == "2.0" and isinstance(message.get("method"), str)
    if not ok or not isinstance(message.get("params", {}), dict):
        if isinstance(message, dict) and "method" not in message and ("result" in message or "error" in message):
            return None  # a response, we never ask for anything
        return {"jsonrpc": "2.0", "id": message.get("id") if isinstance(message, dict) else None,
                "error": {"code": -32600, "message": "invalid request"}}
    if "id" not in message:
        return None  # notifications/initialized, notifications/cancelled
    response = {"jsonrpc": "2.0", "id": message["id"]}
    try:
        response["result"] = handle(message["method"], message.get("params", {}))
    except RpcError as err:
        response["error"] = {"code": err.code, "message": str(err)}
    except Exception as err:  # a bug here must not end the session
        response["error"] = {"code": -32603, "message": f"{type(err).__name__}: {err}"}
    return response


def main():
    # bytes, because the protocol is UTF-8 and lines end by \n on all systems
    for line in sys.stdin.buffer:
        if not line.strip():
            continue
        try:
            message = json.loads(line)
        except ValueError:
            response = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "not JSON"}}
        else:
            if isinstance(message, list) and message:  # a batch, 2025-03-26 has them
                response = [r for r in map(respond, message) if r is not None]
            else:
                response = respond(message)
        if response:
            sys.stdout.buffer.write(json.dumps(response).encode() + b"\n")
            sys.stdout.buffer.flush()


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        stop()
