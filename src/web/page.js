// The page around the game: loads it, says what is wrong, and hands it commands.
//
// ?control      a script gives the commands of --control, see tests/e2e/web_game.py. With ?size=<w>x<h>, or ?window to see it on the page
// ?config=<dir> where settings and flights of a controlled game are, else it has none
// ?realistic=0  begins a controlled game without realistic flight, 1 with it. Not together with ?config, whose settings.cfg decides
// ?depth=slow   draw as browsers without EXT_clip_control have to, see gpu_webgl.cpp
// ?fps          show the pictures of the last second, the longest time between two of them, and what the script and the GPU need for one
import { touch_begin } from "./touch.js";

const query = new URLSearchParams(location.search);
const is_controlled = query.has("control");
const element = id => document.getElementById(id);

///////////////////////////// messages /////////////////////////////

const is_running = () => element("start").hidden;

function show_error(text) {
	console.error(text);
	element("start").hidden = false;
	Module.SDL3?.audioContext?.close(); // nobody else tells the engines to stop
	document.exitPointerLock?.();
	element("progress").hidden = true;
	element("message").textContent = text;
	element("reload").hidden = false;
	if (is_controlled) {
		fetch("control/error", { method: "POST", body: element("start").innerText });
	}
}

addEventListener("error", event => show_error(`OpenYSF has stopped: ${event.message}`));

///////////////////////////// loading /////////////////////////////

const MEGABYTE = 1e6;
const downloads = {}; // name: { loaded, total }

function progress_show() {
	const sum = key => Object.values(downloads).reduce((all, one) => all + one[key], 0);
	const loaded = sum("loaded"), total = sum("total");
	element("progress").value = total ? loaded / total : 0;
	element("message").textContent = `Loading ${Math.floor(total ? loaded / total * 100 : 0)} %, `
		+ `${(loaded / MEGABYTE).toFixed(1)} of ${(total / MEGABYTE).toFixed(1)} MB`;
}

async function download(name) {
	const SILENCE = 20_000; // ms, a computer that sleeps doesn't say that it's gone
	const silence = new AbortController();
	let watch;
	const heard = () => {
		clearTimeout(watch);
		watch = setTimeout(() => silence.abort(new Error("the server doesn't answer")), SILENCE);
	};
	try {
		heard();
		const response = await fetch(name, { cache: "no-cache", signal: silence.signal }); // asks if there is a newer one
		if (!response.ok) {
			throw new Error(`the server says ${response.status}`);
		}
		// what arrives here is unpacked, and Content-Length is the size before that
		const total = Number(response.headers.get("X-Uncompressed-Length") ?? response.headers.get("Content-Length"));
		const state = downloads[name] = { loaded: 0, total };
		const parts = [];
		for (const reader = response.body.getReader();;) {
			const { done, value } = await reader.read();
			heard();
			if (done) {
				break;
			}
			parts.push(value);
			state.loaded += value.length;
			progress_show();
		}
		if (state.loaded < state.total) {
			throw new Error("the connection was lost");
		}
		return await new Blob(parts).arrayBuffer();
	} catch (error) {
		throw new Error(`OpenYSF couldn't load ${name}: ${error.message}. Load the page again to retry.`);
	} finally {
		clearTimeout(watch);
	}
}

function script_run(name) {
	return new Promise((resolve, reject) => {
		const script = document.createElement("script");
		script.src = name;
		script.onload = resolve;
		script.onerror = () => reject(new Error(`OpenYSF couldn't load ${name}. Load the page again to retry.`));
		document.body.append(script);
	});
}

///////////////////////////// the game /////////////////////////////

const last_lines = []; // that the game printed
const log = [];        // same, that a script doesn't know yet

globalThis.Module = {
	canvas: element("canvas"),
	arguments: ["--assets", "/assets"],
	preRun: [() => {
		ENV.OPENYSF_DEPTH = query.get("depth") ?? "";
		if (query.get("config")) {
			ENV.OPENYSF_CONFIG_DIR = query.get("config");
		}
		if (!is_controlled || query.get("config")) {
			saves_load();
		}
	}],
	print: text => console.log(text),
	printErr: text => {
		console.log(text);
		log.push(text);
		last_lines.push(text);
		last_lines.splice(0, last_lines.length - 5);
	},
	onAbort: () => show_error(`OpenYSF has stopped.\n${last_lines.join("\n")}`),
	onExit: code => show_error(code ? last_lines.join("\n") : "OpenYSF has ended. Load the page again to start it."),
	onRuntimeInitialized: () => {
		element("message").textContent = "Starting";
		element("progress").removeAttribute("value");
	},
	// the game calls it while it compiles its shaders, which a browser remembers for the next visit
	game_prepares: (ready, all) => {
		element("message").textContent = `Preparing the graphics, ${ready} of ${all}`;
		element("progress").value = ready / all;
	},
	// and then this
	game_has_begun: () => {
		element("start").hidden = true;
		touch_begin();
		if (why_not_loaded) {
			not_saved(why_not_loaded);
		}
		document.addEventListener("visibilitychange", visibility_changed);
		document.addEventListener("pointerlockchange", () => document.pointerLockElement || !is_running() || Module.ccall("web_mouse_lost"));
		if (query.has("fps")) {
			fps_show();
		}
		if (is_controlled) {
			control_obey();
		}
	},
};

// Settings, keys and flights are files in /config, and the browser keeps them for the address of this page.
function saves_load() {
	const NAME = "saves";
	FS.mkdirTree("/config");
	FS.mount(IDBFS, { autoPersist: true }, "/config"); // writes each file there after it was closed
	const sync = IDBFS.syncfs;
	IDBFS.syncfs = (mount, populate, done) => sync(mount, populate, error => {
		if (error && !populate) { // the disk may be full, and Emscripten tells nobody
			not_saved(error);
		}
		done(error);
	});
	// Emscripten deletes all that this page doesn't have. Only what it had before was deleted here, another page may have saved the rest.
	let known = new Set();
	const reconcile = IDBFS.reconcile;
	IDBFS.reconcile = (from, to, done) => {
		if (from.type === "local") {
			for (const path of Object.keys(to.entries)) {
				if (!known.has(path) && !from.entries[path]) {
					delete to.entries[path];
				}
			}
		}
		known = new Set(Object.keys(from.entries));
		reconcile(from, to, done);
	};
	addRunDependency(NAME);
	FS.syncfs(true, error => {
		if (error) { // private windows may have none
			why_not_loaded = error;
			FS.unmount("/config");
		}
		removeRunDependency(NAME);
	});
}

let why_not_loaded = null; // to tell when there is a game that can show it
let has_told = false;

function not_saved(error) {
	if (has_told) {
		return; // the game writes often
	}
	has_told = true;
	Module.ccall("web_not_saved", null, ["string"], [error.message || String(error)]);
}

function visibility_changed() {
	if (!is_running()) {
		return;
	}
	if (document.hidden) {
		Module.ccall("web_hidden");
		Module.SDL3?.audioContext?.suspend();
	} else {
		Module.SDL3?.audioContext?.resume();
	}
}

element("canvas").addEventListener("webglcontextlost", () => {
	MainLoop.pause();
	show_error("The browser has taken the graphics from this page, and the flight is lost.");
});

async function game_load() {
	if (is_controlled) {
		Module.arguments.push("--control", ...query.has("window") ? [] : ["--headless", "--size", query.get("size") ?? "640x480"]);
		if (query.get("realistic")) {
			Module.arguments.push("--realistic", query.get("realistic"));
		}
	}
	const files = is_controlled ? await control_files() : null;
	if (files) {
		Module.preRun.push(() => {
			for (const [path, content] of files) {
				FS.mkdirTree(path.replace(/\/[^/]*$/, ""));
				FS.writeFile(path, content);
			}
		});
		Module.wasmBinary = await download("open-ysf.wasm");
	} else {
		const [wasm, assets] = await Promise.all([download("open-ysf.wasm"), download("open-ysf.data")]);
		Module.wasmBinary = wasm;
		Module.getPreloadedPackage = () => assets;
		await script_run("open-ysf-assets.js");
	}
	await script_run("open-ysf.js");
}

///////////////////////////// full screen /////////////////////////////

// Browsers only allow it just after the user has done something. If they refuse, for example at the start, ask again when that happens.
let waits_for_user = false;

async function fullscreen_set(is_wanted, is_last_try = false) {
	waits_for_user = false;
	try {
		if (is_wanted && !document.fullscreenElement) {
			await document.documentElement.requestFullscreen({ navigationUI: "hide" }); // all of the page, with the touch controls
		} else if (!is_wanted && document.fullscreenElement) {
			await document.exitFullscreen();
		}
	} catch {
		waits_for_user = !is_last_try;
		if (is_last_try) {
			fullscreen_tell();
		}
	}
}

const fullscreen_tell = () => Module.ccall("web_fullscreen_changed", null, ["number"], [Number(!!document.fullscreenElement)]);

Module.fullscreen_set = fullscreen_set;
document.addEventListener("fullscreenchange", fullscreen_tell);
for (const name of ["pointerup", "keydown"]) {
	addEventListener(name, () => {
		if (waits_for_user) {
			fullscreen_set(true, true);
		}
		const audio = Module.SDL3?.audioContext; // same for sound, and SDL only looks at fingers that come and not at those that leave
		if (audio?.state === "suspended") {
			audio.resume();
		}
	});
}

///////////////////////////// ?fps /////////////////////////////

function fps_show() {
	element("fps").hidden = false;
	const gl = GL.currentContext.GLctx;
	const gpu = gl.getParameter(gl.getExtension("WEBGL_debug_renderer_info")?.UNMASKED_RENDERER_WEBGL ?? gl.RENDERER);
	const slow_depth = gl.getExtension("EXT_clip_control") ? "" : ", slow depth";
	const timer = gl.getExtension("EXT_disjoint_timer_query_webgl2"); // Safari and phones don't have it
	let script = 0, script_begin = 0, query = null, is_open = false, gpu_ms = "?";
	MainLoop.preMainLoop.push(() => {
		script_begin = performance.now();
		if (timer && !query) {
			query = gl.createQuery();
			gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
			is_open = true;
		}
	});
	MainLoop.postMainLoop.push(() => {
		if (is_open) {
			gl.endQuery(timer.TIME_ELAPSED_EXT);
			is_open = false;
		} else if (query && gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE)) {
			gpu_ms = (gl.getQueryParameter(query, gl.QUERY_RESULT) / 1e6).toFixed(1);
			gl.deleteQuery(query);
			query = null;
		}
		script += performance.now() - script_begin;
	});
	let begin = performance.now(), last = begin, count = 0, longest = 0;
	requestAnimationFrame(function frame(now) {
		count++;
		longest = Math.max(longest, now - last);
		last = now;
		if (now - begin >= 1000) {
			element("fps").textContent = `${Math.round(count * 1000 / (now - begin))} fps, longest ${Math.round(longest)} ms, `
				+ `script ${(script / count).toFixed(1)} ms, GPU ${gpu_ms} ms\n${Module.canvas.width}x${Module.canvas.height}, ${gpu}${slow_depth}`;
			begin = now;
			count = longest = script = 0;
		}
		requestAnimationFrame(frame);
	});
}

///////////////////////////// ?control /////////////////////////////

// in place of those that the page has, or null
async function control_files() {
	const names = await (await fetch("control/files")).json();
	return names && Promise.all(names.map(async name => [`/assets/${name}`, new Uint8Array(await download(`control/assets/${name}`))]));
}

// The server answers with the next command as soon as there is one.
async function control_obey() {
	for (;;) {
		const command = await (await fetch("control/next")).json();
		if (command.end) {
			return;
		}
		const reply = command.file ? FS.readFile(command.file)
			: command.script ? JSON.stringify(await (0, eval)(command.script)) ?? "null"
			: Module.ccall("web_command", "string", ["string"], [command.line]);
		await fetch("control/log", { method: "POST", body: log.splice(0).map(line => line + "\n").join("") });
		await fetch("control/reply", { method: "POST", body: reply });
	}
}

game_load().catch(error => show_error(error.message));
