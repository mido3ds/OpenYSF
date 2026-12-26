"""The game on a page, as it is in a browser build."""
import gzip
import json
import os
import re
import shutil
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path

import harness
import web_serve


@unittest.skipUnless(os.environ.get("OPENYSF_WEB"), "OPENYSF_WEB isn't set, it's for a build with Emscripten")
class TestWeb(unittest.TestCase):
    def fly(self, game, name=None):
        with game:
            index = game.command("spawn", name or game.names("aircraft")[0])["index"]
            game.set(f"aircraft.{index}.throttle", 1)
            game.step(60)
            return game.state()

    def assert_same(self, on_page, on_desktop):
        self.assertEqual(on_page["realistic"], on_desktop["realistic"])
        self.assertEqual(len(on_page["aircraft"]), len(on_desktop["aircraft"]))
        for here, there in zip(on_page["aircraft"], on_desktop["aircraft"]):
            self.assertEqual(here["name"], there["name"])
            for a, b in zip(here["position"], there["position"]):
                self.assertAlmostEqual(a, b, delta=0.01)
            self.assertAlmostEqual(here["fuel"], there["fuel"], delta=0.1)

    @unittest.skipUnless(os.path.exists(harness.EXE), "no game of the desktop to compare with")
    def test_flies_as_on_the_desktop(self):
        for realistic in ("0", "1"):
            with self.subTest(realistic=realistic):
                self.assert_same(self.fly(harness.fixture_game(realistic=realistic)),
                    self.fly(harness.Game(assets=harness.FIXTURES, size=(320, 240), args=["--realistic", realistic])))

    @unittest.skipUnless(os.path.exists(harness.EXE), "no game of the desktop to compare with")
    def test_has_the_files_of_realistic_flight(self):
        fuel = []
        for realistic in ("0", "1"):  # the page has the original files in it
            on_page = self.fly(harness.fixture_game(assets=None, realistic=realistic), "F-16C_FIGHTINGFALCON")
            self.assert_same(on_page, self.fly(harness.original_game(args=["--realistic", realistic]), "F-16C_FIGHTINGFALCON"))
            fuel.append(on_page["aircraft"][-1]["fuel"])
        self.assertGreater(fuel[1], 1.2 * fuel[0])  # 7162 lb and not 2.5 t

    def test_resolution(self):
        with harness.fixture_game(size=(320, 240)) as game, tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "picture.png"
            means = []
            for resolution, size in ((1, (320, 240)), (0.5, (160, 120))):
                game.set("settings.resolution", resolution)
                game.screenshot(path)
                width, height, pixels = harness.read_png(path)
                self.assertEqual((width, height), size)
                means.append([sum(channel) / len(pixels) for channel in zip(*pixels)])
            for whole, half in zip(*means):
                self.assertAlmostEqual(whole, half, delta=3)

    def test_compiles_all_shaders_before_it_begins(self):
        # it takes seconds at the first visit, and Safari takes the graphics away from a page that keeps it waiting for so long
        with harness.fixture_game() as game, tempfile.TemporaryDirectory() as directory:
            game.script("""(() => {
                const gl = GL.currentContext.GLctx, link = gl.linkProgram.bind(gl);
                globalThis.links = 0;
                gl.linkProgram = program => { links++; link(program); };
            })()""")
            game.command("spawn", "TEST_PLANE")
            game.set("environment.clouds", 0.5, 600, 900)
            game.step()
            game.screenshot(Path(directory) / "picture.png")
            self.assertLessEqual(game.script("links"), 1, "but the one of ImGui")

    def test_never_waits_for_the_graphics_in_a_flight(self):
        # each question to WebGL stops the page until the graphics have done all that they were told before, and the sound stops with it
        with harness.fixture_game(headless=False) as game:
            game.command("spawn", "TEST_PLANE")
            game.step(5)
            game.script("""(() => {
                const gl = GL.currentContext.GLctx;
                globalThis.questions = [];
                for (const name of ["getParameter", "getError", "readPixels", "checkFramebufferStatus", "finish"]) {
                    const ask = gl[name].bind(gl);
                    gl[name] = (...args) => { questions.push(`${name} ${args[0]}`); return ask(...args); };
                }
            })()""")
            game.step(10)
            self.assertEqual(game.script("questions"), [])

    def test_flat_values_come_from_the_first_vertex(self):
        with harness.fixture_game() as game:  # Direct3D and Metal have no other way, and are slow when they have to pretend
            self.assertTrue(game.script("""(() => {
                const gl = GL.currentContext.GLctx, extension = gl.getExtension("WEBGL_provoking_vertex");
                return gl.getParameter(extension.PROVOKING_VERTEX_WEBGL) === extension.FIRST_VERTEX_CONVENTION_WEBGL;
            })()"""))

    def test_sound(self):
        with harness.fixture_game(headless=False) as game:
            game.command("spawn", "TEST_PLANE")
            game.step(5)
            self.assertGreater(game.script("Module.sound().voices.size"), 0, "the engine")
            game.script("(() => { globalThis.heard = new AnalyserNode(Module.sound().context); Module.sound().volume.connect(heard); return 0; })()")
            loudness = "(() => { const all = new Float32Array(2048); heard.getFloatTimeDomainData(all); return Math.hypot(...all) / Math.sqrt(2048); })()"
            time.sleep(0.5)
            loud = game.script(loudness)
            self.assertGreater(loud, 0.01)
            self.assertLess(loud, 0.5)

            # it comes at once, and goes on while the page does something else
            game.menu("open", "pause")
            game.step()
            time.sleep(0.5)
            self.assertLess(game.script(loudness), 0.001, "nothing is heard in a pause")
            game.menu("press", "Resume")
            millis = game.script(f"""(async () => {{
                Module.ccall("web_command", "string", ["string"], ["step 2"]);
                const begin = performance.now();
                while ({loudness} < 0.001 && performance.now() - begin < 1000) {{
                    await new Promise(done => setTimeout(done, 1));
                }}
                return performance.now() - begin;
            }})()""")
            self.assertLess(millis, 80, "one hears that it comes too late")
            game.script("(() => { for (const end = performance.now() + 500; performance.now() < end;); return 0; })()")
            self.assertGreater(game.script(loudness), loud / 3)

            # and ends with what makes it
            game.menu("open", "pause")
            game.menu("press", "End flight")
            game.menu("press", "Main menu")
            game.step(3)
            self.assertEqual(game.script("Module.sound().voices.size"), 0)

    def test_goes_on_when_the_browser_refuses_something(self):
        with harness.fixture_game() as game:  # as it does with the mouse
            game.script("void Promise.reject(new Error('refused'))")
            game.step()
            self.assertTrue(game.script("document.getElementById('start').hidden"))

    def test_says_that_a_texture_is_too_big(self):
        # WebGL itself makes none then and says nothing, and all mountains of a field were missing
        small = """{ const gl = WebGL2RenderingContext.prototype, get = gl.getParameter;
            gl.getParameter = function (name) { return name === this.MAX_TEXTURE_SIZE ? 1000 : get.call(this, name); }; }"""
        with harness.fixture_game(inject=small, timeout=15) as game, self.assertRaises(harness.GameError) as caught:
            game.screenshot(os.devnull)
        self.assertRegex(str(caught.exception), r"has stopped(.|\n)*can't make a picture of \d+x\d+ pixels, 1000 is the most")

    def test_says_which_file_did_not_arrive(self):
        with self.assertRaises(harness.GameError) as caught:
            harness.fixture_game(cut="open-ysf.wasm")
        self.assertIn("couldn't load open-ysf.wasm", str(caught.exception))

    def test_says_that_the_server_is_silent(self):
        # a computer that sleeps doesn't close its connections
        hurry = "{ const wait = setTimeout; setTimeout = (does, time, ...rest) => wait(does, time / 20, ...rest); }"
        with self.assertRaises(harness.GameError) as caught:
            harness.fixture_game(silent="open-ysf.wasm", inject=hurry, timeout=15)
        self.assertIn("couldn't load open-ysf.wasm: the server doesn't answer", str(caught.exception))
        self.assertIn("Load again", str(caught.exception))

    def test_says_that_its_own_script_did_not_arrive(self):
        tell = """addEventListener("load", () => setTimeout(() => {
            fetch("control/error", { method: "POST", body: document.querySelector("#start").innerText });
        }, 300));"""
        with self.assertRaises(harness.GameError) as caught:
            harness.fixture_game(cut="touch.js", inject=tell, timeout=15)
        self.assertIn("couldn't load", str(caught.exception))
        self.assertIn("Load again", str(caught.exception))

    def test_server_lets_nobody_keep_old_files(self):
        # else an old script meets a new game after a build
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "page.js").write_text("1")
            server = web_serve.Server(("127.0.0.1", 0), lambda *args: web_serve.Handler(*args, directory=directory))
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            url = f"http://127.0.0.1:{server.server_port}/page.js"
            with urllib.request.urlopen(url) as reply:
                self.assertEqual(reply.headers["Cache-Control"], "no-cache")
                since = reply.headers["Last-Modified"]
            with self.assertRaises(urllib.error.HTTPError) as caught:
                urllib.request.urlopen(urllib.request.Request(url, headers={"If-Modified-Since": since}))
            caught.exception.close()
            self.assertEqual(caught.exception.code, 304, "nobody loads the same file twice")
            # another build at the same address may be older than what the browser has
            Path(directory, "page.js").write_text("0")
            os.utime(Path(directory, "page.js"), (1e9, 1e9))
            with urllib.request.urlopen(urllib.request.Request(url, headers={"If-Modified-Since": since})) as reply:
                self.assertEqual(reply.read(), b"0")

    def test_server_sends_the_smallest_file(self):
        with tempfile.TemporaryDirectory() as directory:
            page, brotli, packed = (Path(directory, name) for name in ("page.js", "page.js.br", "page.js.gz"))
            page.write_bytes(b"1" * 100)
            brotli.write_bytes(b"brotli")  # the server doesn't look into it
            packed.write_bytes(gzip.compress(page.read_bytes()))
            server = web_serve.Server(("127.0.0.1", 0), lambda *args: web_serve.Handler(*args, directory=directory))
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
            threading.Thread(target=server.serve_forever, daemon=True).start()

            def get(accepted):
                request = urllib.request.Request(f"http://127.0.0.1:{server.server_port}/page.js", headers={"Accept-Encoding": accepted})
                with urllib.request.urlopen(request) as reply:
                    self.assertIn("javascript", reply.headers["Content-Type"])  # else no browser runs it
                    self.assertEqual(reply.headers["Vary"], "Accept-Encoding")
                    return reply.headers["Content-Encoding"], reply.headers["X-Uncompressed-Length"], reply.read()

            self.assertEqual(get("gzip, deflate, br, zstd"), ("br", "100", brotli.read_bytes()))
            self.assertEqual(get("gzip, deflate"), ("gzip", "100", packed.read_bytes()))  # over http
            self.assertEqual(get("identity"), (None, None, page.read_bytes()))
            os.utime(brotli, (0, 0))
            self.assertEqual(get("gzip, br")[0], "gzip", "a file of the build before")

    def test_progress_of_a_packed_download(self):
        self.assertTrue(Path(os.environ["OPENYSF_WEB"]).with_name("open-ysf.wasm.br").is_file())
        watch = """addEventListener("DOMContentLoaded", () => {
            const message = document.getElementById("message");
            globalThis.messages = [];
            new MutationObserver(() => messages.push(message.textContent)).observe(message, { childList: true });
        });"""
        with harness.fixture_game(inject=watch) as game:
            encoding = game.script("fetch('open-ysf.wasm').then(reply => reply.headers.get('Content-Encoding'))")
            shown = [int(percent) for percent in re.findall(r"Loading (\d+) %", " ".join(game.script("messages")))]
        self.assertEqual(encoding, "br")
        self.assertEqual(max(shown), 100)


SAVES = {"OPENYSF_CONFIG_DIR": "/config/openysf"}
HIDE = """((is_hidden) => {
	Object.defineProperty(document, "hidden", { value: is_hidden, configurable: true });
	document.dispatchEvent(new Event("visibilitychange"));
})"""


def widgets(game):
    return {widget["label"]: widget["value"] for widget in game.command("menu")["widgets"]}


@unittest.skipUnless(os.environ.get("OPENYSF_WEB"), "OPENYSF_WEB isn't set, it's for a build with Emscripten")
class TestPage(unittest.TestCase):
    """what is different for a game that lives in a page"""

    def wait(self, game, steps=2):
        game.step(steps)
        game.script("new Promise(done => setTimeout(done, 400, 0))")

    def options(self, game, tab):
        game.command("menu", "open", "options")
        game.step(2)
        game.command("menu", "press", tab)
        game.step(2)
        return widgets(game)

    def test_settings_stay(self):
        with harness.fixture_game(env=SAVES) as game:
            self.assertNotEqual(self.options(game, "Sound")["Volume"], "30")
            game.command("menu", "set", "Volume", "30")
            game.step(2)
            game.command("menu", "press", "Back")
            self.wait(game)
            game.reload()
            self.assertEqual(self.options(game, "Sound")["Volume"], "30")

            # and those that change without that screen, as soon as somebody looks at another page
            game.set("settings.detail", 0)
            game.script(f"{HIDE}(true), 0")
            self.wait(game)
            game.reload()
            self.assertEqual(self.options(game, "Graphics")["Detail"], "Low")

    def test_replay_to_a_friend(self):
        # the browser's own windows for files are the only thing that isn't real here
        with harness.fixture_game(env=SAVES) as game:
            def upload(name, content):
                game.script("""((name, content) => {
                    HTMLInputElement.prototype.click = function() {
                        const all = new DataTransfer();
                        all.items.add(new File([content ? new Uint8Array(content) : given.content], name));
                        this.files = all.files;
                        this.dispatchEvent(new Event("change"));
                    };
                })(%s, %s), 0""" % (json.dumps(name), json.dumps(content)))
                game.command("menu", "press", "Upload")
                self.wait(game)

            game.script("""(() => {
                HTMLAnchorElement.prototype.click = async function() {
                    globalThis.given = { name: this.download, content: new Uint8Array(await (await fetch(this.href)).arrayBuffer()) };
                };
            })(), 0""")
            game.command("spawn", "TEST_PLANE")
            game.step(60)
            game.command("menu", "open", "result")
            game.step(2)
            for command in (["press", "Save replay"], ["set", "Name", "loop"], ["press", "Save"]):
                game.command("menu", *command)
                game.step(2)
            game.command("menu", "open", "open")
            game.step(2)
            game.command("menu", "set", "Flight", "My flights/loop.replay")
            game.step(2)
            game.command("menu", "press", "Download")
            self.wait(game)
            self.assertEqual(game.script("[given.name, String.fromCharCode(...given.content.slice(0, 4)), given.content.length > 1000]"), ["loop.replay", "OYSR", True])

            upload("loop.replay", None)
            self.assertEqual(widgets(game)["Flight"], "My flights/loop 2.replay")  # and the first one is still there
            upload("../bad<name>.REPLAY", None)
            uploaded = widgets(game)["Flight"]
            self.assertRegex(uploaded, r"^My flights/[^/<>]*bad_name_\.REPLAY$")
            upload("notes.txt", [1, 2, 3])
            self.assertIn("Only .yfs and .replay", game.command("menu")["error"])

            game.reload()
            game.command("menu", "open", "open")
            game.step(2)
            game.command("menu", "set", "Flight", uploaded)
            game.step(2)
            game.command("menu", "press", "Open")
            game.step(3)
            self.assertTrue(game.state()["replay"]["is_on"])

    def test_full_screen_stays_wanted(self):
        with harness.fixture_game(env=SAVES, headless=False) as game:
            game.script("""(() => {
                const become = element => {
                    Object.defineProperty(document, "fullscreenElement", { value: element, configurable: true });
                    document.dispatchEvent(new Event("fullscreenchange"));
                };
                document.documentElement.requestFullscreen = async () => become(document.documentElement);
                document.exitFullscreen = async () => become(null);
            })(), 0""")
            self.options(game, "Screen")
            game.command("menu", "set", "Full screen", "true")
            self.wait(game)
            game.script("document.exitFullscreen(), 0")  # as phones do when one leaves the page, nobody has chosen that
            self.wait(game)
            self.assertEqual(widgets(game)["Full screen"], "false")
            game.command("menu", "press", "Back")
            self.wait(game)
            game.reload()
            self.assertEqual(self.options(game, "Screen")["Full screen"], "true")

    def test_no_database(self):
        # private windows, and users who don't want it
        with harness.fixture_game(env=SAVES, inject="IDBFactory.prototype.open = () => { throw new Error('not here'); };") as game:
            game.command("spawn", "TEST_PLANE")
            game.step(5)
            self.options(game, "Sound")
            game.command("menu", "set", "Volume", "30")
            game.command("menu", "press", "Back")
            self.wait(game)
            self.assertEqual(self.options(game, "Sound")["Volume"], "30")
            self.assertIn("Nothing is saved", game.log())
            self.assertIn("Nothing is saved", " ".join(game.state()["instruments"]["messages"]))

    def test_full_disk(self):
        full = "IDBObjectStore.prototype.put = () => { throw new DOMException('no room', 'QuotaExceededError'); };"
        with harness.fixture_game(env=SAVES, inject=full) as game:
            self.options(game, "Sound")
            game.command("menu", "set", "Volume", "30")
            game.step(2)
            game.command("menu", "press", "Back")
            self.wait(game)
            self.assertIn("no room", game.log())
            self.assertIn("no room", game.command("menu")["error"])

            self.options(game, "Sound")
            game.command("menu", "set", "Volume", "40")
            game.step(2)
            game.command("menu", "press", "Back")
            self.wait(game)
            self.assertEqual(game.log().count("Nothing is saved"), 1, "who has read it knows it")

    def test_two_pages(self):
        with harness.fixture_game(env=SAVES) as game:
            def save(volume):
                self.options(game, "Sound")
                game.command("menu", "set", "Volume", volume)
                game.step(2)
                game.command("menu", "press", "Back")
                self.wait(game)
            save("30")
            game.script("""new Promise((done, fail) => IDBFS.getDB("/config", (error, db) => {
                const writes = db.transaction(["FILE_DATA"], "readwrite");
                writes.objectStore("FILE_DATA").put({ timestamp: new Date(), mode: 0o100666, contents: new Uint8Array([1]) }, "/config/openysf/other.yfs");
                writes.oncomplete = () => done(0);
                writes.onerror = fail;
            }))""")  # a flight that another page has saved
            save("40")
            game.reload()
            self.assertEqual(sorted(game.script("FS.readdir('/config/openysf')")), [".", "..", "other.yfs", "settings.cfg"])
            self.assertEqual(self.options(game, "Sound")["Volume"], "40")

            game.script("FS.unlink('/config/openysf/other.yfs'), 0")  # it knows that one now, and may delete it
            self.wait(game)
            game.reload()
            self.assertNotIn("other.yfs", game.script("FS.readdir('/config/openysf')"))

    def test_escape(self):
        # the browser takes the first one to give the mouse back, and the game never sees it
        with harness.fixture_game(headless=False) as game:
            game.command("spawn", "TEST_PLANE")
            game.command("menu", "open", "pause")
            game.step(2)
            game.command("menu", "press", "Resume")
            game.step(2)
            self.assertEqual(game.command("menu")["screen"], "none")
            game.script("document.dispatchEvent(new Event('pointerlockchange')), 0")
            game.step(2)
            self.assertEqual(game.command("menu")["screen"], "pause")

    def test_hidden(self):
        with harness.fixture_game(headless=False) as game:
            game.command("spawn", "TEST_PLANE")
            game.step(2)
            sound = "Module.sound().context.state"
            self.assertEqual(game.script(sound), "running")
            game.script(f"{HIDE}(true), 0")
            self.wait(game)
            self.assertEqual(game.command("menu")["screen"], "pause")
            self.assertEqual(game.script(sound), "suspended")
            game.script(f"{HIDE}(false), 0")
            self.wait(game)
            self.assertEqual(game.command("menu")["screen"], "pause", "the user says when it goes on")
            self.assertEqual(game.script(sound), "running")

    def test_lost_context(self):
        # phones take the graphics from pages that nobody looks at
        game = harness.fixture_game()
        self.addCleanup(game.close)
        with self.assertRaises(harness.GameError):
            game.script("GL.currentContext.GLctx.getExtension('WEBGL_lose_context').loseContext(), 0")
            game.script("new Promise(done => setTimeout(done, 1000, 0))")
            game.command("help")
        self.assertIn("graphics", game.log())
        self.assertIn("Load again", game.log())

    def test_silent_after_the_end(self):
        # the engine would go on for ever, because nobody tells the mixer to stop
        game = harness.fixture_game(headless=False)
        self.addCleanup(game.close)
        game.command("spawn", "TEST_PLANE")
        game.step(2)
        game.script(f"""(() => {{
            const hide = {HIDE};
            document.exitPointerLock = () => fetch("control/log", {{ method: "POST", body: "the mouse is free" }});
            setTimeout(() => {{ hide(true); GL.currentContext.GLctx.getExtension("WEBGL_lose_context").loseContext(); }}, 200);
            setTimeout(() => {{ hide(false); dispatchEvent(new Event("pointerup")); }}, 500);
            setTimeout(() => fetch("control/log", {{ method: "POST", body: "sound: " + Module.sound().context.state }}), 1000);
        }})(), 0""")
        end = time.monotonic() + 10
        while "sound: " not in game.log() and time.monotonic() < end:
            time.sleep(0.1)
        self.assertIn("sound: closed", game.log())
        self.assertIn("the mouse is free", game.log())

    def test_menus(self):
        not_here = {"Players", "Exit", "Remember the window", "Limit the frame rate", "Frames in a second"}
        with harness.fixture_game() as game:
            seen = set()
            game.command("spawn", "TEST_PLANE")
            for screen in ("pause", "main"):  # which ends the flight
                game.command("menu", "open", screen)
                game.step(2)
                seen |= set(widgets(game))
            for tab in ("Screen", "Graphics"):
                seen |= set(self.options(game, tab))
            self.assertTrue({"Fly now", "Network play", "Resume", "Full screen", "Resolution"} <= seen)
            self.assertFalse(not_here & seen)


# Fingers, as the browser tells the page about them. A real one is needed to capture a pointer and to ask for full screen.
FINGER = """
Element.prototype.setPointerCapture = () => {};
globalThis.finger = (kind, at, x = 0.5, y = 0.5, id = 1) => {
	const target = typeof at === "string" ? document.querySelector(at) : at;
	const box = target.getBoundingClientRect();
	target.dispatchEvent(new PointerEvent("pointer" + kind, {
		pointerId: id, pointerType: "touch", bubbles: true, cancelable: true, clientX: box.x + x * box.width, clientY: box.y + y * box.height,
	}));
};
globalThis.tap = at => { finger("down", at); finger("up", at); };
globalThis.is_seen = at => (typeof at === "string" ? document.querySelector(at) : at).checkVisibility();
0
"""


@unittest.skipUnless(os.environ.get("OPENYSF_WEB"), "OPENYSF_WEB isn't set, it's for a build with Emscripten")
class TestTouch(unittest.TestCase):
    def begin(self, aircraft="TEST_FIGHTER", size=(852, 393)):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        assets = Path(directory.name) / "assets"
        shutil.copytree(harness.FIXTURES, assets)
        with open(assets / "aircraft/aircraft.lst", "a") as lst:
            lst.write("weapons/fighter.dat aircraft/plane.dnm aircraft/tetra.srf aircraft/tetra.srf\n")
        self.game = harness.fixture_game(assets=assets, headless=False, size=size)
        self.addCleanup(self.game.close)
        self.index = self.game.command("spawn", aircraft)["index"]
        self.game.command("player", self.index)
        self.game.step()
        self.game.set(f"aircraft.{self.index}.position", 0, -2000, 0)
        self.game.set(f"aircraft.{self.index}.velocity", 0, 0, 200)
        self.game.step()
        self.game.script(f"(0, eval)({FINGER!r})")
        self.game.script("finger('down', '#canvas'), finger('up', '#canvas'), 0")
        self.wait()

    def wait(self, steps=2):
        """until the page has seen what the game does, and the game what the page wants"""
        self.game.step(steps)
        self.game.script("new Promise(done => setTimeout(done, 250, 0))")

    def plane(self):
        return self.game.state()["aircraft"][self.index]

    def controls(self):
        return self.plane()["controls"]

    def do(self, code):
        self.game.script(f"{code}, 0")
        self.game.step(3)

    def test_nobody_sees_them_without_a_finger(self):
        with harness.fixture_game(headless=False, size=(852, 393)) as game:
            game.command("spawn", "TEST_PLANE")
            game.step(5)
            game.script("new Promise(done => setTimeout(done, 250, 0))")
            self.assertFalse(game.script("document.querySelector('#touch').checkVisibility()"))

    def test_stick(self):
        self.begin()
        self.assertTrue(self.game.script("is_seen('#stick')"))
        self.do("finger('down', '#stick', 0.75, 0.5)")
        self.assertGreater(self.controls()["aileron"], 0.3)
        self.assertAlmostEqual(self.controls()["elevator"], 0, delta=0.05)
        self.do("finger('move', '#stick', 0.5, 5)")  # the finger may leave it
        self.assertAlmostEqual(self.controls()["aileron"], 0, delta=0.05)
        back = self.controls()["elevator"]
        self.do("finger('up', '#stick')")
        self.assertAlmostEqual(self.controls()["elevator"], 0, delta=0.05)
        self.game.key("down", "Up")
        self.game.step(30)
        self.assertLess(self.controls()["elevator"] * back, 0, "back lifts the nose, Up lowers it")

    def test_throttle(self):
        self.begin("TEST_PLANE")  # it has an afterburner
        self.do("finger('down', '#throttle', 0.5, 0.99)")
        self.assertAlmostEqual(self.controls()["throttle"], 0, delta=0.05)
        self.do("finger('move', '#throttle', 0.5, 0.5), finger('up', '#throttle', 0.5, 0.5)")
        half = self.controls()["throttle"]
        self.assertTrue(0.4 < half < 0.7, half)
        self.wait(30)
        self.assertEqual(self.controls()["throttle"], half)  # it stays there
        self.assertFalse(self.controls()["afterburner"])
        self.do("finger('down', '#throttle', 0.5, 0.01), finger('up', '#throttle', 0.5, 0.01)")
        self.assertEqual((self.controls()["throttle"], self.controls()["afterburner"]), (1, True))
        self.do("finger('down', '#throttle', 0.5, 0.02), finger('up', '#throttle', 0.5, 0.02)")
        self.assertTrue(self.controls()["afterburner"], "it's no toggle")
        self.do("finger('down', '#throttle', 0.5, 0.3)")
        self.assertFalse(self.controls()["afterburner"])

    def test_buttons(self):
        self.begin()
        rounds = lambda: self.plane()["weapons"]["counts"]["GUN"]
        before = rounds()
        self.do("finger('down', '[data-function=FIREWEAPON]')")
        self.game.step(30)
        self.assertLess(rounds(), before)
        self.do("finger('up', '[data-function=FIREWEAPON]')")
        before = rounds()
        self.game.step(30)
        self.assertEqual(rounds(), before)

        gear = self.controls()["gear"]["command"]
        self.do("tap('[data-function=LANDINGGEAR]')")
        self.assertNotEqual(self.controls()["gear"]["command"], gear)
        self.do("finger('down', '#rudder', 0.9, 0.5)")
        self.assertGreater(abs(self.controls()["rudder"]), 0.3)
        self.do("finger('up', '#rudder')")
        self.assertAlmostEqual(self.controls()["rudder"], 0, delta=0.05)

    def test_vibration(self):
        self.begin()
        self.game.script("globalThis.pulses = [], navigator.vibrate = millis => pulses.push(millis), 0")

        def pulses(steps=5):
            self.game.script("pulses.length = 0, new Promise(done => setTimeout(done, 150, 0))")  # so that the last one is over
            self.game.step(steps)
            return self.game.script("pulses")

        self.assertEqual(pulses(), [])
        self.do("finger('down', '[data-function=FIREWEAPON]')")
        gun = pulses()
        self.assertTrue(gun and max(gun) < 60, gun)
        self.do("finger('up', '[data-function=FIREWEAPON]')")
        self.wait(30)
        self.assertEqual(pulses(), [])
        self.game.command("damage", self.index, 1)
        hit = pulses()
        self.assertGreater(min(hit), max(gun))
        self.assertLessEqual(max(hit), 100, "it's over soon when nobody calls anymore")

        self.game.command("damage", self.index, 1)
        self.game.set("settings.vibration", 0)
        self.assertEqual(pulses(), [])
        self.game.set("settings.vibration", 1)
        self.game.command("damage", self.index, 1)
        self.game.menu("open", "pause")
        self.assertEqual(pulses(), [])
        self.game.menu("press", "Resume")

        self.wait()
        self.game.script("document.querySelector('#canvas').dispatchEvent(new PointerEvent('pointerdown', { pointerType: 'mouse', bubbles: true })), 0")
        self.game.command("damage", self.index, 1)
        self.assertEqual(pulses(), [], "nobody holds a computer with a mouse")

    def test_views(self):
        self.begin()
        seen = []
        for _ in range(4):
            self.do("tap('#view')")
            self.wait()
            seen.append(self.game.state()["camera"]["mode"])
        self.assertEqual(seen[0], seen[3])
        self.assertEqual(sorted(seen[:3]), ["chase", "cockpit", "orbit"])

        while self.game.state()["camera"]["mode"] != "orbit":
            self.do("tap('#view')")
            self.wait()
        angles = lambda: [self.game.state()["camera"][name] for name in ("yaw", "pitch")]
        before = angles()
        self.do("finger('down', '#canvas'), finger('move', '#canvas', 0.7)")
        self.game.step(30)
        self.assertNotEqual(angles(), before)
        self.do("finger('up', '#canvas')")
        before = angles()
        self.game.step(30)
        self.assertEqual(angles(), before)

        self.do("tap('#view')")
        self.wait()
        self.assertEqual(self.game.state()["camera"]["mode"], "cockpit")
        looks_to = lambda: [b - a for a, b in zip(*(self.game.state()["camera"][name] for name in ("position", "target")))]
        ahead = looks_to()
        self.do("finger('down', '#canvas'), finger('move', '#canvas', 0.6)")
        right = looks_to()
        self.assertGreater(right[0], ahead[0] + 0.3)
        self.assertGreater(right[2], 0.1, "a part of the way turns the head by a part of 90 degrees")
        self.do("finger('up', '#canvas')")
        self.assertAlmostEqual(looks_to()[0], ahead[0], delta=0.05)

    def test_menus_with_numbers(self):
        self.begin()
        self.assertFalse(self.game.script("is_seen('#more')"))
        self.do("tap('#more_button')")
        self.wait()
        self.assertTrue(self.game.script("is_seen('#more')"))
        self.assertTrue(self.game.script("is_seen('#stick')"), "the aircraft goes on flying")
        self.do("tap('[data-function=OPENAUTOPILOTMENU]')")
        self.wait()
        rows = self.game.state()["menu"]["rows"]
        self.assertTrue(rows)
        numbers = "[...document.querySelectorAll('#numbers button')].filter(is_seen).map(button => button.textContent.trim())"
        self.assertEqual(self.game.script(numbers), [row[0] for row in rows])
        self.do(f"tap([...document.querySelectorAll('#numbers button')].find(button => button.textContent.trim() === '{rows[0][0]}'))")
        self.wait()
        self.assertFalse(self.game.state()["menu"]["rows"])
        self.assertFalse(self.game.script("is_seen('#numbers')"))

    def test_hidden_controls_are_let_go(self):
        self.begin()
        rounds = lambda: self.plane()["weapons"]["counts"]["GUN"]
        self.do("finger('down', '#rudder', 0.1, 0.5, 1), finger('down', '[data-function=FIREWEAPON]', 0.5, 0.5, 2)")
        self.assertLess(self.controls()["rudder"], -0.3)
        self.do("tap('#more_button')")  # by the other hand
        self.assertFalse(self.game.script("is_seen('#rudder')"))
        self.assertFalse(self.game.script("document.querySelector('[data-function=FIREWEAPON]').classList.contains('down')"))
        self.do("finger('move', '#rudder', 5, 0.5, 1)")
        self.game.step(5)
        self.assertAlmostEqual(self.controls()["rudder"], 0, delta=0.05)
        before = rounds()
        self.game.step(30)
        self.assertEqual(rounds(), before)
        self.do("tap('#more_button')")
        self.assertEqual(self.game.script("document.querySelector('#rudder i').style.left"), "50%")

    def test_stations_and_nobody(self):
        self.begin()
        numbers = "[...document.querySelectorAll('#numbers button')].filter(is_seen).map(button => button.textContent.trim())"

        def tap_more(function):
            self.do("tap('#more_button')")
            self.wait()
            self.do(f"tap('[data-function={function}]')")
            self.wait()

        for i in reversed(range(len(self.game.state()["aircraft"]))):
            if i != self.index:
                self.game.command("remove", i)
        self.game.step(2)
        tap_more("OPENRADIOCOMMMENU")
        self.assertEqual(self.game.state()["menu"]["rows"], ["NOBODY"])
        self.assertEqual(self.game.script(numbers), [])
        tap_more("OPENVORMENU")
        self.assertIn("NAV1", self.game.state()["menu"]["title"])
        self.assertEqual(self.game.script(numbers)[-2:], ["Left", "Right"])
        for _ in range(3):
            tap_more("OPENVORMENU")
        self.assertIn("HEADING BUG", self.game.state()["menu"]["title"])
        self.assertEqual(self.game.script(numbers), ["Left", "Right"])
        before = self.game.state()["instruments"]["heading_bug"]
        self.do("finger('down', '[data-function=ROTATEVORRIGHT]')")
        self.game.step(60)  # one goes on turning it as long as one holds it
        self.do("finger('up', '[data-function=ROTATEVORRIGHT]')")
        self.assertGreater((self.game.state()["instruments"]["heading_bug"] - before) % 360, 20)

    def test_crash_and_replay(self):
        self.begin()
        again = "is_seen('[data-key=Return]')"
        self.assertFalse(self.game.script(again))
        self.game.command("damage", self.index, 1000)
        self.wait()
        self.assertTrue(self.game.script(again))
        self.do("tap('[data-key=Return]')")
        self.wait(10)
        self.assertFalse(self.plane()["damage"]["destroyed"])
        self.assertFalse(self.game.script(again))

        self.assertFalse(self.game.script("is_seen('#replay')"))
        self.game.command("replay", "start")
        self.wait()
        self.assertTrue(self.game.script("is_seen('#replay')"))
        self.assertFalse(self.game.script("is_seen('#stick')"))

    def test_touch_released(self):
        # what is held when the controls go away isn't held anymore when they come back
        self.begin()
        rounds = lambda: self.plane()["weapons"]["counts"]["GUN"]
        for how in ("menu", "cancel", "hide"):
            with self.subTest(how):
                self.do("finger('down', '[data-function=FIREWEAPON]', 0.5, 0.5, 1), finger('down', '#stick', 0.9, 0.5, 2)")
                self.assertGreater(self.controls()["aileron"], 0.3)
                if how == "menu":
                    self.game.command("menu", "open", "pause")
                    self.wait()
                    self.assertFalse(self.game.script("is_seen('#touch')"))
                    self.game.command("menu", "press", "Resume")
                    self.wait()
                elif how == "cancel":
                    self.do("finger('cancel', '[data-function=FIREWEAPON]', 0.5, 0.5, 1), finger('cancel', '#stick', 0.5, 0.5, 2)")
                else:
                    self.do("dispatchEvent(new Event('blur'))")
                self.wait()
                before = rounds()
                self.game.step(30)
                self.assertEqual(rounds(), before)
                self.assertAlmostEqual(self.controls()["aileron"], 0, delta=0.05)
                self.do("finger('up', '[data-function=FIREWEAPON]', 0.5, 0.5, 1), finger('up', '#stick', 0.5, 0.5, 2)")

    def test_turned_phone(self):
        self.begin()
        self.do("tap('#more_button')")
        self.wait()
        self.do("tap('#more_button')")
        self.wait()
        for width, height in ((852, 393), (393, 852), (724, 300), (320, 568)):
            with self.subTest(f"{width}x{height}"):
                self.game.script(f"""(() => {{
                    Object.assign(document.querySelector("#game").style, {{ width: "{width}px", height: "{height}px", right: "auto", bottom: "auto" }});
                    dispatchEvent(new Event("resize"));
                }})(), 0""")
                self.wait()
                self.assertEqual(self.game.script("[Module.canvas.width, Module.canvas.height]"), [width, height])
                for panel in ("fly", "more"):
                    boxes = self.game.script("""[...document.querySelectorAll("#touch button, #stick, #throttle, #rudder")].filter(is_seen).map(one => {
                        const box = one.getBoundingClientRect();
                        return [one.id || one.textContent.trim(), box.left, box.top, box.right, box.bottom];
                    })""")
                    self.assertGreater(len(boxes), 8)
                    for name, left, top, right, bottom in boxes:
                        self.assertTrue(left >= 0 and top >= 0 and right <= width and bottom <= height, f"{panel}: {name} is outside, {left, top, right, bottom}")
                        self.assertGreaterEqual(min(right - left, bottom - top), 40, f"{panel}: {name} is too small for a finger")
                    for i, (name, left, top, right, bottom) in enumerate(boxes):
                        for other, left_2, top_2, right_2, bottom_2 in boxes[i + 1:]:
                            self.assertFalse(left < right_2 and left_2 < right and top < bottom_2 and top_2 < bottom, f"{panel}: {name} is on {other}")
                    self.do("tap('#more_button')")
                    self.wait()

    def test_full_screen(self):
        self.begin()
        self.game.script("""(() => {
            globalThis.asked = 0;
            globalThis.allowed = true;
            const root = document.documentElement;
            const become = element => {
                Object.defineProperty(document, "fullscreenElement", { value: element, configurable: true });
                document.dispatchEvent(new Event("fullscreenchange"));
            };
            root.requestFullscreen = async () => {
                asked++;
                if (!allowed) {
                    throw new TypeError("not allowed");
                }
                become(root);
            };
            document.exitFullscreen = async () => become(null);
        })(), 0""")

        def option():
            self.game.command("menu", "open", "options")
            self.wait()
            value = next(widget["value"] for widget in self.game.command("menu")["widgets"] if widget["label"] == "Full screen")
            return value == "true"

        def choose(value):
            self.game.command("menu", "open", "options")
            self.wait()
            self.game.command("menu", "set", "Full screen", value)
            self.wait()

        choose("true")
        self.assertEqual(self.game.script("asked"), 1)
        self.assertTrue(option())
        self.do("document.exitFullscreen()")  # the user swipes, or presses Escape
        self.assertFalse(option())

        self.game.script("allowed = false, 0")  # as at the start, when nobody has touched the page yet
        choose("true")
        self.assertEqual(self.game.script("asked"), 2)
        self.assertTrue(option())
        self.game.script("allowed = true, 0")
        self.do("finger('down', '#canvas'), finger('up', '#canvas')")
        self.wait()
        self.assertEqual(self.game.script("asked"), 3)
        self.assertTrue(self.game.script("document.fullscreenElement === document.documentElement"))
        self.do("document.exitFullscreen()")

        self.game.script("allowed = false, 0")
        choose("true")
        self.do("finger('down', '#canvas'), finger('up', '#canvas')")
        self.wait()
        self.assertFalse(option(), "the browser never wants to")

        self.game.command("menu", "press", "Back")
        self.game.script("allowed = true, 0")
        self.wait()

    def test_keyboard_of_the_phone(self):
        self.begin()
        self.game.command("menu", "open", "open")
        self.wait()
        self.assertFalse(self.game.script("document.activeElement === document.querySelector('#keyboard')"))
        self.game.key("press", "Return")  # as a tap on the field, which has the focus
        self.wait()
        self.do("finger('down', '#canvas'), finger('up', '#canvas')")
        self.assertTrue(self.game.script("document.activeElement === document.querySelector('#keyboard')"))

        def type_text(code):
            self.do(f"(() => {{ const field = document.querySelector('#keyboard'); {code}; field.dispatchEvent(new InputEvent('input')); }})()")
            self.wait(20)
            value = next(widget["value"] for widget in self.game.command("menu")["widgets"] if widget["label"] == "Search")
            return value.encode("latin-1").decode()  # replies have the bytes of letters that aren't ASCII

        self.assertEqual(type_text("field.value += 'fly'"), "fly")
        self.assertEqual(type_text("field.value = field.value.slice(0, -1)"), "fl")
        self.assertEqual(type_text("field.value = field.value.slice(0, -2) + 'Flight é'"), "Flight é")  # the phone corrects a word
        self.game.script("document.querySelector('#keyboard').dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true })), 0")
        self.wait()
        self.assertFalse(self.game.script("document.activeElement === document.querySelector('#keyboard')"))

    @unittest.skipUnless(os.path.exists(harness.EXE), "no game of the desktop to play with")
    def test_flies_and_chats_with_others(self):
        flight = web_serve.Handler.flight = web_serve.Flight(harness.EXE, ["--assets", harness.FIXTURES, "--scenery", "TEST_FIELD_TURNED"])
        self.addCleanup(flight.end)
        self.addCleanup(setattr, web_serve.Handler, "flight", None)
        self.begin("TEST_PLANE")
        net = lambda game: game.command("net", "status")["network"]
        self.assertFalse(self.game.script("(tap('#more_button'), is_seen('#chat'))"), "there is nobody to write to")
        self.game.command("menu", "open", "network")
        labels = [widget["label"] for widget in self.game.command("menu")["widgets"]]
        self.assertIn("Join", labels)
        self.assertFalse({"Host", "Port", "Address of the server", "Field"} & set(labels), labels)
        self.game.command("menu", "set", "Your name", "Anna")
        self.game.command("menu", "set", "Aircraft", "TEST_PLANE")
        self.game.command("menu", "press", "Join")

        other = harness.Game(assets=harness.FIXTURES, size=(320, 240))
        self.addCleanup(other.close)
        games = [self.game, other]

        def wait(done):
            for _ in range(300):  # the server goes on by its own clock
                if done():
                    return
                for game in games:
                    game.step(2)
                time.sleep(1 / 30)
            self.fail([net(game) for game in games] + [self.game.command("menu")])

        wait(lambda: net(self.game)["role"] == "client" and net(self.game)["players"])
        other.command("net", "join", f"127.0.0.1:{flight._port}", "name=Bob")
        wait(lambda: all(len(game.state()["aircraft"]) == 2 for game in games))
        self.assertEqual({player["name"] for player in net(other)["players"]} - {"Server"}, {"Anna", "Bob"})
        self.assertEqual(self.game.state()["scenery"]["name"], "TEST_FIELD_TURNED")

        # both see each other fly
        for game, x in zip(games, (0, 300)):
            game.set("aircraft.0.position", x, -800, 0)
            game.set("aircraft.0.velocity", 0, 0, 80)
        seen = lambda game: next(aircraft["position"] for aircraft in game.state()["aircraft"] if aircraft["is_remote"])
        wait(lambda: seen(self.game)[1] < -500 and abs(seen(self.game)[0] - 300) < 100)
        wait(lambda: seen(other)[1] < -500 and abs(seen(other)[0]) < 100)

        # by the keyboard of the phone
        self.wait()
        self.do("is_seen('#more') || tap('#more_button')")
        self.assertTrue(self.game.script("is_seen('#chat')"))
        self.do("tap('#chat')")
        self.wait()
        self.do("finger('down', '#canvas'), finger('up', '#canvas')")
        self.assertTrue(self.game.script("document.activeElement === document.querySelector('#keyboard')"))
        for code in ("field.value += 'hello bop'", "field.value = field.value.slice(0, -1) + 'b'"):
            self.do(f"(() => {{ const field = document.querySelector('#keyboard'); {code}; field.dispatchEvent(new InputEvent('input')); }})()")
        self.assertEqual(net(self.game)["chat_line"], "hello bob")
        self.do("document.querySelector('#keyboard').dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }))")
        wait(lambda: "Anna: hello bob" in net(other)["chat"])
        other.command("net", "chat", "hello Anna")
        wait(lambda: "Bob: hello Anna" in net(self.game)["chat"])

        self.game.command("net", "leave")
        wait(lambda: len(other.state()["aircraft"]) == 1)
        self.wait()
        self.assertFalse(self.game.script("is_seen('#chat')"))


if __name__ == "__main__":
    harness.main()
