"""tools/mcp/server.py, driven as an MCP client does it."""
import base64
import json
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

import harness


class Mcp(unittest.TestCase):
    def setUp(self):
        self.server = subprocess.Popen(
            [sys.executable, str(harness.ROOT / "tools/mcp/server.py"), harness.EXE],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        )
        watchdog = threading.Timer(90, self.server.kill)  # a server that hangs ends the test, not blocks it
        watchdog.start()
        self.addCleanup(self.server.stdout.close)
        self.addCleanup(self.server.wait)
        self.addCleanup(self.server.stdin.close)
        self.addCleanup(watchdog.cancel)
        self.last_id = 0

    def send(self, message):
        data = message if isinstance(message, bytes) else json.dumps(message).encode()
        self.server.stdin.write(data + b"\n")
        self.server.stdin.flush()

    def receive(self):
        line = self.server.stdout.readline()
        self.assertTrue(line, "the server is gone")
        return json.loads(line)

    def request(self, method, params=None):
        self.last_id += 1
        self.send({"jsonrpc": "2.0", "id": self.last_id, "method": method, **({} if params is None else {"params": params})})
        response = self.receive()
        self.assertEqual((response["jsonrpc"], response["id"]), ("2.0", self.last_id))
        return response

    def call(self, name, /, **arguments):
        """the content of a tool call that works"""
        result = self.request("tools/call", {"name": name, "arguments": arguments})["result"]
        self.assertFalse(result["isError"], result)
        return result["content"][0]

    def call_error(self, name, /, **arguments):
        result = self.request("tools/call", {"name": name, "arguments": arguments})["result"]
        self.assertTrue(result["isError"], result)
        return result["content"][0]["text"]

    def test_handshake(self):
        params = {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}
        result = self.request("initialize", params)["result"]
        self.assertEqual(result["protocolVersion"], "2024-11-05")
        self.assertIn("tools", result["capabilities"])
        self.assertTrue(result["serverInfo"]["name"] and result["serverInfo"]["version"])
        self.assertEqual(self.request("initialize", {**params, "protocolVersion": "1999-01-01"})["result"]["protocolVersion"], "2025-06-18")

        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})  # no response, so the next one is of ping
        self.assertEqual(self.request("ping")["result"], {})

        tools = self.request("tools/list")["result"]["tools"]
        self.assertEqual({tool["name"] for tool in tools}, {"start", "stop", "command", "step", "state", "press_key", "screenshot"})
        for tool in tools:
            self.assertTrue(tool["description"])
            self.assertEqual(tool["inputSchema"]["type"], "object")

    def test_protocol_errors(self):
        self.send(b"{not json")
        self.assertEqual(self.receive()["error"]["code"], -32700)
        for bad in (1, [], {}, {"jsonrpc": "2.0", "id": 5}, {"id": 5, "method": "ping"}, {"jsonrpc": "2.0", "id": 5, "method": "ping", "params": [1]}):
            self.send(bad)
            self.assertEqual(self.receive()["error"]["code"], -32600, bad)
        self.assertEqual(self.request("no/such/method")["error"]["code"], -32601)
        self.assertEqual(self.request("tools/call", {"name": "nope"})["error"]["code"], -32602)
        self.send([{"jsonrpc": "2.0", "id": "a", "method": "ping"}, {"jsonrpc": "2.0", "method": "notifications/initialized"}])
        self.assertEqual(self.receive(), [{"jsonrpc": "2.0", "id": "a", "result": {}}])

    def test_play(self):
        self.assertIn("call start", self.call_error("state"))
        self.assertEqual(self.call("stop")["type"], "text")

        state = json.loads(self.call("start", assets=str(harness.FIXTURES), width=200, height=100)["text"])
        self.assertEqual(state["aircraft"][0]["name"], "TEST_PLANE")
        for line in ("set settings.realistic_flight 0", "load-scenery TEST_FIELD"):  # as the harness does for all other games
            self.call("command", line=line)
        self.assertFalse(json.loads(self.call("state")["text"])["realistic"])

        self.call("press_key", name="F")
        self.call("press_key", name="Q", action="down")
        self.call("step", count=30)
        after = json.loads(self.call("state")["text"])
        self.assertAlmostEqual(after["time"] - state["time"], 0.5)
        self.assertEqual(after["aircraft"][0]["controls"]["flap"]["command"], 1)
        self.assertGreater(after["aircraft"][0]["controls"]["throttle"], 0.3)

        self.assertEqual(json.loads(self.call("command", line="list starts")["text"]), {"names": ["PARKED"]})
        self.assertIn("nonsense", self.call_error("command", line="nonsense"))
        self.assertIn("one command", self.call_error("command", line="state\nstate"))

        image = self.call("screenshot")
        self.assertEqual((image["type"], image["mimeType"]), ("image", "image/png"))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "a.png"
            path.write_bytes(base64.b64decode(image["data"], validate=True))
            width, height, pixels = harness.read_png(path)
        self.assertEqual((width, height), (200, 100))
        self.assertGreater(len(set(pixels)), 10)

        for name, arguments in (("step", {"count": 0}), ("step", {"count": "1"}), ("step", {"count": True}), ("step", {"what": 1}),
                                ("press_key", {}), ("press_key", {"name": "A", "action": "hold"}), ("press_key", {"name": "NoSuchKey"})):
            with self.subTest(name=name, arguments=arguments):
                self.call_error(name, **arguments)

        self.assertIn("exited with 0", self.call("stop")["text"])

    def test_the_game_dies(self):
        self.call("start", assets=str(harness.FIXTURES))
        for _ in range(2):  # the first only asks
            self.call("press_key", name="Escape")
            self.call("step")
        self.assertIn("exited", self.call_error("state"))
        self.assertIn("call start", self.call_error("state"))
        self.assertIn("YSFLIGHT", self.call_error("start", assets="/no/such/directory"))
        self.call("start", assets=str(harness.FIXTURES))

    def test_server_ends_with_its_input(self):
        self.call("start", assets=str(harness.FIXTURES))
        self.server.stdin.close()
        self.assertEqual(self.server.wait(30), 0)


harness.main()
