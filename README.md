# OpenYSF
A [ysflight](https://ysflight.org/) clone, for learning and fun.
It flies the aircraft, sceneries, ground objects and missions of ysflight, and add-ons in the same formats.
It brings one scenery of its own, `NICE`, with the real coast and mountains around that city: [docs/maps.md](docs/maps.md).
Aircraft fly [as the real ones do](#realistic-flight), as far as that is published and works with a keyboard and a mouse. Who doesn't want that turns it off, and has the simpler flight that
the files of ysflight describe. All else is a game: where nobody knows how ysflight does something, it does what is simple and fun.
[What is different](#what-is-different-from-ysflight) is listed below.

![screenshot](./screenshot.png)

# Assets
OpenYSF uses assets from the original game.

1. [Download ysflight](https://ysflight.org/download/)
2. Copy all Ysflight files into `<repo>/assets`, so you end with `<repo>/assets/aircraft` and `<repo>/assets/ground` and so on

Or keep them where they are, and tell OpenYSF by one of:
- `open-ysf --assets <dir>`
- the environment variable `OPENYSF_ASSETS_DIR=<dir>`
- `cmake -DOPENYSF_ASSETS_DIR=<dir>` when you build

# Build
Dependencies:
- cmake 3.24
- C++20 compiler. This version was built by Clang on macOS and by GCC 13 and Clang 18 on Linux, see [below](#never-tried)
- A graphics card with Vulkan, or Metal on macOS
- Internet, once: cmake downloads the libraries
- (Linux) Zenity, and the headers of X11 and sound. On Ubuntu:
  `sudo apt install build-essential cmake git zenity libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libasound2-dev libpulse-dev`
- (only for the end-to-end tests and the MCP server) Python 3.8, its standard library is enough

```sh
cmake -S. -Bbuild

cmake --build build --target open-ysf -j

./build/bin/Debug/open-ysf
```
That is a build to work on the code. The fast one is `cmake -S. -Bbuild-release -DCMAKE_BUILD_TYPE=Release`, which ends up in
`build-release/bin/Release`.

# In a browser
The same game on a page, also on phones. It needs [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) (4.0.7 was used), and your YSFLIGHT files
become a part of the page:

```sh
emcmake cmake -S. -Bbuild-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --target open-ysf -j
python3 tools/web_serve.py
```
The last one prints the addresses to open, on this computer, in the same Wi-Fi and over Tailscale. Everybody in these networks can open the page as long as it runs, and gets
your YSFLIGHT files with it. Never put the page where others find it, these files aren't yours to give away.

- It takes a browser with WebGL 2 and exceptions of WebAssembly: Chrome, Edge, Firefox and Safari have both since 2022.
- A finger brings the controls: stick at the left, power at the right with the afterburner at its upper end, buttons between them. **More** has the rest. In the cockpit a finger
  that is dragged over the picture turns your head, and in the views around the aircraft the camera.
- Phones begin in full screen, with low graphics and a lower resolution. "Options" changes that. iPhones have no full screen for pages: "Add to Home Screen" gives one without bars.
- Options, keys and saved flights stay in that browser. Safari forgets them after a week without a visit, unless the page is on the home screen.
- Too slow? Add `?fps` to the address to see what the script and the graphics card need for a picture, and try "Resolution" and "Detail" in the options.
- Saved flights and replays are in the browser too. "Open flight" has "Download" and "Upload", to give them to others.
- `python3 tools/web_serve.py --game build/bin/Debug/open-ysf` lets all who open the page fly together, by "Network play" in the main menu. They can write to each other, and nobody checks
  who they are. Build the game and the page from the same version.
- Escape gives the mouse back and pauses, because the browser wants it that way.

# Lessons
"Lessons, step by step" in the main menu are for who has never done that. One line at a time says what to do next, and by which of your keys or what of the touch screen. Nobody counts points.

- "First flight" begins on a long runway of HAWAII in a CESSNA_172R, without wind: full power, lift the nose, once around the runway through three rings, and back to it. It follows what the aircraft does, and who comes in too high or too near flies around once more. It takes 5 to 7 minutes.
- "Landing" is only the end of that, from 5 km before the runway on, in 3 minutes. Who misses the runway flies around it once more.
- "Stall and spin" begins high above the ground. You fly so slowly that the wings don't carry it anymore, and get out of that. With realistic flight on it spins after that, and you stop it.
- "Dogfight" puts you in a HAWK behind a transport that doesn't shoot. You find it, get behind it, and hit it with a missile and with the gun.

Only in lessons the aircraft keeps its height in turns by itself. In all other flights you have to pull the stick a little when you lean.

# Keys
"Fly now" in the main menu begins at once. "Create new flight" has a flight of your own choice and all game modes: air combat, endurance, intercept, close air support, ground-to-air, race and landing practice. The level of enemies and wingmen, 1 to 5, is how hard they turn, how well they aim, and how soon they see who is behind them or that a missile comes.

**Landing practice** begins where only the landing is left: 5 km before the runway that you choose, on the way down, slow, with gear and flaps out. The result says how it was, and Enter begins again. Runways that are far too short for the aircraft or have hills before them are refused, and so are ships.

The menus work by mouse, by the arrow keys, Enter and Escape, or by a game controller. "Keys and joysticks" there changes all the
keys below, and saves them for you. Until you do that, `config/ctlassign.cfg` of your YSFLIGHT files says what keys, mouse and
joysticks do, as far as OpenYSF has the function. Without that file they are the default ones of the manual of YSFLIGHT:

| Key | Function |
|-----|----------|
| Arrow keys, mouse, axes 1 and 2 of a joystick | Stick. It stays where the mouse moved it, a yellow dot shows where |
| E, `,` | Sensitivity of the stick: up, cycle |
| Z, C, X, axis 4 of a joystick | Rudder left, right, center |
| Q, A, axis 3 of a joystick | Throttle up, down |
| Tab | Afterburner |
| G | Landing gear, it stays down as long as the aircraft stands on it |
| B | Brakes and spoilers, and the hook that catches the wires of a carrier: brake before you touch the deck |
| F, W, S | Flaps: toggle, up a step, down a step |
| Insert, Delete, T | Trim: nose down, nose up, as the stick is now. Until you use them, the aircraft goes on as it flies when you let go of the stick |
| Space | Fire or drop what is selected |
| 2 | Next weapon |
| 3 | Range of the radar |
| 4 | Flare |
| 1 | Bomb bay |
| ; | Doors |
| I | Lights |
| . | Thrust reverser |
| Page Up, Page Down | Thrust vector: to cruise, to vertical |
| F1 | Cockpit, then the other cameras of the aircraft, then the bomb sight if it has bombs |
| F2 | Outside: behind the tail and turning with the aircraft, and back there after you have turned the camera |
| Shift+F2 | The aircraft flies by: from a fixed point, from points ahead of it |
| F3, Shift+F3 | From another aircraft to yours: next, previous |
| F4 | Behind the missile, rocket or bomb that you fired last |
| F7 | Around the aircraft, from behind its tail on: turn with it, or don't |
| F8, Shift+F8 | Control towers and ILS: next, previous |
| F9, Shift+F9 | Which aircraft F3, F7 and F8 are about: next, previous |
| F10 | Fly the camera: the stick turns it, Space moves it forward, 2 back |
| O | Menu of a second picture in the corner |
| L | Menu of radio stations: NAV1, NAV2, ADF, and the heading bug |
| 7, 8 | OBS of NAV1 or NAV2, or the heading bug: left, right |
| Backspace | Menu of the autopilot |
| Enter | Menu of the radio, to tell others what to do |
| Number keys, Escape | Choose from the menu that is open, close it |
| 9, V | HUD: color, velocity vector |
| U, M, H, K, J, N, hat of a joystick | Look to the front, back, left, right, up, down, or turn the camera around the aircraft |
| Mouse wheel | Zoom, each view has its own |
| Mouse, if a joystick is the stick | Gun turret |
| Pause | Pause |
| Escape | Pause and open the menu, once more ends the flight |
| Home | Fuel and weapons, when the aircraft stands on the ground |
| Ctrl | Quick configuration: graphics and HUD, for this flight only |
| Enter, after a crash | Start again |
| F12 | Write to the other players: Enter sends it, Escape doesn't. Shows who they are, too |

A game controller works like a joystick: left stick, right trigger for the throttle, right stick for the rudder, and D-pad as the hat.

Not in YSFLIGHT: Enter after a crash, the camera that circles around the wreck until then, and Shift+F2 for what F2 does there when it's pressed again. F11 toggles full screen, Shift+F11 the debug windows, and the mouse is free for these as long as the key left of 1 is held.
The last three only if `ctlassign.cfg` gives them no function.

# In a flight
- **Where is the enemy?** An arrow beside the HUD, in every view, points to the nearest one that your radar sees and says how far away it is. Up is ahead. A missile that comes at you has the arrow for itself, in red.
- **Did I hit?** Four white lines around the cross say so for a moment, in every view, and a red X that it's destroyed. A message says what it was.
- **You feel it** in a game controller, a joystick with motors or an Android phone: your gun, hits, how hard the wheels touch the ground, and the air before a stall. "Vibration" in the options, page "Game", turns it off.
- **Where am I?** "Map" in the menu of Escape shows you, the runways and whom your radar sees, and which runway is the best to land on from there. Before a flight "Map" below the start position shows all places to start from: click or tap on one, and once more where several are above each other. Drag it to look around, the wheel and "Zoom in" bring it nearer.
- **How was that landing?** You read it two seconds after the wheels have touched: how soft, how fast you sank, and if you bounced.
- **Your best** score of each game mode, field and mission, lap of each race and landing of each aircraft is kept. You read it on the page of the mode, and when you beat it.
- **Medals**: who wins a game mode, a mission or a landing practice can get bronze, silver or gold for the score, and the best one stays beside your best score. There are 500 points for the success, 100 for each aircraft and 50 for each target on the ground,
  and 100 for each one that you beat in a race. Who is fast gets up to 200 more. Then come home: a landing on a runway or a deck is worth up to 200, less for each bounce, and an aircraft without damage 100. You can still do that after the last enemy is gone,
  by "Go on flying". A landing of the autopilot has none of these points.

  | | Bronze | Silver | Gold | No points for the time after |
  |-|-|-|-|-|
  | Air combat | 600 | 800 | 1000 | 10 minutes |
  | Endurance | 800 | 1200 | 1600 | |
  | Intercept | 800 | 1200 | 1600 | 15 minutes |
  | Close air support | 700 | 950 | 1200 | 15 minutes |
  | Ground-to-air | 800 | 1100 | 1500 | 15 minutes |
  | Race | 600 | 800 | 1000 | |
  | Landing practice | 600 | 700 | 750 | |
  | Missions | 600 | 800 | 1000 | 20 minutes |
- **Damage** takes something away before it destroys the aircraft: the engine has less power, the tank leaks, elevator or ailerons do less, flaps are stuck, or the landing gear doesn't fold anymore. It depends on where you were hit, and red letters
  at the top say what it is. Enemies have the same, so who trails smoke may be on the way home. Only with [realistic flight](#realistic-flight).

# Realistic flight
"Realistic flight" in the options, page "Game", is on until you turn it off. It counts from the next flight on, also in missions and game modes. In a flight with others the one of the server counts for all.

What you will notice, and what to do about it:

- **Speed, climb and turns** are near those of the real aircraft, 87 of the 88 original ones have corrected numbers. Jet engines need some seconds to follow the throttle, afterburners
  empty the tanks in minutes, and a full aircraft with weapons is slow and lazy. High up engines have less thrust and burn less.
- **Stall and spin**: the cockpit shakes and rumbles when you pull too hard. Let go of the stick then. Who goes on may drop a wing and spin: push the stick forward and the rudder (Z, C) against the turn, or let go of all keys, and
  pull out when it flies again. Aircraft whose computers prevent that, like F-16 and A320, don't stall by the stick alone unless you pull them up until they stand still. "Shaking near a stall" on the same page turns off the shaking alone.
- **Propellers** pull to the left at take-off, strong ones a lot. Hold the right rudder pedal (C) as much as it needs until you are fast. In flight that is done for you.
- **Wind** is weaker near the ground, rough there and behind hills, and rises where it blows up a slope.
- **Helicopters** need power: a heavy one can't hover high up, but it can fly there. Don't cut the throttle high above the ground, keep half of what a hover needs to come down. When the HUD says `VORTEX RING` fly forward.
  Without fuel the air turns the rotor: keep the throttle down and some speed, and pull it up near the ground, once.
- **A Harrier** hovers only with little fuel: about 60% of it without any weapons, and 30% with those that it usually carries. With more it takes off as others do.

Computer pilots have the same physics as you. Many numbers are measured against published ones and are within 10% of them, others are guessed: [docs/realism.md](docs/realism.md) says how all of it works, which these are, and what
isn't as in reality. The corrected numbers and their sources are in [realism/aircraft](realism/aircraft/README.md), and the files of YSFLIGHT are never changed.

# Your files
Options, keys, your best results and flights that you save are in a directory of your own, never in that of YSFLIGHT:
- Windows: `%LOCALAPPDATA%\openysf`
- macOS and Linux: `$XDG_CONFIG_HOME/openysf` or `~/.config/openysf`

Or in the one that the environment variable `OPENYSF_CONFIG_DIR` says. The first time options come from `config/flight.cfg` and `config/option.cfg` of your YSFLIGHT files.

# Missions
"Open flight" in the main menu has the missions of YSFLIGHT and the flights that you have saved, with your best score and medal beside them. Before a mission begins you read what it is about: the briefing with its picture, what you have to do, your
aircraft, its weapons and fuel, where you begin, and the weather. Up and down scroll a long one, "Fly" begins it.

`open-ysf EscortMission.yfs` flies a mission: a file, or the name of one in `<assets>/mission`.
`-flyyfs EscortMission.yfs` does the same, as in YSFLIGHT. So do `-freeflight`, `-endurance` and
`-intercept`, `open-ysf --help` has their arguments.

# Replay
Every flight is recorded in memory. "Replay" in the menu after a flight shows it, but not while others play with you.
"Save replay" there keeps it as a file, `flights/<name>.replay` of [your files](#your-files), and "Open flight" in the main menu shows it again. Give that file to others who have the same scenery and aircraft.
While it is shown these keys do something else than in a flight:

| Key | Function |
|-----|----------|
| C, D | Play, pause |
| X, Z | Rewind, faster |
| V, B | Forward, faster |
| Home, End | To the beginning, to the end |
| F5 | See another aircraft |
| Escape | Back to the menu |

# Tests
```sh
cmake --build build -j
ctest --test-dir build -j10 # as many as your computer has cores

# only some of the unit tests
./build/bin/Debug/open-ysf-tests parser

# one file of the end-to-end tests
python3 tests/e2e/test_commands.py
```
- `tests/unit` tests the code without a window.
- `tests/e2e` starts the real game with a hidden window and controls it.

`ctest --test-dir build-web -j3` runs nearly all of them for the browser, in node and in a hidden Chrome. Install these first, and `cmake --build build-web`.

Both have their own made up data in `tests/fixtures`. Tests that need the original game files are skipped when the files are missing.

They need no display, but they do need Vulkan or Metal. On a Linux machine without a graphics card install `mesa-vulkan-drivers`, which draws by the CPU.

# Multiplayer
```sh
open-ysf --host --bind 0.0.0.0 --name Anna      # others can join you
open-ysf --join 192.168.0.5 --name Bob          # by your address
open-ysf --dedicated --bind 0.0.0.0             # a server without a window
```
`-server Anna SMALL_MAP`, `-client Bob 192.168.0.5` and `-netport 7915` of YSFLIGHT work too, such a server also needs `--bind` for others.
Or "Network play" in the main menu, where you choose your team and where to begin. "Players" in the menu of Escape lets others join the flight that you are in, also a mission or a game
mode: they come into your team. There you can send somebody away, too.

Without `--bind` only games on the same computer can join. It is for OpenYSF only, YSFLIGHT talks another language.
There is no encryption and no password, so play with people you know. [docs/network.md](docs/network.md) has the rest.

# Control the game from a script
`open-ysf --control` obeys commands from stdin, one per line, and prints one line of JSON for each. The log goes to stderr.
Simulated time only advances by the command `step`, so the same commands always give the same result.

- `--headless` hides the window and makes no sound
- `--size 640x480` is the size of the pictures of a headless game
- `--realistic 0` turns off [realistic flight](#realistic-flight), which these games begin with. A `--dedicated` server knows it too. All others have it in their options

```sh
$ ./build/bin/Debug/open-ysf --headless --control
load-scenery HAWAII
{"ok":true}
key down Q
{"ok":true}
step 120
{"ok":true,"time":2.0166666666666644}
screenshot hawaii.png
{"ok":true,"path":"hawaii.png","width":1028,"height":680}
fly
{"ok":false,"error":"unknown command 'fly', see `help`"}
```
`help` lists all the commands, and `python3 tools/openysf_client.py` prints them in a readable way.
The same file is a small Python client:

```python
from openysf_client import Game

with Game() as game:
    game.key("press", "G")
    game.step(60)
    print(game.state()["aircraft"][0]["controls"]["gear"])
```

# MCP server
`tools/mcp/server.py` is a [Model Context Protocol](https://modelcontextprotocol.io) server over stdio, that lets an AI assistant
start the game, fly it, and look at it. It needs Python 3.8 and nothing else.
Its tools are `start`, `stop`, `command`, `step`, `state`, `press_key` and `screenshot`.

Build the game, then add this to the configuration of the client (`.mcp.json`, `claude_desktop_config.json`, ...):
```json
{
  "mcpServers": {
    "openysf": {
      "command": "python3",
      "args": ["/path/to/OpenYSF/tools/mcp/server.py"],
      "env": {
        "OPENYSF_EXE": "/path/to/OpenYSF/build/bin/Debug/open-ysf",
        "OPENYSF_ASSETS_DIR": "/path/to/ysflight"
      }
    }
  }
}
```
Both variables are optional: the default is the build of this repo, and the files it was built with.

# What is different from YSFLIGHT
- YSFLIGHT was never looked into, only its files and its manual. So all that they don't say is a guess: how aircraft handle with "Realistic flight" turned off where the
  `.dat` files have no number for it, weapons, computer pilots, catapults and wires, the scores, distances and times of the game modes,
  colors of the HUD, effects, how loud sounds are, and what some menus have.
- With "Realistic flight" aircraft have other weights, engines, wings and speeds than in their `.dat` files, and can stall, spin and swing at take-off. Turn it off to fly by the original numbers.
- Multiplayer has its own protocol. OpenYSF and YSFLIGHT can't play with each other.
- Replays have files of their own format, which YSFLIGHT can't read.
- Instrument panels have a board behind their gauges where the files have none.
- No refuelling in the air, and no language but English.
- Mountains have finer shapes than in the files, coasts are bent, and there are forests, fields and villages that no file has. They are the same for
  everybody, and who touches a tree or a house crashes.
- Light, sky, clouds and shadows are made by code for any hour of the day. Some options of old graphics cards in `flight.cfg` do nothing.
- An aircraft that crashes stays where it hit the ground, a building or a tree. In water it sinks, without fire. One that is shot down burns on its way down.
- Paths in the `.lst` and `.dat` files must have the right case where the file system cares, as on Linux. Those of YSFLIGHT itself do.

"Known problems" in [AGENTS.md](AGENTS.md#known-problems) goes into details, and [docs/network.md](docs/network.md#what-isnt-there) has
what is missing in multiplayer.

## Never tried
The tests of this version ran on one Mac, and those of all but "Realistic flight" on Ubuntu 24.04 (arm64) in a virtual machine of it, with a hidden window, no sound and
simulated input. What they can't tell about:
- Windows. There is code for it, but this version was never compiled there
- Linux on a real computer, on x86-64 or with Wayland
- a visible window, full screen, and other graphics cards than that of an Apple computer. On Linux Mesa drew without any
- real joysticks and game controllers, and how their vibration and that of a phone feels
- how it sounds
- how "Realistic flight" feels: tests measured what aircraft do, but nobody has flown them by hand, seen the cockpit shake or heard the rumble before a stall. It was never built or tested on Linux either, only on the Mac
- the page in Firefox and on a real iPhone. It was tried in Chrome and in WebKit, which Safari uses, on a Mac
- multiplayer between two computers
- the same flight in YSFLIGHT and here, side by side

# License
TODO

I (mido3ds) do NOT own the name `ysflight` and do NOT claim ownership of any of `ysflight` assets.
But, I (mido3ds) own the source code in this repo (without the empbedded dnm/fld/srf/dat/stp files).

The letters of the menus are Roboto by Google, under the Apache License 2.0. It comes with ImGui.
