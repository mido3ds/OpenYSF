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
const last_lines = []; // that the game printed, a panic too
let sound = null; // see sound_begin()

function show_error(text) {
	console.error(text);
	element("start").hidden = false;
	sound?.context.close(); // nobody else tells the engines to stop
	document.exitPointerLock?.();
	element("progress").hidden = true;
	element("message").textContent = text;
	element("reload").hidden = false;
	if (is_controlled) {
		fetch("control/error", { method: "POST", body: element("start").innerText });
	}
}

addEventListener("error", event => show_error(`OpenYSF has stopped: ${event.message}\n${last_lines.join("\n")}`));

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

const log = []; // what the game printed and a script doesn't know yet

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
			control_obey().catch(reportError);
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
		sound?.context.suspend();
	} else {
		sound?.context.resume();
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
		if (sound?.context.state === "suspended") { // same for sound
			sound.context.resume();
		}
	});
}

///////////////////////////// files to give to others /////////////////////////////

Module.file_download = path => {
	const link = document.createElement("a");
	link.href = URL.createObjectURL(new Blob([FS.readFile(path)]));
	link.download = path.split("/").pop();
	link.click();
	setTimeout(() => URL.revokeObjectURL(link.href), 60_000); // the browser may ask the user first
};

Module.file_upload = directory => {
	const input = document.createElement("input");
	input.type = "file"; // no `accept`, phones don't know these files and would hide them
	input.onchange = async () => {
		const [file] = input.files;
		let name = file.name.replace(/[^\w. -]/g, "_").replace(/^\.+/, "");
		const [, stem, extension] = /^(.+)(\.(?:yfs|replay))$/i.exec(name) ?? [];
		if (!stem) {
			Module.ccall("web_file_refused", null, ["string"], ["Only .yfs and .replay files are flights"]);
			return;
		}
		for (let i = 2; FS.analyzePath(`${directory}/${name}`).exists; i++) { // that is another flight
			name = `${stem} ${i}${extension}`;
		}
		FS.mkdirTree(directory);
		FS.writeFile(`${directory}/${name}`, new Uint8Array(await file.arrayBuffer()));
		Module.ccall("web_file_arrived", null, ["string"], [name]);
	};
	input.click();
};

///////////////////////////// others in the same flight /////////////////////////////

// The packets of net_socket.cpp, each one is a message to and from tools/web_serve.py. A late one holds back all that are behind it, so what can't
// leave soon is thrown away, as by UDP: the game sends again what is important.
let net = null; // { socket, packets }

Module.net_open = () => {
	const PACKETS_MAX = 4096; // nobody takes them while the page is hidden
	const packets = [], socket = new WebSocket(new URL("play", location.href.replace(/^http/, "ws")));
	socket.binaryType = "arraybuffer";
	socket.onmessage = ({ data }) => packets.length < PACKETS_MAX && packets.push(new Uint8Array(data));
	net = { socket, packets };
	return true;
};
Module.net_close = () => { // what was sent before still arrives
	net.socket.close();
	net = null;
};
Module.net_send = (address, size) => {
	const WAITING_MAX = 16_000; // bytes
	if (net.socket.readyState === WebSocket.OPEN && net.socket.bufferedAmount < WAITING_MAX) {
		net.socket.send(HEAPU8.slice(address, address + size));
	}
};
Module.net_receive = (address, size) => {
	const packet = net.packets.shift()?.subarray(0, size);
	if (packet) {
		HEAPU8.set(packet, address);
	}
	return packet?.length ?? 0;
};

///////////////////////////// sound /////////////////////////////

// The browser plays and adds up the voices of the game in a thread of its own. So they come at once, and go on while a picture takes long.
const LIMIT = { threshold: -2, knee: 0, ratio: 20, attack: 0.001, release: 0.5 }; // for what is too loud together
const LIMITER_ADDS = 10 ** (0.6 * -LIMIT.threshold * (1 - 1 / LIMIT.ratio) / 20); // by itself, the specification of Web Audio says so

function sound_begin() {
	const context = new AudioContext();
	const ears = new ChannelMergerNode(context, { numberOfInputs: 2 });
	const limiter = new DynamicsCompressorNode(context, LIMIT);
	const volume = new GainNode(context, { gain: 0 });
	ears.connect(limiter).connect(volume).connect(context.destination);
	return { context, ears, volume, voices: new Map(), buffers: new Map() };
}

function sound_voice_begin(samples, is_loop, gains) {
	const { context, ears } = sound;
	const source = new AudioBufferSourceNode(context, { buffer: samples, loop: is_loop });
	const sides = gains.map((gain, side) => {
		const node = new GainNode(context, { gain: is_loop ? 0 : gain }); // a loop fades in
		source.connect(node).connect(ears, 0, side);
		return node;
	});
	source.onended = () => sides.forEach(node => node.disconnect());
	source.start();
	return { source, sides };
}

// All voices that are heard now, `length` numbers for each: WebVoice of audio.cpp. A sound that isn't there anymore ends.
Module.sound_update = (integers, floats, length, volume, frequency) => {
	const FADE = 0.015; // s, faster changes click
	sound ??= sound_begin();
	const { context, voices, buffers } = sound, now = context.currentTime;
	const gone = new Set(voices.keys());
	for (let i = 0; i < integers.length; i += length) {
		const [serial, address, size, is_loop] = integers.subarray(i, i + 4), [left, right, pitch] = floats.subarray(i + 4, i + 7);
		if (!buffers.has(address)) { // the game never frees or changes them
			const buffer = new AudioBuffer({ length: size, sampleRate: frequency });
			buffer.copyToChannel(HEAPF32.subarray(address >> 2, (address >> 2) + size), 0);
			buffers.set(address, buffer);
		}
		if (!voices.has(serial)) {
			voices.set(serial, sound_voice_begin(buffers.get(address), is_loop !== 0, [left, right]));
		}
		gone.delete(serial);
		const { source, sides } = voices.get(serial);
		source.playbackRate.value = pitch; // 0 in a pause
		sides[0].gain.setTargetAtTime(left, now, FADE);
		sides[1].gain.setTargetAtTime(right, now, FADE);
	}
	for (const serial of gone) {
		const { source, sides } = voices.get(serial);
		sides.forEach(node => node.gain.setTargetAtTime(0, now, FADE));
		source.stop(now + 6 * FADE);
		voices.delete(serial);
	}
	sound.volume.gain.setTargetAtTime(volume / LIMITER_ADDS, now, FADE);
};
Module.sound = () => sound; // for tests

///////////////////////////// vibration /////////////////////////////

// Phones can only turn it on and off, so what is weaker has shorter pulses. The game calls it for each picture as long as something shakes (0..1),
// and all is still a moment after the last call. SDL does it for game controllers.
// shortcut: guessed, nobody has held a phone that does this. Change the numbers when somebody has
let pulse_next = 0;
Module.vibrate = strength => {
	const EVERY = 100, SHORTEST = 20; // ms
	const now = performance.now();
	if (now >= pulse_next) {
		pulse_next = now + EVERY;
		navigator.vibrate?.(Math.max(strength * EVERY, SHORTEST)); // iPhones have none
	}
};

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
