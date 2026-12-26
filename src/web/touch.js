// The controls on a touch screen, and the keyboard of a phone for the menus. They are there as soon as a finger is used, and gone with a mouse.
const element = id => document.getElementById(id);
const root = element("touch"), canvas = element("canvas"), keyboard = element("keyboard");

const call = (name, result, ...args) => Module.ccall(name, result, args.map(arg => typeof arg === "string" ? "string" : "number"), args);
const button = (name, is_down) => call("web_button", null, name, Number(is_down));
const axis = (name, value) => call("web_axis", null, name, value); // 0 leaves it to the keys
const button_press = name => { button(name, true); button(name, false); };
const key_press = name => call("web_command", "string", `key press ${name}`);

const AFTERBURNER_PART = 0.15; // of the way of the throttle, touch.css shows it

let state = {};        // of web_state()
let uses_touch = false;
let shows_more = false;
let throttle = null;   // where a finger holds it, 0..1 of its way

///////////////////////////// fingers /////////////////////////////

const controls = []; // { target, end }, where end() lets go of it, and does nothing if nobody holds it

// Calls down(event), move(event) as long as the finger is there, wherever it goes, and up() at its end, whatever that is.
function finger_follow(target, { down, move, up }, is_for_us = () => true) {
	let pointer = null;
	const end = () => {
		if (pointer !== null) {
			pointer = null;
			up?.();
		}
	};
	target.addEventListener("pointerdown", event => {
		if (pointer === null && is_for_us(event)) {
			pointer = event.pointerId;
			target.setPointerCapture(pointer);
			down(event);
		}
	});
	target.addEventListener("pointermove", event => event.pointerId === pointer && move?.(event));
	for (const name of ["pointerup", "pointercancel", "lostpointercapture"]) {
		target.addEventListener(name, event => event.pointerId === pointer && end());
	}
	controls.push({ target, end });
}

const let_go = inside => controls.forEach(({ target, end }) => inside.contains(target) && end());
const all_let_go = () => let_go(document);

function button_follow(target, down, up) {
	finger_follow(target, {
		down: () => { target.classList.add("down"); down?.(); },
		up: () => { target.classList.remove("down"); up?.(); },
	});
}

// -1..1 in the box of `target`, at its edge already some way before it, so that nobody has to hit that
function place_in(target, event) {
	const REACH = 0.8;
	const box = target.getBoundingClientRect();
	const place = (at, from, size) => Math.max(-1, Math.min(1, ((at - from) / size * 2 - 1) / REACH));
	return [place(event.clientX, box.left, box.width), place(event.clientY, box.top, box.height)];
}

function knob_move(target, x, y) {
	const knob = target.firstElementChild;
	knob.style.left = `${50 + x * 50 * (1 - knob.offsetWidth / target.clientWidth)}%`;
	knob.style.top = `${50 + y * 50 * (1 - knob.offsetHeight / target.clientHeight)}%`;
}

///////////////////////////// controls /////////////////////////////

for (const one of root.querySelectorAll("[data-function]")) {
	const name = one.dataset.function;
	button_follow(one, () => button(name, true), () => {
		button(name, false);
		if (name.startsWith("OPEN") || name === "INFLTMESSAGE") {
			shows_more = false;
		}
	});
}
for (const one of root.querySelectorAll("[data-key]")) {
	button_follow(one, () => key_press(one.dataset.key));
}

button_follow(element("view"), () => {
	const name = { cockpit: "OUTSIDEPLAYERVIEW", chase: "OUTSIDEPLAYERVIEW3" }[state.view] ?? "COCKPITVIEW";
	button_press(name);
});
button_follow(element("more_button"), () => { shows_more = !shows_more; update(); });
// browsers only want to after the finger has left
button_follow(element("full_screen"), null, () => call("web_fullscreen_toggle", null));

const HELD = 1e-6; // in the middle, but nobody else has it

function stick_follow(event) {
	const [x, y] = place_in(element("stick"), event);
	axis("AILERON", x || HELD);
	axis("ELEVATOR", y || HELD); // back is down here
	knob_move(element("stick"), x, y);
}
function stick_let_go() {
	axis("AILERON", 0);
	axis("ELEVATOR", 0);
	button_press("AILERONNEUTRAL"); // at once, after keys it takes a while
	button_press("ELEVATORNEUTRAL");
	knob_move(element("stick"), 0, 0);
}
finger_follow(element("stick"), { down: stick_follow, move: stick_follow, up: stick_let_go });

function rudder_follow(event) {
	const [x] = place_in(element("rudder"), event);
	axis("RUDDER", x || HELD);
	knob_move(element("rudder"), x, 0);
}
function rudder_let_go() {
	axis("RUDDER", 0);
	button_press("RUDDERCENTER");
	knob_move(element("rudder"), 0, 0);
}
finger_follow(element("rudder"), { down: rudder_follow, move: rudder_follow, up: rudder_let_go });

function throttle_follow(event) {
	throttle = (1 - place_in(element("throttle"), event)[1]) / 2;
	const dry = state.has_afterburner ? 1 - AFTERBURNER_PART : 1;
	axis("THROTTLE", 1 - 2 * Math.min(throttle / dry, 1)); // full is at the front
	if (state.has_afterburner) {
		call("web_afterburner", null, Number(throttle > dry));
	}
	knob_move(element("throttle"), 0, 1 - 2 * throttle);
}
finger_follow(element("throttle"), { down: throttle_follow, move: throttle_follow, up: () => { throttle = null; } });

// a finger on the picture looks that way
let look_begin, look_held = [];
function look_set(x, y) {
	const FULL = 0.35; // of the shorter side of the picture, for 90 degrees
	const way = value => Math.max(-1, Math.min(1, value / FULL / Math.min(canvas.clientWidth, canvas.clientHeight)));
	const in_cockpit = state.view === "cockpit"; // a head goes with the finger, other cameras turn as long as it's held
	axis("POVX", in_cockpit ? way(x) : 0);
	axis("POVY", in_cockpit ? way(y) : 0);
	const SOME = 0.15;
	const wanted = in_cockpit ? [] : [
		way(x) < -SOME && "LOOKLEFT", way(x) > SOME && "LOOKRIGHT", way(y) < -SOME && "LOOKUP", way(y) > SOME && "LOOKDOWN",
	].filter(Boolean);
	look_held.filter(name => !wanted.includes(name)).forEach(name => button(name, false));
	wanted.filter(name => !look_held.includes(name)).forEach(name => button(name, true));
	look_held = wanted;
}
finger_follow(canvas, {
	down: event => { look_begin = [event.clientX, event.clientY]; },
	move: event => look_set(event.clientX - look_begin[0], event.clientY - look_begin[1]),
	up: () => look_set(0, 0),
}, event => event.pointerType !== "mouse" && !root.hidden);

///////////////////////////// what is shown /////////////////////////////

function update() {
	state = JSON.parse(call("web_state", "string"));
	const is_shown = uses_touch && state.flying;
	if (!is_shown && !root.hidden) {
		all_let_go();
		shows_more = false;
	}
	root.hidden = !is_shown;
	if (!state.typing && document.activeElement === keyboard) {
		keyboard.blur();
	}
	if (!is_shown) {
		return;
	}

	const has_numbers = state.digits !== "" || state.turns;
	const flies = !state.replay && !state.destroyed;
	const show = (id, is_shown) => {
		if (!is_shown) {
			let_go(element(id)); // before it's hidden, a knob has no place then
		}
		element(id).hidden = !is_shown;
	};
	show("more", shows_more && flies);
	show("more_button", flies);
	show("chat", state.plays);
	show("stick", flies);
	show("throttle", flies);
	show("buttons", flies && !shows_more && !has_numbers);
	show("numbers", flies && !shows_more && has_numbers);
	show("turn_left", state.turns);
	show("turn_right", state.turns);
	show("replay", state.replay);
	show("again", state.destroyed && !state.replay);
	show("full_screen", !!document.fullscreenEnabled);
	numbers_update(state.digits);
	element("throttle").classList.toggle("burns", state.has_afterburner);
	if (throttle === null) {
		const dry = state.has_afterburner ? 1 - AFTERBURNER_PART : 1;
		knob_move(element("throttle"), 0, 1 - 2 * (state.afterburner ? 1 : state.throttle * dry));
	}
}

let digits_shown = "";
function numbers_update(digits) {
	if (digits === digits_shown) {
		return;
	}
	digits_shown = digits;
	element("digits").replaceChildren(...[...digits].map(digit => {
		const one = document.createElement("button");
		one.textContent = digit;
		one.addEventListener("pointerdown", () => key_press(digit));
		return one;
	}));
}

///////////////////////////// keyboard of the phone /////////////////////////////

// It only opens for a field of the page. So there is one that nobody sees, and what changes in it is typed in the game.
const BEFORE = " ".repeat(64); // so that there is something to delete
let typed = BEFORE;

function keyboard_open(event) {
	keyboard.blur(); // else it stays closed if the user has closed it
	keyboard.style.left = `${event.clientX}px`; // the browser moves the page so that one sees this place
	keyboard.style.top = `${event.clientY}px`;
	keyboard.value = typed = BEFORE;
	keyboard.focus();
	keyboard.setSelectionRange(typed.length, typed.length);
}

keyboard.addEventListener("input", () => {
	const before = [...typed], after = [...keyboard.value]; // letters, and not halves of them
	let same = 0;
	while (same < Math.min(before.length, after.length) && before[same] === after[same]) {
		same++;
	}
	call("web_type", null, before.length - same, after.slice(same).join(""));
	typed = keyboard.value;
});

for (const name of ["keydown", "keypress", "keyup"]) {
	keyboard.addEventListener(name, event => {
		event.stopPropagation(); // else the game gets it twice
		if (name === "keydown" && (event.key === "Enter" || event.key === "Escape")) {
			key_press(event.key === "Enter" ? "Return" : "Escape");
			keyboard.blur();
		}
	});
}

///////////////////////////// begin /////////////////////////////

export function touch_begin() {
	addEventListener("pointerdown", event => {
		if (uses_touch !== (event.pointerType !== "mouse")) {
			uses_touch = !uses_touch;
			call("web_uses_touch", null, Number(uses_touch));
		}
	}, { capture: true });
	addEventListener("pointerup", event => {
		update(); // the game has seen the finger on the field by now
		if (state.typing && event.pointerType !== "mouse") {
			keyboard_open(event);
		}
	});
	addEventListener("blur", all_let_go);
	document.addEventListener("visibilitychange", all_let_go);
	root.addEventListener("contextmenu", event => event.preventDefault()); // that of a finger that stays
	setInterval(update, 100);
}
