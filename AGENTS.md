# OpenYSF Agent Knowledge Base
Last updated: 2026-12-26

## Project Overview
OpenYSF is a YS Flight Simulator clone in C++: a static library with all the code (`src/`), a thin game executable and a test executable.
- Reads native YS formats: `.fld` (terrain), `.stp` (starts), `.dat` (params), `.dnm` (model), `.srf` (mesh), `.yfs` (missions)
- Implements full flight model (lift/drag/thrust/weight), CLA/STA animation, scenery hierarchy
- "Realistic flight" (on by default, `docs/realism.md`): corrected numbers of the aircraft and what no file says, stall, spin, wind, propellers, rotors. Off is the flight by the original numbers, to the last bit
- Stack: SDL 3 with SDL_GPU (Metal, Vulkan), or WebGL 2 in browsers by Emscripten + ImGui + ImPlot + FreeType + glm + mu (custom util lib)
- Main contributor: Mahmoud Adas.

## Golden Rule: Assets Are Read-Only
The `assets/` directory contains original YS Flight Simulator game files. **We must never modify these files.** All work is reverse-engineering: read the formats, parse the keys/values as they exist, and write code that interprets them correctly. We do NOT invent new DAT keys, FLD tokens, DNM blocks, or any other format terms — only implement support for what the actual files contain. If a key/value isn't in the shipped assets, we don't add it.

**Our own assets are allowed**: textures, models and other files that we add go to `art/`, never to `assets/`, each with its author, source and license in `art/README.md`. They are our own work or free to pass on (like CC0), and nothing in them
is copied from an original file. The simulation doesn't depend on them. The rules are in `docs/graphics.md`, "Our own assets".

`realism/aircraft/*.dat` are our own files with corrected values, laid over the original ones. They have only keys that original files have too, each number has its source beside it, and nothing in them is copied from an original file.

`maps/` has sceneries of our own, made by `tools/make_map.py` from free data of real places (`docs/maps.md`). They have only tokens that original files have too.

## Source Files

| File | Role |
|------|------|
| `src/main.cpp` | Arguments and the interactive loop, nothing else |
| `src/world.h` | `World`, `Events`, `Signals`, `SIM_DT`, `Collision`, and the declarations of all systems |
| `src/loop.cpp` | `game_init`, `game_free`, `sim_advance`, `render_frame`, frame timer |
| `src/window.cpp` | SDL and its window, which stays hidden when headless |
| `src/input.{h,cpp}` | `Input`, SDL events of keyboard, mouse and joysticks to `Events` |
| `src/control_assignment.cpp` | `config/ctlassign.cfg`, the default keys, and the tables of functions that keys and axes can have |
| `src/control.cpp` | `--control`: the commands that scripts and tests drive the game with |
| `src/debug_ui.cpp`, `src/imgui.h` | ImGui windows and helpers |
| `src/aircraft.h`, `src/aircraft.cpp` | `Aircraft`, `AircraftControls`, load from templates, spawn, reload, remove |
| `src/aircraft_controls.cpp` | User input to `AircraftControls`, travel of slow devices and turrets, what the aircraft doesn't have |
| `src/realism.{h,cpp}` | `aircraft_dat`: the `.dat` of an aircraft, with our numbers laid over it in a realistic flight |
| `realism/aircraft/` | These numbers, one file for each type. The README there says what may be in one |
| `src/aircraft_physics.cpp` | Engine, fuel, forces, torques, stall and spin, pull of propellers, ground contact |
| `src/propeller.{h,cpp}` | Thrust of the `REALPROP` engines |
| `src/aircraft_animation.cpp` | Mesh transformations by animation class (CLA/STA) |
| `src/audio.{h,cpp}` | Audio device, buffers and the mixer, knows nothing of the world. In a browser `page.js` mixes |
| `src/sounds.cpp` | All sounds of the world: loops of aircraft, and what the event lists say |
| `src/vibration.{h,cpp}` | `World::vibration`: what the user feels in the hands, by the motors of a joystick or by a phone |
| `src/aircraft_render.cpp` | Push aircraft to the canvas |
| `src/paint.{h,cpp}`, `src/shaders/paint.glsl` | Surface of aircraft, vehicles and ships: panels, dirt, soot, and the holes of damage |
| `src/round.{h,cpp}` | More triangles for what is round in an aircraft, only for the picture |
| `src/hud.{h,cpp}` | Which view has a HUD or a panel (`hud_shown`), standard and simple HUD, messages, menu, black-out |
| `src/hud_pen.{h,cpp}`, `src/stroke_font.h` | Lines, filled shapes and letters on the picture, on the glass of the HUD or on a panel |
| `src/cockpit.{h,cpp}` | What cockpit models lack, made by code: consoles, seats, stick, throttle, pedals, frame |
| `src/instrument_panel.{h,cpp}` | `INSTPANL`: `.ist` files, all the gauges, and a board behind them where the cockpit has none |
| `src/instruments.{h,cpp}` | `Instruments` of the player, `flight_data` (what gauges show, in kt and ft), receivers and their menu, warnings, strain by g |
| `src/nav.{h,cpp}` | VOR, NDB, ILS and DME: stations from ground objects, what a receiver shows |
| `src/radar.{h,cpp}` | What the radar sees and its picture |
| `src/ground_obj.{h,cpp}`, `src/ground_obj_animation.cpp` | Ground objects, all systems |
| `src/scenery.{h,cpp}` | `Scenery`, `scenery_surface_at`, load, place and draw fields |
| `src/collision.cpp` | Who touches whom to `World::collisions`, decks of ground objects, `world_segment_hit`, draw boxes |
| `src/collision_model.{h,cpp}` | Triangles of a collision model, do two of them touch on their way, segment against one |
| `src/damage.{h,cpp}` | Damage, crashes on the ground, wrecks, respawn |
| `src/effects.{h,cpp}` | Particles and trails: explosions, fire, smoke, vapor, contrails, tracers, smoke of tyres, dust, spray, landing lights |
| `src/weather.cpp` | The wind: by height, gusts, slopes (`wind_at`, `wind_around`, `wind_steady_at`), and `cloud_density_at` |
| `src/clouds.{h,cpp}`, `src/shaders/clouds*`, `cloud_*` | Pictures of clouds. `clouds.h` says where they are, for the simulation and the picture |
| `src/camera.{h,cpp}` | All views, projection, cached matrices |
| `src/sub_window.cpp` | Menu of the second picture in the corner, `render_frame` draws it |
| `src/airport.{h,cpp}` | `World::airports`: runways, their ILS, decks to land on, ways to taxi |
| `src/pilot.{h,cpp}` | Computer pilots: orders, and what they do first in each step |
| `src/pilot_flight.cpp` | How pilots fly: `pilot_steer`, `pilot_follow`, circles and lines |
| `src/pilot_runway.cpp`, `src/pilot_tasks.h` | Taxi, take off, approach, landing, terrain ahead |
| `src/pilot_combat.cpp` | Dogfight, ground attack, bombing, get out of the way of missiles, the ground and others |
| `src/pilot_helicopter.cpp` | All orders to a helicopter: take off, fly, stop, land, attack |
| `src/menu.{h,cpp}` | Which menu is open, and what gets the number keys |
| `src/pilot_menu.{h,cpp}` | Autopilot and radio menus |
| `src/shell.{h,cpp}` | The menus around a flight (`World::shell`): main menu, pause, result, files, network, from screen to screen, quick configuration |
| `src/shell_flight.cpp` | Screens to create flights and to refuel |
| `src/shell_options.cpp` | Screens of the options and of keys and joysticks, what the user reads for each function of `ctlassign.cfg` |
| `src/shell_map.cpp` | Screen of the map: where one is and can land, or where one can begin |
| `src/shell_briefing.cpp` | Screen before a mission: briefing and picture of the file, goals, aircraft, weather |
| `src/shell_ui.{h,cpp}` | The widgets of all these screens, their look and letters |
| `src/shell_hooks.{h,cpp}` | What the menus ask of missions, game modes, replays and the network, nothing else connects them |
| `src/flight_setup.{h,cpp}` | `FlightSetup`: what the user chooses before a flight, `flight_setup_begin` makes a world of it |
| `src/config.{h,cpp}` | The directory of the user: `settings.cfg`, and what `flight.cfg` and `option.cfg` say to somebody who has none yet |
| `src/modes.{h,cpp}` | Game modes: free flight, air combat, endurance, intercept, close air support, ground-to-air, race, landing practice |
| `src/race.{h,cpp}` | Course, gates, laps and times of the race sceneries, and the arrow beside the HUD that shows a way (`way_arrow_draw`) |
| `src/lesson.{h,cpp}` | Lessons for beginners, a game mode: first flight, landing, stall and spin, dogfight. Their steps, the rings, and what the message says now |
| `src/vehicle.{h,cpp}` | `World::vehicle`: a ground object that the user drives and aims, its view and HUD |
| `src/supply.{h,cpp}` | Who gets fuel and weapons where, the menu of HOME asks how much |
| `src/carrier.{h,cpp}` | Catapults and arrester wires |
| `src/helicopter.{h,cpp}` | Lift and turning of helicopters, and of Harriers that hover. `Rotor`: power, speed, vortex ring |
| `src/gunners.cpp` | Targets of turrets, those of aircraft and those on the ground |
| `src/traffic.cpp` | Aircraft that the scenery brings (`AOB`) |
| `src/mission.{h,cpp}` | `Mission`: read and write `.yfs` files, knows nothing of the world |
| `src/mission_run.cpp` | `World::mission`: place all of a mission, its crews, events, controller and goals, and make one of the flight as it is now |
| `src/flight_result.{h,cpp}` | `World::flight_result`: how the flight ended, kills, score and medal of missions and game modes. `MEDALS` has what each medal needs |
| `src/records.{h,cpp}` | `World::records`: best scores, medals, laps and landings of the user, `records.cfg` |
| `src/landing.{h,cpp}` | `World::landing`: how the player came down, and what he is told about it |
| `src/replay.{h,cpp}` | `World::replay`: records every flight in memory and shows it again |
| `src/replay_file.cpp` | `replay_save`, `replay_open`: `.replay` files, a format of our own |
| `src/network.{h,cpp}` | Multiplayer: the interface for all others, options, chat, names on the picture. Read `docs/network.md` first |
| `src/net_server.cpp`, `src/net_client.cpp`, `src/net_world.cpp` | Both sides, and what is between messages and the world |
| `src/net_codec.{h,cpp}`, `src/net_channel.{h,cpp}`, `src/net_socket.{h,cpp}` | Messages as bytes, reliable messages, UDP sockets, or in a browser the WebSocket of `page.js` |
| `src/net_launch.{h,cpp}` | `--host`, `--join`, `--dedicated` |
| `src/weapons.{h,cpp}` | What each weapon is like (`weapon_spec`), lock on, aim, fire, the keys |
| `src/loadout.cpp` | What aircraft and ground objects carry: `HRDPOINT`, `LOADWEPN`, `INIT*`, turrets, `AAA`, `SAM` and cannons |
| `src/projectiles.cpp` | How rounds, missiles, bombs and flares fly, seekers, fuses, what they hit, `aircraft_bomb_impact` |
| `src/weapons_render.cpp` | Models of weapons under the wings and in the air |
| `src/canvas.{h,cpp}` | Deferred draw lists and all draw calls, light of the frame (`canvas_atmosphere`), what is too small or out of sight |
| `src/shaders/` | All GLSL. `world.glsl` is what they share, `uniforms.h` what C++ tells them, `atmosphere.h` the air, for both |
| `tools/shaders/` | Compiles them while the game is built, to `shaders.gen.h` |
| `src/terrain.{h,cpp}`, `src/shaders/terrain.h` | Finer shape of the mountains, for the simulation and the picture |
| `src/shaders/land.glsl`, `land_texture.frag`, `patterns.glsl` | What the ground consists of, and the pictures of it, all by code |
| `src/land_map.{h,cpp}`, `src/shaders/land_map*` | Sea and flat land seen from above, with bent coasts, for the simulation and the picture |
| `src/shaders/water.glsl` | How seas, lakes and rivers look |
| `src/shaders/cockpit.glsl` | Sun and shadows inside of a cockpit |
| `src/nature.{h,cpp}`, `src/shaders/nature.h` | Where trees, fields and villages are, who touches them, and clearings, for the simulation and the picture |
| `src/nature_render.cpp`, `src/shaders/trees*`, `houses*`, `leaves_texture.frag` | Their shapes, and which of them are drawn |
| `src/facade.{h,cpp}`, `src/shaders/facade.glsl` | Windows, doors and gates on the walls of buildings, only for the picture |
| `src/corners.{h,cpp}`, `src/shaders/corners*` | How much less light of the sky comes to corners, below wings and to the foot of walls |
| `src/glow.{h,cpp}`, `src/shaders/glow_*`, `sprites_glow.frag` | Light around what shines |
| `src/sky.{h,cpp}` | Where the sun is, light of the sky (`sky_light`), and the tables that shaders take it from |
| `src/sprites.cpp` | Pictures of smoke and fire (`SPRITE_*`), of `misc/particle_tile.png` or made up |
| `src/model.{h,cpp}` | `.dnm` and `.srf` |
| `src/field.{h,cpp}` | `.fld` |
| `src/dat.{h,cpp}`, `src/stp.{h,cpp}`, `src/templates.{h,cpp}` | `.dat`, `.stp`, `.lst` |
| `src/parser.{h,cpp}` | Generic text parser (str, pos, line): accept/peek/expect/panic |
| `src/math.{h,cpp}`, `src/gpu.{h,cpp}` | Geometry and flight math, the layer over SDL_GPU |
| `src/gpu_webgl.cpp` | `gpu.h` by WebGL 2, in place of `gpu.cpp` in a browser build |
| `src/web.{h,cpp}` | Between the game and the page: begins it when all shaders are ready, and what `page.js` and `touch.js` call |
| `src/web/` | The page: `page.js` loads the game, saves, full screen, `?control` and `?fps`, `touch.js` the controls on a touch screen and the keyboard of a phone |
| `tools/web_serve.py` | Serves the page to phones in the same network, packed as far as the browser can read it. With `--game` it begins a dedicated server, and passes on packets between it and the pages |
| `tools/web_compress.js` | Packs the files of the page by Brotli and gzip, a step of the build |
| `src/assets_dir.{h,cpp}` | The only place that knows where the YSFLIGHT files and `maps/` are |
| `maps/`, `tools/make_map.py` | Our own sceneries of real places, and what makes them. Read `docs/maps.md` first |
| `src/memory.h` | `memory_reset_tmp()` and `arena_reset()`, which free, see Contracts |
| `src/settings.h`, `src/sysmon.h` | Settings and tuning constants, `DEF_SYSTEM` profiling |
| `tests/unit/`, `tests/e2e/`, `tests/fixtures/` | See Tests |
| `tests/realism/` | Published numbers of the real aircraft, that `test_assets_realism` measures ours against, see the README there |
| `tools/compare_flight.py` | Does another build fly as this one, to the last bit, and how long does a step take |
| `tools/openysf_client.py` | Python client of the control protocol |
| `tools/mcp/server.py` | MCP server over stdio, uses the client |

## Build System

```cmake
cmake_minimum_required(VERSION 3.24) → C++20
option: OPENYSF_PEDANTIC_BUILD (OFF)

Dependencies via CPM.cmake:
  - mu (github.com/mido3ds/mu) — custom utility lib (Arena, Vec, Map, string, file I/O, logging)
  - SDL3 (release-3.4.22)
  - glm (0.9.9.8), freetype (VER-2-13-2, all features disabled)
  - portable-file-dialogs (0.1.0)
  - imgui (v1.93.1), implot (v1.1)
  - glslang and SPIRV-Cross (vulkan-sdk-1.4.370.0), only for tools/shaders

Compile defs: OPENYSF_ASSETS_DIR, OPENYSF_REALISM_DIR, OPENYSF_FONT_FILE, OS_WINDOWS/LINUX/MACOS, COMPILER_{CLANG,GNU,MSVC}, DEBUG

Targets: open-ysf-lib (static, src/ without main.cpp), open-ysf, open-ysf-tests
New files in src/, tests/ and tests/unit/ are found by a glob, no need to edit CMakeLists.txt.

Build:
  cmake -S. -Bbuild                        # Debug with -O2, others by -DCMAKE_BUILD_TYPE=Release, in a directory of their own
  cmake --build build -j
  ./build/bin/Debug/open-ysf [--assets <dir>] [--headless [--size <w>x<h>]] [--control] [--realistic 0|1] [--host | --join <host> | --dedicated]
  ctest --test-dir build -j10              # as many as there are cores
```

For browsers `emcmake cmake -S. -Bbuild-web -DCMAKE_BUILD_TYPE=Release` makes `bin/Release/open-ysf.html` with the files of `OPENYSF_ASSETS_DIR` in it, never commit or publish
that directory. Later `cmake --build build-web` is enough. Files of `src/web` are copied by the build.

`-DOPENYSF_PEDANTIC_BUILD=ON` shows warnings of our own code, there should be none. Sanitizers, with the check of alignment off because of
the arena of mu (see Known problems), about 3 times slower:
```
FLAGS="-fsanitize=address,undefined -fno-sanitize=alignment -fno-omit-frame-pointer"
cmake -S. -Bbuild-san -DCMAKE_CXX_FLAGS="$FLAGS" -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_EXE_LINKER_FLAGS="$FLAGS" -DCMAKE_SHARED_LINKER_FLAGS="$FLAGS"
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest --test-dir build-san -j4
```
`e2e_test_start` fails there now and then, because the sanitizer keeps what was freed. `ASAN_OPTIONS=quarantine_size_mb=1` shows if it's only that.

The YSFLIGHT files are found by `--assets`, then the environment variable `OPENYSF_ASSETS_DIR`, then the
CMake option of the same name (default `<repo>/assets`). In code use `assets_path("aircraft")`, never a literal path.
`--realistic` is only for games that don't read the options of the user: `--dedicated`, and `--headless` and `--control` without `OPENYSF_CONFIG_DIR`. All others refuse it.

## Tests
- Unit: one suite is one `TEST_SUITE(test_something)` in `tests/unit/*.cpp` with `mu_test(condition)` checks. ctest runs
  every suite in its own process, and `open-ysf-tests <filter>` runs the ones that match. If one has exactly that name only this one runs, so
  `test_spin` isn't all of `test_spin_*`, `ctest -R` knows no such exception. All tests take one and a half minutes on 10 cores, and no suite more than 40 seconds.
  They are whole flights, so Debug is built with `-O2` (CMakeLists.txt), without it they take 7 times as long. A game that takes no screenshot draws nothing and starts in 0.15 seconds, so there is no other renderer for tests.
- **Realistic flight**: `TEST_SUITE` runs with it off, `TEST_SUITE_REALISTIC` with it on, and `TEST_SUITE_TWICE(name)` is two suites, `name` and `name_realistic`. `test_is_realistic` says which, `fixture_world_init()` gives it to the
  world, and who makes a `World` by himself has to do it. The harness of the end-to-end tests starts the game with `--realistic 0`, and the files of `E2E_TWICE` in CMakeLists.txt a second time with 1
  (`OPENYSF_REALISTIC=1`). A new test of flight, pilots or missions should run twice. `fixture_hold_pedals()` is a pilot who flies straight on in spite of his propeller.
- How a fight of computers ends depends on the last bit of a number, so on the compiler too. A test that needs a winner gives them more than one try, see `test_assets_winning.py`.
- `test_flight_before` has numbers of the flight before realistic flight was written. Never record them again and never let it run twice: when it fails, something has changed with the switch off.
  It has only made up aircraft. After a change of the flight model compare the original ones too, `<before>` is a build of the commit before the change:
  `tools/compare_flight.py record <before> a.json --realistic 0`, the same for the new build to `b.json`, then `compare a.json b.json`. Its files come from the original ones, so they are never committed.
  `tools/compare_flight.py time <open-ysf>` measures a step with 20 aircraft, use Release builds.
- `test_assets_realism_types` measures all types against `tests/realism/*.txt`, and prints how far each number is off. `OPENYSF_REALISM_TYPES=f15,p51` takes only these, and
  `OPENYSF_REALISM_DIR=<dir>` a copy of `realism/` with other numbers of ours. Never change a published number to make it pass.
- `test_realism` has the switch, files laid over others, engines, wind and propellers with `tests/fixtures/realism/`, `test_spin` stall and spin, `test_helicopter` rotors, and `test_assets_spin` spins all original aircraft.
- Debug builds check every index of a `mu::Vec` and end with SIGTRAP at a wrong one, `_LIBCPP_HARDENING_MODE` in CMakeLists.txt.
- `tests/fixtures.h` makes a `World` from `tests/fixtures/`, it needs no YSFLIGHT files, window or sound.
- A unit suite that needs the original files starts with `TEST_NEEDS_ASSETS()`, and is reported as skipped without them.
  If it runs the whole game it sets `world.headless = true` before `game_init()`.
- What a picture has to look like is in `tests/e2e/test_rendering.py`, which makes its models in a copy of the fixtures and
  compares averages with some tolerance. What is on the canvas is in `tests/unit/test_canvas.cpp`, which needs no window.
- End-to-end: one ctest test for each `tests/e2e/test_*.py`, `unittest` files that end with `harness.main()`. They start the
  real game with `harness.fixture_game()`, or with `harness.original_game()` which skips without the original files. Tests of the
  original files are in `test_assets_*.py`, because ctest can only report a whole file as skipped.
  A slow file gets shards by `E2E_SHARDS_<name>` in CMakeLists.txt and `harness.shard(items)`.
- `tests/fixtures/systems/` has an aircraft with every device and a part of every animation class, and a `ctlassign.cfg`.
  `test_systems.py` copies it over a copy of `tests/fixtures`, so that the others don't see it.
- `tests/fixtures/pilots/` has an airfield with an ILS, a ridge, a road, a ship and an air route. `tests/airfield.h` makes a world
  of it with aircraft in the air. A flight of minutes takes seconds, run `open-ysf-tests test_pilot` after any change of the flight
  model, and `test_assets_pilot` flies the original aircraft. `test_assets_pilot_all_take_off` lets all of them take off from 3 km.
- `tests/fixtures/` has the layout of a YSFLIGHT installation with a few made up files, `open-ysf --assets tests/fixtures` works.
  The text files are written by hand, `generate.py` writes the images and sounds.
- `tests/fixtures/instruments/` has radio stations, a scenery with them and an aircraft with a panel, `test_instruments.py` copies
  its `.lst` files into a copy of `tests/fixtures`.
- `tests/fixtures/nature/` has 24 km of open land with a runway, a road and a strip of coast, for `test_nature` of both kinds.
- `tests/fixtures/modes/` has a base with a race around it, a carrier, a fuel truck, a tank, a gun on wheels and a helicopter.
  `test_modes.py` plays every mode to its outcome, `test_assets_modes.py` begins them on the original sceneries.
- `test_maps` has the land and runways of `maps/`, which needs no YSFLIGHT files, and `test_assets_maps.py` flies there with them. The harness hides `maps/` from tests of the fixtures (`OPENYSF_MAPS_DIR`),
  or it would be the first scenery of the list and the default one.
- `tests/unit/test_network.cpp` has a server and clients in one process, `tests/e2e/test_network.py` one process for each, all on the
  loopback with any free port. A test never listens anywhere else.
- `tests/fixtures/weapons/` has a fighter, a bomber, a gunship and an anti-aircraft gun, `tests/weapons.h` puts them in an empty world.
  Guns on the ground and gunners fire by themselves when `iff` differs. `test_assets_weapons` fires all that the original files carry.
- `tests/fixtures/missions/all_tokens.yfs` has every keyword of missions, `tests/fixtures/mission/` is the directory that the game
  finds missions in. `test_assets_missions` flies all original ones for a minute, saves them and loads them again, and
  `test_assets_winning` lets the autopilot win two of them, and most of the duels.
- What is on the HUD is in `tests/unit/test_hud.cpp`: `canvas.hud_geoms.list_texts` and `list_lines`, no window needed.
- `tests/unit/test_fuzz.cpp` loads, flies and draws the fixtures with random mistakes in them, and `test_net_codec` and
  `test_network_survives_garbage` do that with packets. `OPENYSF_FUZZ=50` makes 50 times as many, `OPENYSF_FUZZ_SEED=2` others, and
  `OPENYSF_FUZZ_DIR=<assets>` takes a copy of the original files. Run them with sanitizers after a change of a parser:
  `OPENYSF_FUZZ=50 open-ysf-tests test_fuzz`. A crash leaves the files that made it in a temporary directory.
- `mu_assert()` does nothing in a Release build, but it does in tests.
- `ctest --test-dir build-web -j3` runs the suites that a browser build can have: most in node, those with pictures (`tests/web_run.py`) and some e2e files in a hidden Chrome.
  `OPENYSF_WEB=$PWD/build-web/bin/Release/open-ysf.html python3 tests/e2e/test_rendering.py` runs an e2e file there, by `tests/e2e/web_game.py`. With `OPENYSF_DEPTH=slow` it
  draws as browsers without `EXT_clip_control`. `test_web.py` has what only a page has: touch, saves, full screen, lost graphics, others to fly with. `test_web_serve.py` needs neither a browser nor a game.
  A page has `realism/` in it (`--embed-file` in CMakeLists.txt), and `?realistic=0` is `--realistic 0` for tests.
- Hidden Chrome refuses full screen and has no real fingers, so tests of these replace what the browser does. Try both on a phone after a change.
- Never commit an original file, or a part or a screenshot of one.

## Control protocol
```
printf 'spawn F-15C_EAGLE\nstep 60\nstate\nscreenshot a.png\n' | open-ysf --headless --control
```
- One command per line on stdin, one line of JSON on stdout: `{"ok":true,...}` or `{"ok":false,"error":"..."}`. Nothing else may
  print to stdout, the logger prints to stderr. The end of stdin ends the game.
- `help` lists everything. To add a command add an entry to `COMMANDS` in `src/control.cpp`, to make a value settable by tests
  add one to `PROPERTIES`, and to show a value add a `_put()` to `_cmd_state`.
- Only `step` advances time. `load-scenery`, `start`, `spawn` and `set` change the world at once, but models move to
  their new place in the next step, so step once before a `screenshot`.
- `key` and `mouse` push SDL events that `sys::events_collect` handles as if they were real, at the next `step`.
  `key press` counts as held for one frame. `joystick` moves a virtual joystick or game controller of SDL, real ones are
  ignored when the game is headless or controlled.
- `damage <index> <points>` damages an aircraft, `respawn <index>` begins again with a new one at its last start. `state` has
  `damage` of each aircraft: `taken`, `strength`, `destroyed`, `broken` (names of its broken parts) and `cause`.
- `set settings.realistic_flight 0` counts from the next `load-scenery` on, `realistic` of `state` is what this flight has. The first flight has begun before that, `--realistic 0` is for it.
  `state` has `buffet` (0 to 1, how much the air shakes it) and `propeller_speed` (parts of the full one) of each aircraft. `set settings.buffet_shake 0` keeps the picture still.
- `set wind` is the wind of the free air, 600 m above the ground and higher. In a realistic flight there is less of it below, with gusts, also when `environment.turbulence` is 0.
- `set settings.mid_air_collision`, `no_tail_strike`, `can_land_anywhere` and `overstress` are the rules of crashes,
  `set settings.collision 0` turns all of them off.
- `state` has `instruments`: what the player reads on the HUD and the panel, in kt, ft and nautical miles, the stations, messages and
  the radar. `message <text>` shows a line to the player. `menu` is the title and the rows of the menu that is open.
- `menu open <screen>`, `menu press <label>` and `menu set <label> <value>` use the menus, `menu` alone shows them: the screen, what went wrong (`error`), and kind,
  label, value, `enabled` and `focused` of each widget. A controlled game begins in a flight without them, and Escape opens the pause
  only after a script has opened one. `key` moves the focus as it does for a player, step twice before the next `menu`.
- Without the environment variable `OPENYSF_CONFIG_DIR` headless and controlled games neither read nor write files of the user. Tests
  set it to a temporary directory.
- `set settings.hud_always 1` shows the HUD from outside too, where the game begins. `hud_simple`, `instrument_panel`,
  `indicated_airspeed`, `blackout`, `gunsight` and `radar_altitude_min` are options of the manual.
- `remove-ground <index>` removes a ground object, to compare pictures with and without it.
- `net host port=0`, `net join 127.0.0.1:<port> name=<name>`, `net chat <text>`... play with others, `network` of `state` has the players and the
  chat. Two games of a test only hear each other when both `step`. `set network.loss`, `network.latency` and `network.jitter` make the
  network bad. `text <text>` types, for example a line of the chat after `key press F12`.
- `pilot <index> land name=<runway>` gives an order to the pilot of an aircraft, `help` has all of them, `pilot <index> none` ends it.
  `state` has `pilot` (task, phase, runway) of each aircraft. `runways` lists names to land at,
  `ground-objects` what there is to attack. `set aircraft.<index>.iff` (0 to 3) makes enemies of those that have another one.
- `select-weapon <index> <name>`, `load-weapon <index> <name> <count>` (`none` takes all off but the gun) and `fire <index> [name]` are for
  any aircraft. `state` has `weapons` of each one (selected, counts, locked, kills) and all `projectiles`.
- `load-mission <path or name>` flies a `.yfs` file, `restart-mission` begins it again, `save-mission <path>` writes the flight as it is
  now, `list missions` has the names. `state` has `mission` (time, and each goal with its state) and `result`.
- `replay start` shows the flight again from the beginning, `replay stop` goes on with it, `help` has the rest. While it's on, `step`
  moves the replay, and `state` is what it shows. `save-replay <path>` writes the recording to a file, `load-replay <path>` shows one.
- `mode <name> [<key>=<value>...]` begins a game mode with the next step, `mode none` ends it. `state` has `mode` (status, wave,
  opponents, base, race, `lesson`, `step` and `target` of a lesson) while it goes on, and `result` (outcome, reason, score, medal, points, kills) also after that. `damage` and `damage-ground`
  take who shot as their last argument: the index of an aircraft, or `vehicle`.
- `vehicle <index>` drives a ground object with the keys, `state` has `vehicle` then, and no player.
- `set settings.traffic 0` before `load-scenery` leaves out the aircraft of the scenery.
- `surface <x> <z>` tells what `scenery_surface_at` knows about a point.
- `environment.hour` (0 to 24, `environment.night 1` is midnight), `environment.visibility`, `environment.turbulence` and `environment.clouds` (coverage 0..1, bottom and top in
  metres) change light and weather, `settings.detail` (0 to 2), `settings.antialiasing` (samples), `settings.shadows`, `settings.fog` and
  `settings.light_dir` how it is drawn.
- `damage-ground <index> <points>` damages a ground object. `effects` of `state` counts the particles and points of trails that are
  visible, a picture is as before an explosion when both are 0 again.
- `frame-time <n>` draws n frames as fast as possible and returns the milliseconds of one, to compare before and after a change.
  Use a Release build, and the same `--size`.
- Screenshots have no debug windows, force vectors and world axis, `set settings.debug_ui 1` brings them back.

## Contracts between domains
- **Maps**: `sys::scenery_init()` lists those of `maps/` beside those of the user, whose names win, and nobody else has to know which is which. Paths in a `.lst` begin at the directory that its `scenery/` is in.
  A network game only compares the ground objects of a scenery, so a map whose land has changed gets another name.
- **Realistic flight**: `Settings::realistic_flight` is what the user wants, `World::is_realistic` what this flight has. Only `sys::scenery_update()` sets it, when a scenery is loaded, and a client takes it from the server. Physics and
  whoever has an aircraft read `Aircraft::is_realistic`, all else the one of the world. What is new in the flight model or in what pilots do asks for it, because with the switch off no number may change. The only exception is the level of opponents and wingmen, see Levels: below 5 they fly differently than before with the switch off too, and `compare_flight.py` shows it. The `.dat` of an aircraft comes from
  `aircraft_dat(template, is_realistic)` and never from `datmap_from_dat_file()`. If the value changes, aircraft that outlive the scenery are loaded again, keep their damage and stay the wrecks that they are. Behind the menus `_demo_update()` loads the scenery again when the user changes the switch, else the page "Loading" would show another aircraft than he gets.
  A number of our files needs a source, and one that has none is guessed and gets a `shortcut:` comment. Read `docs/realism.md` before you change anything of it.
- **Controls**: pilots (keyboard, AI, replay, tests) write `Aircraft::controls`, and only the `command` of slow devices
  (gear, flap, spoiler, variable wing, nozzle, reverser, bomb bay, doors) and of `Aircraft::turrets`. Physics, animation and
  HUD read `actual`. `aircraft_controls_advance` and `turret_advance` move `actual`.
- **Engine**: ask `aircraft_burner_is_lit()` for the flame, sound and lamps of the afterburner, not `controls.afterburner`: it lights some seconds later. `aircraft_fuel_rate()` is what the engine burns now, `aircraft_turning()` how fast an aircraft
  turns with what it carries, and `aircraft_breaking_speed()` what it breaks at. All of them know if the flight is realistic.
- **Pilots**: `pilot_command(aircraft, order)` lets a computer fly, `pilot_disengage` ends it. Who moves the stick of the player
  ends it too. Pilots only write `controls`, the commands of turrets and `weapons`, never the place or the speed of an aircraft.
  A new task has a case in `sys::pilots_update`, bends the path by `pilot_steer` or `pilot_follow`, and stays away from the ground.
  They have the same physics as the player. In a realistic flight they ask for 85% of the critical angle at most, hold the pedals against `forces.propeller_pull`, hold the tail wheel down as long as it steers, and
  come down to ships flatter. When one crashes change what the pilot does, never the physics or a mission.
  Helicopters take the same orders, but `pilot_fly_helicopter()` does all of them. It never writes a pitch or a bank, `helicopter_stick_for()` and `helicopter_throttle_for()` say which stick and throttle ask for what it wants.
  It stays 60 m above the ground, stops where wings would circle, and lands at any airport or deck. `LAND` on the ground means that it stays there, as for the others. `pilot_why_not()` knows who can't do what.
- **Missions**: `mission_start(world, mission)` begins one, it brings the scenery and all aircraft with the next `sim_load()`. The
  mission gives its orders by `pilot_command()`, and leaves a pilot alone who got another one. What it allows and loads is on
  the aircraft, so nobody has to ask it. It ends when anything else loads a scenery. `mission_from_world()` and `mission_save()`
  save a flight, with a mission or without: what is left of it, with everything where it is now. Ask `mission_why_not_saved()`
  before, a game mode with waves, a clock or gates has no place in a `.yfs` file. A free flight is saved without a title, so it
  gets no goal when it's loaded, and a flight in the air with the direction of flight as its attitude, see Starts.
- **Result**: `World::flight_result` is the only place that says how a flight ended, for missions and game modes. Who judges it calls
  `flight_finish(world, outcome, reason)` once, that tells the player and all others in a network game. The menus show it some seconds
  later. `flight_score()` adds the kills of both and `FlightResult::points`. Only kills of enemies count.
  Who has won still gets the points for landing and for no damage when he comes home later in the same aircraft (`comes_home`, `flight_landed()`), and score, medal and records follow. The outcome never changes again, and who has lost has only his kills.
  Medals need a line in `MEDALS` of `src/flight_result.cpp`, found by the name of the record. A free flight and the first flight have neither. A mission without goals is won when no enemy is
  left, and with `CANCONTI TRUE` who lost his aircraft gets another one. Without that any mission is lost with it,
  `mission_may_respawn(world)` knows.
- **Records**: `record_offer(world, name, value)` keeps what is better than before, and tells if it has beaten something. `FlightResult::record` is the name that a flight is kept under, who begins a mode or a mission sets it with the result.
  Scores and medals (`record_of_medal()`) are better when they are higher, all else when it's less. There were scores before there were medals and points for time and landing, so never take points away from what
  they were made of: old records stay in the file and have to stay beatable.
  Only `config_load()` opens the file, so a test that doesn't call it can't write to the user's own.
- **Landing**: only for the player who flies himself. It begins with the first touch after he was 10 m high, and is told 2 seconds after the last one. The words and their points are in `_grade()` of `src/landing.cpp`. Only landing practice and `flight_landed()` read it, all other missions and modes judge by their own rules.
- **Replay**: `replay_record` is the last system of a step. A replay puts the recorded state in the real aircraft and ground
  objects, so that everything draws and sounds as in a flight, runs no other system, and puts all back at the end. State that is
  visible and changes in a flight has to be in `ReplayAircraft` or `ReplayGroundObj`, or it stays as it is at the end. What isn't in
  the world anymore is added for the replay and removed after it, so indices of the end don't change. In a recording things are named
  by their ids. There is none while others play with this computer, their time goes on. The recording grows with the flight until
  `Replay::bytes_max`, a test that measures memory sets `replay.megabytes`.
  A file has all of it, by `_sync_*()` of `src/replay_file.cpp` that both write and read, with the numbers of `net_codec.h`. New state goes there too, and changes `REPLAY_VERSION`. Files from `REPLAY_VERSION_OLDEST` on are still read, so change what a number means only if the old ones stay right. Files come from others, so whatever is
  read is checked, and `memory_max` ends what grows too big. Behind a replay of a file is no flight (`Replay::is_of_file`), so it ends in the main menu. What the one who looks at it doesn't have, like an aircraft, is left out.
- **Formations**: wingmen take off beside their leader, and join in layers one above the other until they are near their places.
  Places bank with the leader, ask `pilot_formation_offset()` where one is.
  Pilots don't get out of the way of their own leader. In a fight everybody gets out of the way of everybody, `_avoid_collision()`.
  `FLY_OVER` passes over a place, `GO_TO` circles there.
- **Levels** of opponents and wingmen, 1 to 5, are `Pilot::skill`, from `PILOT_SKILL_MIN` to 1: how much of the allowed g one uses in a fight, and how much he has of the mistakes at the top of
  `src/pilot_combat.cpp`: where he aims, when he sees somebody behind him, a missile or a turn, and when he fires missiles. All other pilots have 1 and make none of them, to the last bit, so whatever
  gets worse with less skill is multiplied by `_lack()`. Nobody avoids the ground or others worse. Head-on who fires first wins, so nobody with less skill may do that sooner.
  After a change of these numbers let many levels fight, also head-on in a game mode, a single duel says nothing.
- **Game modes**: `mode_start(world, settings)` checks the settings and returns what is wrong. The next `sim_load` loads the scenery
  again and `sys::mode_load` places everybody. What only the loaded scenery shows, like no land for tanks or no base, ends the mode at
  once and is in `ModeRun::error`. `sys::mode_update` runs after all that damages, and only reads `World::damage_events`
  to count. The guns on the ground of the player's own team are silent, else a base wins without him. Whoever loads another scenery ends
  the mode. `World::mode` is for reading, `mode_start` with `World::mode.settings`
  tries again. Ground-to-air has nobody for escorts to fight with: they cover the bombers, nobody has to stop them
  (`Opponent::only_escorts`), and they leave when the bombers are gone.
- **Lessons** (`ModeKind::LESSON`, `LessonKind`): `src/lesson.cpp` has one instruction at a time. All four take turns, height and power from `_steer()` and `_power_to()`: lean for the direction, then the nose for the height, then the
  power for the speed. Who dives or is too low hears of the nose first. Each begins when something is off now and in a moment, and ends when it will be right in a moment, because one needs time to let go of a key (`LET_GO`). `_by()` names the key
  of the user, or the control of the touch screen, never write one in a text. `Lesson::outcome` ends one that isn't over by a landing or a crash. There is no score for one (`FlightResult::is_lesson`).
  `test_lesson_*` and `test_assets_lesson*` fly by nothing but these words, and log them. Run them after a change of the flight model or of a text. A new instruction needs a line in `_obey()` there.
  Slow hands make waves, so `Press` says how: ONCE for the nose, TAP to roll, HOLD where a tap is too weak. A jet rolls too fast for TAP, so with `Way::lean_each` it leans by the angle that is left, ONCE at a time. In this mode `_trim_follow()` holds
  the climb in turns too, because taps are too weak for that. One that gets through says nothing about others, so fly with all hands after a change: `OPENYSF_HANDS=0 open-ysf-tests test_assets_lesson_landing_realistic`, for each of the 8 suites.
  Of 32 hands at least 29 got to the end of each lesson, with realistic flight on and off. Those who don't are the slowest, with the shortest or longest taps, and most of them still fly around the runway after 15 minutes. Two or three more or less
  is chance, a single other tap changes the whole flight. A first flight with a jet needs quick hands: of the same 32 only 14 landed the TEST_PLANE.
- **Ground vehicles**: `Camera::aircraft` is null while `World::vehicle.id` isn't 0, so nobody may assume that there is a player.
  `vehicle_enter` and `vehicle_leave` are the only way in and out, gunners leave its turrets alone, and `vehicle_advance` moves it in
  place of its ground path. `vehicle_place(world, name, near)` adds one on dry, level and free land and gets in.
- **Carriers**: `CarrierGear` is what a ship has, `Aircraft::carrier_pull` what it does to an aircraft now. Full throttle without
  brakes on the catapult is a launch, with brakes the holdback bar keeps it there at any thrust, the hook goes down with the brake.
  `carrier_pull()` returns an acceleration, only the physics adds it. A computer for whom the deck is too short from where he stands
  is brought by `carrier_bring_to_take_off()` to a free catapult, or to the end of the runway of an island, one after the other.
  The catapult reaches `CATAPULT_SPEED` times the stall speed of the flaps as they are. In a realistic flight that is with the engines, so their thrust isn't added to it.
- **Supply**: `supply_offer(world, aircraft)` is the only rule about who can refuel where. `shell_update` takes `Events::supply` and opens the
  menu, which begins with `supply_usual` (`RELDCMND` of a mission) and gives the aircraft its loads by `supply_take`.
- **Helicopters**: `Aircraft::rotor.exists` is for `AIRCLASS HELICOPTER`. The throttle asks for a climb and the stick for a lean, so
  stall, lift and drag of wings don't apply to it. In a realistic flight that needs power, `helicopter_power_needed()`. What is missing slows down `Rotor::speed`, and `Rotor::ring` is how much of a vortex ring it's in. Others in a network game don't
  get the speed of the rotor, ask `aircraft_propeller_speed()`.
- **Race gates**: `GroundObj::race_gate_radius` isn't 0. One flies through them, so they have no collision model.
- **Ids**: `Aircraft::id` and `GroundObj::id` name one that may be gone, `world_find_aircraft` and `world_find_ground_obj` find it. Indices
  change when something is removed. A respawned aircraft has a new id, and orders about it follow.
- **Friend or foe**: `iff` of aircraft and ground objects, two are hostile when it differs. That goes for traffic and the radar too.
  A start with `IFF` makes the aircraft a member of that team until its next start, `Aircraft::own_iff` is the one that it goes back to.
- **Moving ground objects**: `sys::ground_objs_update` moves ships and vehicles along their ground path, and what stands on a deck
  goes with it. `Aircraft::deck_velocity` is that of the ground under the wheels.
- **Airports**: `World::airports` is made when a scenery is loaded. Decks move, so find a runway again
  (`runway_find`, `runway_find_nearest`, `runway_on_ground_obj`) for where it is now. Without an ILS the way down is 3 degrees, or steeper
  where hills are below it. `pilot_find_base` finds where a pilot can land.
- **Menus** of the receivers, autopilot, radio and sub window: one is open at a time, so whoever opens one calls `menus_close()`
  before. `menu_shown()` is what the HUD and `state` show, in every view. `events_collect` asks `menu_takes_digit()` and gives the
  digit to the menu as `Events::menu_digit` in place of the function of the key. The menu of the stations leaves out 7 and 8,
  which turn the OBS. Escape closes any of them.
- **Screens** (`shell.h`) aren't these menus: they cover the picture and stop the flight. A screen is a function that draws itself in
  each frame by the widgets of `shell_ui.h` and nothing else, so that keys, game controllers and scripts can use it. No two widgets of
  a screen have the same label. It changes `Shell::setup` or the settings at once, but what loads or ends a flight it puts to
  `Shell::request`, and `shell_update()` does that between two frames. Screens have no rules, they ask by `shell_hooks.h`.
  `Shell::error` stays on the screen until the next request or another screen. Where only text is above the footer `ui_scroll_by_arrows()` lets keys and game controllers scroll it.
- **Briefing**: "Open flight" shows the screen `briefing` for a `.yfs` file that has a title, goals or a text, and the next `ShellRequest::OPEN` flies it. "Fly again", `load-mission`, the command line and a free flight that the user has saved begin at once.
  `hook_mission_briefing()` says all that is on it, by the functions that `sys::mission_load()` uses too: `mission_goals()`, `mission_environment()` and `mission_player_load()`, which loads the aircraft as the mission will. So a new rule about
  how a mission begins belongs into these, or the page is wrong.
- **Map** (`src/shell_map.cpp`) is a screen too. Its land is made by `scenery_surface_at()`, for some milliseconds in each frame and coarse at first, so it shows what the simulation knows and needs no GPU. All else are lines and letters above it.
  Pixels that are known stay when it moves (`_land_move()`), and only squares that have changed go to the GPU. As long as a screen covers all of the picture (`shell_hides_picture()`) nothing of the world is drawn.
  It shows others only when `radar_sees()` them, and no starts of enemies. One picks a start by a click, and by the next click another one at the same place (`map_start_at()`). Scripts and keys use "Start position" above it.
- **Settings** of the user are the ones in the table of `config.cpp`. A new one needs a row there, a widget in `shell_options.cpp`, and
  one in `settings_from_ysflight_cfg()` if `flight.cfg` or `option.cfg` have it. One that is about what the user sees or feels, like `buffet_shake` and `vibration`, is his own in a network game too and doesn't
  belong into `NetEnvironment`. Nothing is ever written to the assets directory. What
  Ctrl changes in a flight is only for that one, `quick_settings_end()` takes it back.
- **Stick**: a joystick is where it is, the mouse leaves it where it moved it (`Input::elevator_by_mouse`, `aileron_by_mouse`),
  and after a key it goes back to the center.
- **Trim**: when the player lets go of the stick `_trim_follow()` moves `controls.trim` so that the aircraft goes on climbing or
  sinking as it does (`Aircraft::climb_held`), whatever its speed does. The keys and axes of the trim end that until the next start
  (`Aircraft::trims_itself`), and so does `set aircraft.trim`. Pilots and other aircraft don't have it. In a realistic flight it goes to the middle while the wings are stalled, else it would hold the spin, and
  asks for `aircraft_trim_aoa_max()` at most.
- **Capabilities**: `Aircraft::has` is what the `.dat` file says that the aircraft has. `aircraft_controls_limit` takes back
  the commands to the rest in every step, so pilots don't have to ask. It also keeps the gear down that the aircraft stands on.
- **Ground**: `scenery_surface_at(scenery, x, z)` gives height, normal, area (land or water) and region (runway,
  taxiway or airport). Nothing else may assume a flat ground at y=0. Aircraft use `world_surface_at(world, pos)`, which adds the
  decks of ships, bridges and islands (`CARRIER` in the `.dat`).
  `scenery_hides(scenery, from, to)` tells if ground is between two places. Whoever aims or seeks asks it: locks, missiles, gunners and `World::vehicle`. The radar doesn't, it's a map of all that flies.
- **Mountains** are finer than in the file: `terrain_height()` of `src/shaders/terrain.h` is the only place that knows their shape, C++ and
  GLSL both compile it. Heights at the corners of a cell stay as in the file. Cells that are flat, small (`TERRAIN_CELL_MIN`), have a
  hole, or that something of the scenery stands on (`_collect_kept`) stay as in the file at all. Missions don't count for that, because
  others may play in the same scenery without them: `scenery_raised_at()` moves what they place on a slope.
  Where a mountain stands in the sea its foot goes below 0, and of a cell with only one face the other half does. What of a refined cell is below
  0 isn't there: the picture cuts it off, and `scenery_surface_at` finds the ground at 0. Only a terrain at sea level has such feet.
- **Big maps**: what a frame takes must not grow with the map. `terrain_prepare_render()` goes down a tree of squares (`TerrainShape::squares`), so that many cells far away are one piece of 16 x 16 quads. The pictures of all heights and normals have
  at most `TEXELS_MAX` texels and no side above `TEXTURE_SIDE_MAX`, which is all that phones allow, and in a bigger map `TerrainWindow` has the fine ones around the camera, by pages that `sys::terrain_windows_move()` draws some of in each frame. Only what is drawn far away is coarser, the simulation has all quads everywhere.
  Of the land map only the runs of triangles in a square are drawn to it (`land_map_runs()`). `test_canvas_big_terrain`, `test_land_map_draws_what_is_near` and `test_land_map_terrain_window` count that, without a stopwatch.
  While a scenery is loaded lists that grow with it don't belong in `mu::memory::tmp()`, which keeps all that a vector was before it grew: a page never gives back what it needed once.
- **Coasts** are bent by `coast_bend()` of `src/shaders/terrain.h`, up to some hundred metres, but not within 20 m of anything that somebody has built,
  a start or a mountain, and little up to 700 m (`LandMap::Cell::bend`). What a mission places doesn't count (`Field::gobs_of_scenery`), others may not have it. `land_map_in_file(map, place)` tells where in the files is what one sees at a place, for
  C++ and `land_map.frag`. Whoever asks for land or water takes `scenery_surface_at`, never the polygons of the file:
  what one sees as water is water (`land_map_shows_water()`), also where a file has no `DEFAREA` (NAHA_AIRPORT) or an `AREA LAND` that goes out to the sea (HAWAII).
  It's asked in every step for everybody, so `LandMap::near` has the triangles around each place. `land_map_make()` makes it last, whoever changes `shapes` or `paved` after that has to make it again.
- **Trees and villages** are in no file, and as solid as they look: aircraft and `World::vehicle` crash into them (`DamageCause::TREE`, `HOUSE`), weapons,
  gunners and cameras don't see them. They follow only from the scenery and `Nature::clearings`, never from settings, so they are the same for everybody
  in a network game. `nature_chunk()` makes the trees of a square when somebody asks. Whoever puts something on the ground doesn't have to care:
  `sys::nature_update` clears the place of each new ground object and its path, `aircrafts_park` the way ahead of an aircraft. Anything else that needs room calls `nature_clear()`,
  and the network tells all others, so nobody hits a tree that somebody else doesn't see.
  `growth_at()` of `src/shaders/nature.h` is the only place that knows where forests and fields are, C++ and GLSL both compile it.
  What has to be open around airports, runways and starts is made by `_open_land_add()` of `src/land_map.cpp`, with bent edges, so no forest ends in a straight line.
- **Land map**: pictures at sea level that are land or water by their color (`Primitive2D::is_in_map`) aren't drawn, but become the map. `ground.frag` draws all
  flat land and water from it. `LandPictures` are five squares around the camera, each four times as wide as the one before. One that the camera has left by
  a step of its grid is drawn again over some frames, to a layer that nobody sees, and then both change places (`LandPictures::next`). So ask `Level::layer` for its layer, and a frame right after a move may still
  have the square of before. After a jump, in another scenery and for a screenshot all of them are drawn at once. All else, for example
  grass that lies on a runway, is still a picture on top, unless it's so big that it's rather the land around it (`built_max` in `land_map_make()`). A color is water by `is_water()` of `terrain.h`.
- **Rounder shapes**: `Mesh::round_buf` is only for the picture, `Mesh::vertices`, boxes and collision models stay those of the file. `model_load_round_to_gpu()` makes it when an aircraft is first drawn that big (`ROUND_MODEL_SIZE`), never at Detail Low.
  Who draws one as round has to draw its shadow by the same buffer (`mesh_opaque()`), or it throws one on itself.
- **Materials** follow from `CanvasMeshKind`: aircraft, guns and what can move by its `.dat` (`GroundObj::is_painted`) are painted, buildings are bare, the inside of a cockpit has neither. A ground object that is
  a big green shape (`GroundObj::is_hill`) is drawn as land, and one that is a tree gets the color of our trees. `Face::is_glass` is guessed
  by the color, see `meshes_find_glass()`, and `meshes_correct_glass()` has the names of the aircraft where that is wrong. `mirrored_by()` of `world.glsl` is what anything smooth adds to its own color. A wreck mirrors nothing.
- **Paint**: `canvas::Paint` is what a surface shows beside its colors. One for a whole aircraft goes to `canvas_add()`, and each mesh gets what that returns. Places in it are in the model at rest (`MeshVertex::at_rest`), so
  whatever is painted there moves with its mesh. `aircraft_load_paint()` finds them, and nothing of the simulation reads them. Holes follow from `Damage` alone, so everybody and a replay has the same,
  and a new aircraft none.
- **Windows**: `facade_is_building()` decides by the shape and the `.dat` which ground objects get some, never by the name. `Mesh::facade` is what `canvas_add_mesh()` draws in place of `Mesh::gpu_buf` unless
  Detail is Low: the same faces, and rectangles whose `MeshVertex::uv` counts cells (`FACADE_*` in `uniforms.h`). All other models leave `uv` at 0. The coarse model of a building has no windows and is drawn only at Low.
- **Corners**: `open_in_corner()` of `world.glsl` takes them off the light of the sky for all that asks `light_with()` or `light_on()`. Whatever else is drawn that isn't transparent
  has to be in `_corners_depth_draw()` too, or it hides nothing from what is near it, and has no corners itself.
- **Glow**: the alpha of the picture is 1 minus how much a pixel shines, so a shader that draws something solid writes 1. What shines writes less (`Facade`, `houses.frag`, the sun, `MeshLook::is_flame`), or is
  drawn a second time by `GpuBlend::GLOW` if it's transparent. `canvas_render_glow()` comes after both views, whatever must stay sharp is drawn after that.
- **Water** is level for the simulation. Waves are only in the light, move with `World::sim.time`, and are lower in lakes than in the sea. All water mirrors sky, sun and
  moon, whatever `GNDSPECULAR` and `SPEC` of the file say. It has no depth, and is drawn only where nothing else is, so what is below its surface shows as if it lay on
  it. Only a wreck is as faint there as `seen_through_water()` of `meshes.frag` says: `canvas_add_mesh()` gets its `water_y`, and draws it after the water.
- **Land**: `land_at()` says what a surface looks like: the color of the file, its slope and height decide between grass, dry grass, soil,
  sand, rock and snow. Pictures of files, and what `Primitive2D::is_land` or `TerrMesh::is_land` is false for (roads, runways, paint, buildings made of small cells), stay as they are.
  Its patterns repeat after a power of two of metres up to 16384, else they jump when `Frame::tile_origin` does.
- **Pictures**: `Picture2D`s lie flat on the ground, or on a terrain of the same height. They cover each other in the order of
  the file, and have no depth of their own, see `_pictures_prepare_render` before moving them.
- **Starts**: `aircraft_set_start()` puts it somewhere, and the next `sim_load()` does the rest: on its wheels (`should_be_parked`), or in
  the air trimmed for level flight and not faster than `MAXSPEED` (`should_be_trimmed`), because `INITSPED` is made for jets.
  In the air the attitude is where it flies to, `aircraft_begin_in_the_air()` adds the angle of attack, and the speed is through the
  air. Helicopters, and Harriers that are too slow for their wings, begin in a hover with that speed over the ground. A Harrier in a realistic flight has only as much fuel then as it can hover with, and begins
  on its wings if that isn't enough for a minute.
- **Wheels**: the origin of an aircraft isn't at its wheels. `aircraft_park(aircraft, ground)` puts it on them, `sim_load` does it
  for `should_be_parked`. `forces.ground` tells how strong all are pressed, and `aircraft_on_ground(aircraft)` if one is. The flight
  model survives any landing, `aircrafts_handle_crashes` decides that it was a crash. Who stands on them in a realistic flight has only the air from the front for his wings and tail, or a wind from the side would lift him.
- **Wind**: `World::wind` is that of the free air, and `wind_at(world, pos)` what there is at a place, with the turbulence. What flies must use that one, aircraft have it
  in `Aircraft::wind`, by `wind_around()`, which knows slopes and both halves of a wing too. `wind_steady_at()` has no gusts, for what is predicted (bombs, starts) and for smoke. In a realistic flight the wind is weaker below `WIND_FREE_HEIGHT`
  and makes gusts by itself, without it `wind_steady_at()` is `World::wind`. Clouds and gusts go with `World::wind`. `velocity` is over the ground, `aircraft_airspeed()` and
  `aircraft_angle_of_attack()` are to the air.
- **Damage**: only `aircraft_damage` and `ground_obj_damage` change `damage`. Both add to `World::damage_events` (hit, destroyed,
  wreck landed), and effects and sounds read that after each `sim_advance`. A destroyed aircraft stays in `World::aircrafts`,
  `aircraft_wreck_advance` moves it in place of the physics, and `aircraft_respawn` replaces it, loaded and on its wheels, so a
  frame may come before the next step. `Events::respawn` (Enter) does that to a destroyed player, also in a pause.
- **Broken parts**: in a realistic flight `aircraft_damage` breaks one `AircraftPart` for each quarter of the damage, the one nearest to the hit (`PARTS` in `src/damage.cpp`), a hard landing the gear first. `Damage::broken` has them, and
  whoever flies or shows something asks `damage_broke(damage, part)`. Without the switch it stays 0. Pilots don't ask, they take `aircraft_aoa_max()` and never `maneuver.pitch_input_max` for what the stick reaches, `aircraft_turning()` for how fast it
  rolls, and what they command to flaps and gear goes through `aircraft_controls_limit()`. In a network game the computer that flies the aircraft finds the parts from where the hit was, and tells all others by `NetAircraftState::broken`.
- **Wrecks**: `crash.wreck` says how far one is, and only `damage.cpp` moves it on. What is hit in the air `FLIES` on, burning, until it touches something. At the
  first touch of land, a tree, a house or a ground object it stops, nothing slides or bounces. In the air it then `FALLS` straight down (`aircraft_wreck_stop()`),
  to the ground beside a building, or to the roof if that is below its middle (`_roof_below()`). There it `LIES`, and falls over in place. In water it is `IN_WATER`
  and sinks until all of it is `WRECK_DEPTH` below the surface. There is no explosion and no fire in water, `damage_is_in_water()` tells effects and sounds.
  Every computer moves the wrecks of others by itself.
- **g limit**: `crash.load_max` and `load_min` are what the wings break at, `LOAD_BREAKS` times what `CATEGORY` allows. The stick
  can't ask for more than what is allowed, only a gust or a collision can. The speed that breaks it is a Mach number in a realistic flight, so it's another one at each altitude.
- **Weapons**: `src/weapons.h` is the whole interface. Who controls an aircraft sets `trigger`, `trigger_gun`, `trigger_smoke` and
  `selected` before `weapons_update`, which clears the triggers, or calls `aircraft_fire_weapon`. `aircraft_turret_aim` and
  `ground_obj_turret_aim` turn a turret and pull its trigger once it points there, call them in each step. Change what is loaded only by
  `aircraft_load_weapon` and `aircraft_unload_weapons`, because weight and drag go with it. The tests of the flight model take it off,
  the numbers of `.dat` files are of a clean aircraft.
- **Projectiles**: live in `World::projectiles`, find one by its id. What they do is in `World::weapon_events`. Nothing about weapons is
  random, and nothing may depend on the value of an id, so the same fight ends in the same way. What ground objects fire doesn't hurt
  their own team, what aircraft fire does. `world_segment_hit(world, from, to, ignored_aircraft, hit)` finds the first thing on the
  way in one step.
- **Enemy**: `radar_nearest_enemy()` is whom the arrow points to, by the same `radar_sees()` as the radar, but a missile that comes at the player goes first. Messages stay left of the arrow, `notes_right` in `src/hud.cpp`.
- **Hits**: `instruments_update()` finds what the weapons of the user hit in `World::damage_events` (`Instruments::hit_steps`, `kill_steps`), and tells each kill in a message, so nobody else says it again. A client has these events too, as soon as
  the server says so. `_hit_marker()` in `src/hud.cpp` draws them, in every view.
- **Messages**: `message_show(world, text)` is the only way to tell the player something: a line for some seconds, whatever he looks
  at, and `notice.wav`.
- **Navigation**: the ground object is the station: `VORRANGE`, `NDBRANGE` and `DISTMESR` of its `.dat`, `ILS` of its `.acp`. Bearings
  and courses are radians from true north, only OBS, heading bug and what gauges show are degrees from magnetic north, which is
  true - `MAGVAR`. `Instruments::stations` are indices in `World::ground_objs`, whoever removes one there calls
  `instruments_ground_obj_removed()`. Other lists of indices use `index_after_removal()`.
- **Instruments**: gauges, HUD and `state` take their numbers from `flight_data()`, and what they show of weapons from
  `weapons_shown()`, which reads `Aircraft::weapons`. `World::instruments` is only for the player.
  A panel on the picture (no `ISPNLPOS`), and one in an aircraft without a cockpit model, gets `InstrumentPanel::board`: a mesh around its gauges, drawn like the cockpit, so sun and night need nothing of their own.
  Only the big picture has it, because the sub window has no gauges. The gauges shine by themselves, only their rims are as bright as the cockpit.
- **Cockpits**: `Aircraft::cockpit` is what the model of the file lacks. `cockpit_make()` makes it for the first picture from inside, so nobody else pays for it, and nothing in the simulation may read it. It measures the model by rays from each eye
  (`COCKPITP`, `EXCAMERA` with `INSIDE`), and `_is_free()` leaves out what has no room, would hide a gauge from one of them or reach into the picture ahead. `CockpitKind` follows from `CATEGORY`, `AIRCLASS` and the mass, there is no list of names.
  `cockpit_part_place()` moves the parts by `Aircraft::controls`, which replays and other computers have too. `test_cockpit_original_views` looks at all original ones.
- **HUD**: draw with a `HudPen`, never with places on the canvas. 0 is the middle of its plane and 1 its upper edge, x is as long as y.
  In the cockpit the plane is the glass, so the pitch ladder, the velocity vector and the target are where they are outside.
  Lines are above all that is filled, unless `canvas_hud_layer_begin()` begins a new layer. What must be readable in front of others
  is a `pen_label()`, and warnings go to `_warnings()` in `src/hud.cpp`, side by side above the middle. Messages wrap in the space
  between the numbers at the left and the list of weapons, so whoever draws there says how far that goes.
- **step_start** of aircraft and ground objects is the pose when the step began, after loading. Collisions are searched on the
  way from there, so nothing is too fast for them, and moving something by hand between two steps is never a collision.
- **Simulation**: `sim_advance(world, dt)` runs whole steps of `SIM_DT`. Systems inside it use `SIM_DT`, never
  `loop_timer.delta_time`, and never draw, play sounds, or push to canvas or `TEXT_OVERLAY`. As long as `World::sim.paused`
  it only loads.
- **Loading**: `sim_load(world)` loads and removes what is marked, without simulated time. Every step starts with it. Add aircraft
  by `aircraft_add(world, template)`, because `World::aircrafts` may move and `Camera::aircraft` points into it.
- **Rendering**: `render_frame(world)` moves the camera and draws. `*_prepare_render` systems only read simulation state.
  Sizes come from `window_drawable_size(world)`, the window of a headless game has another size.
- **Poses**: a frame is drawn between the last two simulation steps. Whatever draws or follows an aircraft takes
  `aircraft_pose_shown(world, aircraft)`, not `Aircraft::translation`. In headless and controlled games both are the same.
- **Matrices**: things are drawn relative to the camera, by `canvas_around_camera()` or `canvas_projection_view_model()`. Never
  multiply `mats.projection_view` with a place in the world, floats are too coarse for that a few kilometres from the origin.
- **Shaders** are files of `src/shaders`: `<name>.vert` becomes `shaders::<NAME>_VERT`. Vertices have the attributes of the shader in
  their order without gaps, those named `instance_*` are one for each instance. What C++ gives them is a struct of `uniforms.h`, which both read.
  Slot 0 is always `Frame`, set once for each view by `_frame_uniforms_set()`. Places in them are around the camera, with the axes of the
  world. Whatever includes `world.glsl` needs the sky and the shadows, so bind textures by `_textures_use()`, and declare them by `TEXTURE(n)`.
- **Colors** of files are for the eye. A shader makes them `linear()` before it multiplies them with light, puts the air in front by
  `through_air()`, and `shown()` is the last thing it does. What shines by itself has exactly the color of the file, by `shining_through_air()`.
- **Depth** is `near / distance`, so 0 is infinitely far away, the greater one is in front, and a float is exact enough from a cockpit to
  the horizon. To draw something above what it lies on make its `gl_Position.z` a little greater, `gl_FragDepth` is slow.
  What is behind all else and has no depth (sky, flat ground, pictures on it) is drawn late, by `GpuDepth::BEHIND` with a viewport that is far away, so the GPU leaves out what nobody sees of it.
- **Light and weather**: `World::environment` has hour, visibility, turbulence and cloud layers. Missions and menus write it, and the hour
  doesn't go on in a flight. Ask `environment_is_night()`, it's day from about 6 to 18.
  `canvas_atmosphere()` makes `Canvas::atmosphere` of it, which is what drawing reads: `light_dir` is the sun, or the moon at night. There
  is more sun and less light of the sky high up, so it has both for the ground and for the camera, and `light_on()` mixes them.
- **Clouds** are volumes: `cloud_cover_at()` and `cloud_depth()` of `src/shaders/clouds.h` are the only place that knows where one is, C++ and GLSL both compile it,
  and only the picture adds billows. A layer up to `CLOUDS_OVERCAST` has holes. They stand still in a space that goes with the wind and repeats after `CLOUDS_PERIOD`.
  At most `CLOUD_LAYERS_MAX` layers are drawn. For each view `clouds.frag` draws them alone, with their distance, before anything else. Whatever is drawn after that
  asks `clouds_before(place)` for what of them is in front of it, which `through_air()` does, so nothing has to be sorted. `Atmosphere::sunlight` and `ambient`
  are those of a clear sky, `sun_through_clouds()` and `ambient_at()` say what of them arrives at a place.
- **Shadows**: `canvas_shadows_place()` puts four squares of growing size around the camera, seen from the sun. What throws a shadow is added
  with those that `canvas_shadow_cascades()` finds for it, also when it's out of sight itself, but not when its shadow can't be in the picture either.
  `light_on()` reads them, for everything but the inside of the cockpit. That has a picture of its own, `Canvas::cockpit_shadow`, from Detail Medium on: all of `list_cockpit` throws shadows there but a panel that lies on
  the picture (`CanvasMeshKind::PANEL`), and only `cockpit.glsl` reads it.
- **Effects**: `effects_update` is the last system of a step. It reads what happened, `World::damage_events` and
  `World::weapon_events` with the time of this step, and what is there: `World::projectiles`, `AircraftWeapons::smoke_on`, damage,
  forces. Nothing calls effects, and nothing in the simulation reads them. Particles and points of trails are never moved, their
  place follows from their age. Both have a fixed budget, the new ones replace the old ones. Whatever leaves a trail keeps the
  serial of its end and gives it to `effects_trail()` in each step.
  What tyres, rotors and wings stir up near the ground (`_aircraft_wheels()`, `_aircraft_wash()`) follows only from places, speeds, the engine and `forces.ground`, because others in a network game and replays have
  no more. It's off at Detail Low. `AircraftEffects::wheel_speeds` is how fast tyres turn, and is unknown after a jump. `scenery_look_at()` is the color of the ground in the file, and if somebody has built it: only for the picture, the simulation never asks it.
- **Sprites**: smoke and fire are quads around the camera (`canvas::Sprite`), and `canvas_render_transparent` sorts them
  together with the transparent faces of models. `glow` 1 only adds light, 0 covers what is behind and is lit by the sun.
- **GPU**: only `gpu.h` talks to SDL_GPU. A pipeline is described where it's used, `gpu_pipeline_use()` keeps those that were made.
  What is drawn once and stays (`_view_begin`) needs a `gpu_frame_split()` after it. Vertices of one frame go by `gpu_stream()`, and nobody waits for the GPU but `gpu_wait()`. Without a device buffers and textures are empty, and
  the simulation runs. A debug build panics at any mistake that SDL finds. Nothing is culled but the back of refined terrains (`GpuPipeline::culls_back`), some shipped models are open. A shader
  always gets a texture, `Canvas::white_texture` if there is none. A fragment shader has one `discard`, before all that takes time and in no loop, or the GPU calculates what is hidden too.
- **WebGL**: `gpu.h` means the same in both files: the first row of a picture is the upper one, depth goes from 0 to 1. `tools/shaders` changes the GLSL for that. Nothing in a frame may ask
  WebGL for something (`getParameter`, `getError`), the page stands still until the GPU has caught up, and sound cracks. All corners of a triangle have the same `flat` values, and
  the first corner gives them. Shaders that belong together are in `PROGRAMS` of `web.cpp`, else the first picture with them comes late and a test fails.
  Without `EXT_clip_control` (Firefox, for one) shaders write `gl_FragDepth`, so all that is hidden is shaded in full, and the order of drawing doesn't help. Measure with `OPENYSF_DEPTH=slow` (`?depth=slow`) too, and never call something fast enough for a phone by its time on another computer:
  compare it with HAWAII there.
- **Page**: the browser calls the game for each picture, so nothing may wait or loop until something happens. There are no threads and no `--dedicated`. A page only joins the server that it's from (`CAN_HOST` in `src/shell.cpp`), see `docs/network.md`. `game_free()` never runs, so what has to be
  kept is saved before, by `web_hidden()` too. `/config` is what the browser keeps, all other files are only in memory.
  Two pages may be open at once: `saves_load()` only deletes what this one has seen.
  "Download" and "Upload" of the screen "Open flight" (`web_file_download()`, `web_file_upload()`) are the only way for a file out of the browser and into it. An upload never replaces a file.
- **Touch**: buttons of `index.html` have the name of a function of `ctlassign.cfg` (`data-function`), or a key that nobody can change (`data-key`). They call
  `input_function_press()` and `input_function_axis()`, which work beside the assigned keys. `input_release_all()` lets go of them. A control that gets hidden lets go before that. What they show comes from `web_state()`. `Input::uses_touch` leaves the
  mouse free, and the mouse that browsers make of fingers is only for the menus. Menus scroll by a dragged finger, but a slider or a field to type in keeps it (`ShellUi::finger`).
- **Input**: `sys::events_collect` only reads the SDL event queue, never `SDL_GetKeyboardState()`, `SDL_GetMouseState()` and
  friends, otherwise scripts can't control it. It never compares a key to do something in the game: that is a function in
  `BUTTON_FUNCTIONS` or `AXIS_FUNCTIONS`. To implement one that has no event yet, add a member to `Events` and put it there,
  its kind says who clears it. Don't use F11 and the key left of 1 only for debugging without `_key_is_assigned`.
- **Meshes**: the function given to `meshes_foreach` returns false to skip the children of a mesh, the other meshes go on.
- **Events**: levels (`stick_left`) are set as long as the key is pressed. One-shots (`brake`) stay set until the first
  simulation step or the camera handles them, so anybody who reads them must do it in that phase.
- **Units**: metres, seconds, radians, kilograms, newtons and watts. `parser_accept_unit` converts the units of files to them.
- **Axes**: x is right (east), y is down, z is front (north), right-handed. Files have y up: whoever reads a file negates y of
  everything, including heights of terrains, `COCKPITP` and `EXCAMERA`, and nobody does it later.
- **Rotations**: a positive body rotation around x lifts the nose, around y turns it right, around z lowers the right wing.
  Files write heading (counterclockwise from above), pitch (nose up), bank (right wing up), and apply bank first.
  `transformation_matrix(translation, rotation)` is the only place that knows it.
- **Memory**: `mu::memory::tmp()` and the arena of the canvas are freed after each frame, so nothing may keep what it got from
  them. Reset them by `memory_reset_tmp()` and `arena_reset()`, because `mu::memory::reset_tmp()` and `arena = {}` leak.
- **Sound**: only `sounds.cpp` plays something, once after each `sim_advance`, and it only reads. To add a sound for something that
  happens read an event list there, for something that goes on add a loop to the list of the frame: it ends when it isn't in the list
  anymore, so nobody has to stop it. The rumble before a stall and in a vortex ring follows from `forces.buffet`. There may be no audio device or no file in `sound/`, then everything else works.
  Nothing is heard behind the main menu (`shell_shows_demo()`).
  In a browser `audio_device_update()` tells the page once for each picture which voices there are, and `Module.sound_update()` of `page.js` lets the browser play and mix them in its own thread. So whatever changes how a voice sounds
  has to be done in both. `audio_mix()` is only for tests there.
- **Vibration**: `sys::vibration_update()` runs where `sounds_update()` does, and only reads too: event lists for what happens once (`_kick()`), the aircraft of the player for what goes on. Everything there is about `user_id()`, the aircraft or vehicle
  of the user. A test reads `World::vibration.strength`, or `vibration` of `state`. Motors and phones end by themselves a moment after the last call, so nothing has to stop them but `web_hidden()`.
  SDL shakes game controllers in a browser too, `Module.vibrate` of `page.js` is only for phones, and only when fingers fly.
- **Network**: whoever flies an aircraft simulates it, the server does all the rest and decides what weapons hit. `Aircraft::is_remote`
  is flown by another computer: only `net_aircraft_advance` moves it, and pilots, gunners and crashes leave it alone. `net_may_damage`
  is asked by `aircraft_damage` and `ground_obj_damage`, so callers don't have to. Nobody has to tell the network anything: after each
  `sim_advance` it looks for new or removed aircraft, reads the event lists, and compares weather, rules and loadouts. What others say
  happens at the start of a step. New rules that all must share go to `NetEnvironment`, and `NET_VERSION` changes with every message. Only `World::is_realistic` is in `WELCOME` instead, because it changes with the scenery and never in a flight.
  Whatever arrives is hostile until `net_sync` and the server have checked it, never use a name from there as a path.
  `net_message_show` is `message_show` for all players. Missions and game modes run only at the server, a client sees their aircraft and
  ground objects, messages and the outcome. `World::settings` of a client are the rules of the server, `net_settings_of_user()` are his own,
  and only these may be saved.
- **Views**: `Camera::aircraft` is the player and nothing else, `camera_viewed_aircraft()` is what the picture is about, and
  `camera_shows_hud()` and `camera_eye_in_cockpit()` say what belongs in it. Never compare `Camera::mode` for that. Everything
  that `*_prepare_render` does may happen twice in a frame, the second time with the camera of the sub window in `World::camera`.
  When the player crashes `_crash_view_update()` changes to `FixedAngle` and turns it, until the user chooses another view. After a respawn the view of before is back.
- **Files of the user**: a malformed one logs a warning and is skipped, at most the object that needs it is missing. Read them by
  `file_read()`, `parser_from_file()` and `dir_files()` inside `parser_try()`, because `mu::file_content_str()` and
  `mu::dir_list_files_with()` end the program when they can't read something. Numbers may be anything that a float can be: physics stops an
  aircraft whose place isn't finite (`Aircraft::is_lost`), and a loop that counts by a number of a file needs an end.
  `assets_missing_message()` lists the few files that the program can't start without.

## Architecture
**Single World struct + free-function systems** (`sys::name(World&)`) with `DEF_SYSTEM` macro for SysMon profiling:

```
struct World {
  bool headless, ivec2 headless_size
  bool controlled                          // by control_loop()
  SDL_Window*

  ImGuiWindowLogger (arena-backed log buffer)
  mu::Str imgui_ini_file_path
  mu::Vec<mu::Str> text_overlay_list     // TEXT_OVERLAY() macro

  LoopTimer                                // real delta_time, frame pacing
  sim { time }                             // simulated seconds
  bool is_realistic                        // of this flight, see Contracts

  // Template maps (loaded from *.lst files in assets/)
  mu::Map<Str, AircraftTemplate>           // from air*.lst (dat, dnm, collision, cockpit)
  mu::Map<Str, SceneryTemplate>           // from sce*.lst (fld, stp, yfs)
  mu::Map<Str, GroundObjTemplate>         // from gro*.lst (dat, main .srf or .dnm)

  AudioDevice
  mu::Map<Str, AudioBuffer>               // "engine2" → AudioBuffer

  Input                                    // ControlAssignment, joysticks, stick sensitivity
  Vibration                                // what the user feels now
  mu::Vec<Aircraft>                        // active aircraft instances
  mu::Vec<GroundObj>                       // active ground objects
  Scenery scenery                          // current loaded scenery
  Airports airports                        // runways, their ILS, decks, ways to taxi
  mu::Vec<Projectile> projectiles          // rounds, missiles, bombs and flares in the air
  mu::Vec<Collision> collisions            // of the last simulation step
  mu::Vec<DamageEvent> damage_events       // read them after each sim_advance
  mu::Vec<WeaponEvent> weapon_events       // same
  Effects effects                          // particles and points of trails, in rings

  Camera                                   // see Camera System
  SubWindow { is_open, menu_is_open, Camera, Events }
  PerspectiveProjection                    // near=0.01, no far plane, fovy=45°, center (SCRNCNTR), magnification
  CachedMatrices                           // view, proj, view·proj + inverses

  Signals                                  // quit, wnd_configs_changed, scenery_loaded
  Events                                   // input (keyboard/mouse/scripts)
  Instruments                              // stations, OBS, warnings, messages of the player
  MissionRun mission                       // the .yfs file that is flown, and how far it is
  ModeRun mode                             // the game mode that goes on, if any
  Vehicle vehicle                          // that the user drives in place of an aircraft
  Network network                          // multiplayer
  FlightResult flight_result
  Records records                          // best scores, laps and landings of all flights
  Landing landing                          // of the player
  Replay replay                            // recording of this flight
  Shell shell                              // menus around the flight
  Settings                                 // fullscreen, fps limit, rendering options
  Environment { hour, visibility, clouds, turbulence }, vec3 wind

  Canvas                                   // deferred render command buffer (arena-allocated)
  mu::Str screenshot_path                  // render_frame saves the frame there
  SysMon                                   // per-system latency profiling
}
```

### Key Data Types

```
AircraftTemplate {                        // from air*.lst
  Str short_name, dat, dnm, collision, cockpit, coarse
}

SceneryTemplate {                         // from sce*.lst
  Str name, fld, stp, yfs
  bool is_airrace
}

GroundObjTemplate {                       // from gro*.lst
  Str short_name, dat, main, coll_srf, cockpit_srf, coarse_srf
}

Model { mu::Vec<Mesh> meshes }           // DNM: hierarchical mesh tree
Mesh {                                    // SRF/DNM mesh node
  FieldID id, AnimationClass animation_type
  mu::Vec<glm::vec3> vertices
  mu::Vec<Face> faces
  mu::Vec<uint64_t> gfs, zls, zzs
  mu::Vec<Mesh> children
  mu::Vec<AnimationState> animation_states  // STA array
  AnimationState initial_state              // POS
  GpuBuf gpu_buf                          // MeshVertex[], opaque faces first
  size_t num_opaque_vertices; mu::Vec<TransparentFace> transparent_faces
  glm::vec3 cnt, translation, rotation; bool visible
}

Face { mu::Vec<uint32_t> vertices_ids; vec4 color; vec3 center, normal
  bool bright                             // B: shines, night doesn't change it
  FaceTwin twin                           // another face at the same place: seen from one side only, or not drawn
}

TerrMesh {                                // Terrain mesh from .fld
  Str name, tag; FieldID id; vec2 scale
  Vec<Vec<float>> nodes_height            // [z][x] height grid
  Vec<Vec<Block>> blocks                  // RIGHT/LEFT orientation + 2 face colors
  Gradient { enabled, bottom_y/top_y, colors }
  vec4 top/bottom/right/left_side_color, vec3 translation/rotation
}

Picture2D {                               // 2D primitives on ground
  mu::Vec<Primitive2D> primitives         // POINTS/LINES/TRIANGLES/QUAD_STRIPS/GRADATION/APPROACH_LIGHTS...
  vec3 translation, rotation
}

Field {                                   // recursive FLD node
  FieldID id, AreaKind default_area
  vec3 ground_color, sky_color
  mu::Vec<TerrMesh> terr_meshes
  mu::Vec<Picture2D> pictures
  mu::Vec<FieldRegion> regions            // runway/viewpoint (min/max in XZ)
  mu::Vec<Field> subfields
  mu::Vec<Mesh> meshes
  mu::Vec<GroundObjSpawn> gobs            // GOB, and those of the .yfs file in the root
  mu::Vec<FieldGroundPath> ground_paths   // PST: coasts and lakes (area), taxiways, ways of ships and vehicles
  mu::Vec<AirRoute> air_routes            // AIRROUTE
  mu::Vec<AircraftSpawn> aircraft_spawns  // AOB, traffic
  base_elevation, magnetic_variation, version, title, can_resume  // of the root only
  mat4 transformation; vec3 translation/rotation
}

FieldID: NONE=0, RUNWAY=1, TAXIWAY=2, AIRPORT_AREA=4,
         ENEMY_TANK_GENERATOR=6, FRIENDLY_TANK_GENERATOR=7,
         TOWER=10, FIX=11 (of air routes), VIEW_POINT=20

Aircraft {                                // per-instance
  bool is_realistic
  AircraftTemplate; Model; cockpit_model; coarse_model; DATMap
  AABB initial_aabb, current_aabb
  vec3 translation; quat orientation; vec3 angular_velocity
  vec3 acceleration, velocity, wind
  float wing_area, half_span, friction_coeff, brake_coeff
  landing_gear { wheels[5], loads[5], rest_height, rest_pitch, mass_center, ... }
  AircraftControls controls                // throttle, stick, trim, brake, slow devices, doors, lights
  has, flap_positions, Turret turrets[]    // what the .dat file says about them
  cl_consts, cd_consts, maneuver           // from the REF*, C*MAN*, C*STAB and MXIPT* keys
  Engine { kind, speed_percent, burner, thrust_mili, thrust_abrn, propeller_power, full_power_altitude, propellers, nozzle_dirs, fuel_mili, ... }
  mass { clean, load, fuel }, forces { thrust, airlift, drag, weight, side, ground, buffet, propeller_pull, propeller_roll }
  Rotor rotor                              // of a helicopter
  excameras, InstrumentPanel panel, cockpit_pos, cockpit_angles, screen_center
  collision_model, Damage damage, crash, StartInfo start
  step_start                               // pose before the last step, for collisions and aircraft_pose_shown()
}

Scenery { SceneryTemplate; Field root_fld; Vec<StartInfo>; SceneryGround ground; LandMap land_map; Nature nature }

GroundObj { GroundObjTemplate; Model; DATMap
  AABB initial/current; vec3 translation; LocalEulerAngles angles
  float speed; bool visible
  NavAid nav_aid                          // what it sends to receivers
  GroundObjSpawn spawn                    // tag, iff, path_tag... of the scenery
}
```

## Main Loop
```
loop_timer_update       real time since the last frame, at most 0.25 s
events_collect          SDL events to Events, or to the screen that is open
shell_update            what the menus asked for: begin, end or pause a flight
sim_advance(dt)         0..n steps of SIM_DT (1/60 s), each one:
  replay_advance          in a replay this and nothing else
  network_receive         what other computers say
  sim_load
    scenery_update        load, place fields, fire `scenery_loaded`
    aircrafts_load        start positions, reload, remove
    ground_objs_load      spawn from Field.gobs, reload, remove
    mission_load          aircraft, loads and weather of a new mission
    airports_load         runways of a new scenery, its traffic
    mode_load             everybody that a new game mode brings
    aircrafts_park        put aircraft on their wheels, on the ground or a deck
    nature_update         no trees where something new stands, forget those that nobody has needed for long
  collisions_begin_step   remember where everything is, in step_start
  mission_update          orders to pilots, events, controller, goals
  aircrafts_update        user controls, menus, pilots, gunners, physics, animation
  vehicle_update          keys of the user to World::vehicle
  ground_objs_update      move ships and vehicles, and who stands on them
  models_handle_collision who touched whom to World::collisions, or a tree or a house, damage
  aircrafts_handle_crashes damage by the ground
  landing_update          how the player came down
  projectiles_update      missiles, rounds and bombs fly and hit
  weapons_update          lock on, fire what the triggers want
  mode_update             rules of the game mode: waves, gates, who has won
  instruments_update      keys of receivers, menu, radar and HUD, strain by g, warnings, old messages
  effects_update          smoke, fire and trails of all that happened, after everybody else
  replay_record           what a replay needs, every third step
network_update          tell them what happened
render_frame
  projection_update, camera_update, cached_matrices_recalc
  scenery/nature/aircrafts/ground_objs/collisions/effects _prepare_render, canvas_render_*
  the same again from cached_matrices_recalc on for the sub window, if it's open
  hud, network and bomb sight _prepare_render, above both pictures
  imgui windows and shell_draw, swap, reset tmp memory
sounds_update           loops and events to the mixer, as they are heard at the camera
vibration_update        same, to what the user holds
```
With `--control` the loop is `control_loop()`, and `step` does the same for each of its frames, but draws only if the window is visible.

## Domain Vocabulary
| Term | Meaning |
|------|---------|
| **Field** | Recursive terrain node (translation/rotation, ID: RUNWAY/TAXIWAY/TOWER/VIEW_POINT) |
| **StartInfo** | Spawn: position + attitude + landing_gear + throttle |
| **Scenery** | Root Field + StartInfo[] |
| **Aircraft** | Controllable vehicle with full physics |
| **GroundObj** | Static/moving ground object (vehicle, building, SAM) |
| **Model/Mesh** | Hierarchical 3D (DNM/SRF) with CLA animation states |
| **DATMap** | Key→Str raw value map (unit-aware parsing on access: ft, kt, km/h, MACH, kg, t, %) |
| **CLA** | Class of Animation (54 enum values: gear, flaps, burner, lights, turret, etc.) |
| **STA** | State Animation (min/max translation+rotation+visibility per CLA) |
| **CNT** | Contra-position — origin offset for correct animation pivot |
| **LocalEulerAngles** | {roll, pitch, yaw} in YS format (0x0000-0xFFFF = 0-360°) |
| **ZL/ZZ/GF** | Face metadata: light sprites (ZL), order of transparent faces (ZZ, not needed, they are sorted), face groups (GF) |

## Physics Pipeline (per aircraft/step)
This is the flight with the switch off. What a realistic one does otherwise is below.
```
_user_controls → AircraftControls
_aircrafts_update_systems: aircraft_controls_limit, turrets
_aircrafts_apply_physics:
  → aircraft_controls_advance (gear, flaps and other slow devices). Nozzles turn back only as fast as the wings carry it
  → _engine_advance  engine.speed_percent follows the throttle, burns fuel
  → _ground_contact  springs and dampers at LEFTGEAR, RIGHGEAR and WHELGEAR, over world_surface_at of each wheel
  → _forces_update   all by the velocity through the air, that is velocity - wind
      density = air_density_at(altitude)            ISA, above the sea (BASEELV)
      AoA     = angle between velocity and nose, 0 if it doesn't move
      thrust  = aircraft_calc_thrust: jet force, or propeller power * efficiency / speed; less in thin air, along the nozzle.
                A propeller that stands pulls twice as strong, and from REFVLAND on as the file says
                REALPROP: propeller_calc_thrust, blades are small wings
      airlift = Cl(AoA) * density * v^2 / 2 * wing_area, across the velocity. None after a stall
      drag    = Cd(AoA) * density * v^2 / 2 * wing_area. Less near the ground, more from CRITSPED to MAXSPEED, where it's
                what the engine can do at most
      side    = against sideslip
  → a = F/m + g, v += a*dt
  → _friction_apply  rolling, brakes that stop in REFLNRWY, grip to the side. Then how far the wheels rolled
  → pos += v*dt
  → _turn            stick gives the AoA (not above the allowed g), sideslip and roll rate to reach, a spring and a damper reach
                     them. What stands on its thrust after a stall (Harrier) is turned by PSTM* and not by wings and tail.
                     In the middle the stick stops a roll faster than CROLLMAN alone would
                     Wheels turn it too, around the mass center, and the nose wheel steers
  → stands still if it hardly moves
  → AABB
_animate: _aircraft_mesh_animate has every animation class, and says which STA is for what
```
In a realistic flight (`docs/realism.md` has the reasons and sources):
- `_engine_advance`: engines of each `EngineKind` spool up in their own time, `engine.burner` follows later, and fuel burns by the thrust (`aircraft_fuel_rate`). Without the switch all need `ENGINE_PROPELLERS_RESISTENCE`.
- `_forces_update`: thrust of jets by Mach number and altitude (`_jet_share`), propellers lose none up to `full_power_altitude`, drag grows by Mach number with a peak at 1.1, in the cruise the wing already has an angle of attack (`_cruise_aoa`).
  Helicopters have `helicopter_forces_update()`.
- `_wing_halves`: each half of the wing has its own angle of attack. Once one is beyond the critical angle their difference in lift and drag rolls and turns the aircraft. That is the spin, no state says so.
  `forces.buffet` grows from 80% of the critical angle on.
- `_turn`: springs and roll are weaker with fuel and weapons (`aircraft_turning`), the pull of the propeller is added to the rudder, and fast turns around the flight path lift the nose, which keeps a spin going.
- `Aircraft::wind` is that of `wind_around()`.

Don't add a factor to make something feel right: the numbers of the `.dat` files give flyable aircraft as they are, and ours those of the real one.
Take a formula before a table, and a table for a class of aircraft before one for each type. Only what no file or source tells is guessed, and has a `shortcut:` comment.

**DAT Keys → Aircraft Fields** (`src/aircraft.cpp`, the comments in the files describe them):
- Our files may only have keys about mass, engine, fuel, wings, speeds, turning and landing: `KEYS` in `src/realism.cpp`
- `CATEGORY`, `RADARCRS`, `PROPELLR` → which opponents a game mode brings
- `CATEGORY`, `AFTBURNR`, `MAXSPEED`, `PROPELLR` → `EngineKind`, but some types have the one of their real engine (`KINDS` in `src/aircraft.cpp`)
- of helicopters: `REFTCRUS`, `MAXSPEED`, and in a realistic flight `PROPELLR` (what the gears hold), `PROPEFCY` (ideal power of a hover by the real one), `REFACRUS` (up to there the engine has all of it). The radius of the rotor is that of the model, or a part
  of `HTRADIUS`
- `ARRESTER` → hook. Of `.acp` files: line 2 is the area of the wires, line 3 the one of the catapult, `ARRESTINGWIRE` to draw them
- of ground objects: `SPLYFUEL`, `SPLYAMMO` → supply. `RACECHKP` → a gate, as big as `HTRADIUS`. `USERCTRL` (DRIVE, GUN, SAM),
  `MAXSPDRV`, `MAXACCEL`, `MAXAXLRV`, `MAXBRAKE`, `MANESPD1` to `MANESPD3`, `COCKPITP`, `AAAGUNNR`, `SAMGUNNR` → `World::vehicle`
- `HRDPOINT`, `LOADWEPN`, `INIT*`, `MAXN*`, `*SLOT_`, `GUNPOWER`, `GUNINTVL`, `MACHNGUN`, `SMOKEOIL`, `RADARCRS`... → weapons
  (`src/loadout.cpp` describes them all)
- `WEIGHCLN`, `WEIGFUEL`, `WEIGLOAD`, `INITFUEL`, `INITLOAD` → mass
- `THRMILIT`, `THRAFTBN`, `AFTBURNR`, `THRSTREV`, `TRSTDIR0`, `TRSTDIR1` → jet
- `PROPELLR`, `PROPEFCY`, `PROPVMIN` → propeller, or `NREALPRP` and the `REALPROP` blocks if they are complete
- `FUELMILI`, `FUELABRN` → kg/s at full power, and more with afterburner
- `REFVCRUS`, `REFACRUS`, `REFTCRUS` (level cruise) and `REFVLAND`, `REFAOALD`, `REFTHRLD` (level at landing speed) →
  lift and drag, `_aircraft_fit_coeffs` solves for the coefficients that make both true
- `WINGAREA`, `CRITAOAP`, `CRITAOAM`, `FLATCLR1`, `FLATCLR2`, `CLDECAY1`, `CLDECAY2`, `MAXCDAOA` → stall
- `CRITSPED`, `MAXSPEED` → drag at high speed
- `REFLNRWY`, `TIREFRIC` → brakes and rolling wheels
- `HTRADIUS`, `VAPORPO1` → inertia, and half of the span
- `VAPORPO0`, `VAPORPO1` → tips of the swept and spread wings, vapor comes from there (`src/effects.cpp`)
- `SMOKEGEN` (up to 4), `SMOKECOL` (generator, red, green, blue) → smoke to draw in the sky, and contrails (`src/effects.cpp`)
- `NOSHADOW` of ground objects → no shadow
- `CLBYFLAP`, `CDBYFLAP`, `CDBYGEAR`, `CDSPOILR`, `CLVARGEO`, `CDVARGEO` → what devices change
- `CTLATVGW`, `CTLINVGW`, `VGWSPED1`, `VGWSPED2` → variable wing
- `MXIPTAOA`, `MXIPTSSA`, `MXIPTROL`, `MANESPD1`, `MANESPD2`, `CPITMANE`, `CPITSTAB`, `CYAWMANE`, `CYAWSTAB`, `CROLLMAN` → turning
- `PSTMPTCH`, `PSTMYAW_`, `PSTMROLL`, `PSTMSPD1`, `PSTMSPD2`, `PSTMPWR1`, `PSTMPWR2` → turning by thrust where the air is too slow
- `LEFTGEAR`, `RIGHGEAR`, `WHELGEAR` → wheels and how the parked aircraft stands on them
- `STRENGTH`, `HTRADIUS`, `CATEGORY`, `MAXSPEED` → damage it survives, sphere around it, g and speed it survives
- of ground objects: `STRENGTH`, `HTRADIUS`, `MINIDAMG` (weaker hits do nothing), `CARRIER` (`.acp`, its first line is the deck,
  `ILS` is where aircraft come down), `VORRANGE`, `NDBRANGE`, `DISTMESR`
- `COCKPITP`, `EXCAMERA` → places in the aircraft. `INSIDE` sees the cockpit, `NOHUD` and `CABIN` have no HUD
- `INITZOOM` → magnification that the cockpit begins with
- `STALHORN`, `GEARHORN` → horns, on without the key
- `COCKPITA`, `SCRNCNTR` → where the pilot looks to, and where that is in the picture
- `INSTPANL` (`.ist`), `ISPNLPOS`, `ISPNLSCL`, `ISPNLATT`, `ISPNLHUD`, `CKPITIST`, `CKPITHUD` → instrument panel, and if there is a HUD too
- `RETRGEAR`, `HASSPOIL`, `VARGEOMW`, `TRSTVCTR`, `VRGMNOSE`, `THRSTREV`, `BOMINBAY` → `Aircraft::has`
- `CTLLDGEA`, `CTLTHROT` (without a start position), `CTLBRAKE`, `CTLSPOIL`, `CTLABRNR`, `CTLIFLAP` → controls when it's loaded
- `FLAPPOSI`, `NMTURRET`, `TURRETHD`, `TURRETPT`, `TURRETNM`, `TURRETNH`, `TURRETNP`, `TURRETCT` → flap steps and turrets, these
  keys come more than once, see `DATMap::lines`

Do NOT invent custom keys — only parse keys that exist in the actual `.dat` files.

## Rendering Pipeline (Canvas — deferred, arena-allocated)
```
canvas_rendering_begin
  sky_tables_update             light of the sky by direction, only when the hour, the haze or the altitude has changed
  _land_textures_make          once
  terrain_textures_make         once, and new pages of the windows of big terrains
  land_pictures_update          squares of the land map that the camera has come to
  _shadows_draw                 depth of all that throws shadows, seen from the sun, four times
  _cockpit_shadow_draw          same for the cockpit alone, when one sees it
  _corners_depth_draw           depth of all but the cockpit, to a small picture, and corner_pictures_draw what is dark by that. Only at Detail High
  cloud_pictures_draw           clouds and their distances, to small pictures of their own
  begin a pass to Canvas::target, which has several samples of each pixel, and clear it
                                what hides much comes first
  → canvas_render_cockpit        opaque faces of the cockpit
  → canvas_render_scenery        terrains, the nearest cells first, field meshes, pictures on terrains (no depth, so before what stands on them)
  → canvas_render_nature         houses, and trees whose leaves are cut out by the samples of a pixel, the nearest first
  → canvas_render_meshes         opaque faces of aircraft and ground objects
  → canvas_render_ground         sky, sun, moon, stars, and all flat land and water of the land map, only where nothing is yet, no depth
  → canvas_render_gnd_pictures   Field Picture2D at y=0, on the ground, same
  → canvas_render_in_water       wrecks that one sees through the water
  → canvas_render_zlpoints       lights: ZL of models, PST of fields
  → canvas_render_transparent    transparent faces and sprites (smoke, fire), the farthest first
  → canvas_render_axes, _lines, _text       debug gizmos, force vectors and their labels
  → canvas_render_glow           light around what shines, in a pass of its own between two of the picture. Not at Detail Low
  → canvas_render_hud_geoms, _hud_text      HUD, [0,1] coordinates
canvas_resolve                end of the pass, target.picture has one color for each pixel now
  → imgui_rendering_begin/end    debug UI
canvas_rendering_end          hand all to the GPU, which copies it to the window. Save the screenshot, arena_reset
```
- Sun: at noon it's at `settings.rendering.light_dir`, default of `config/flight.cfg` (`LIGHTSRCD`). It rises in the east at 6 and sets at 18.
  Its light and that of the sky come from a model of the air (Hillaire 2020), `SKY` of the files isn't used.
- Places of `canvas::hud` go from 0 to 1, y up, but radii are parts of the width. `HudPen` knows that. Lines and letters get bigger
  with the picture, `HUD_HEIGHT` is where a pixel is a pixel.
- Lights that are too far away for `LIGHT_MIN_PIXELS` fade by day, and stay bright at night.
- `mesh_vertices()` makes the triangles: the winding agrees with N, vertices with `R` are smooth, bright faces have no normal. If no vertex of a model has
  `R` the angle between faces decides (`SmoothNormals`).
- `MeshVertex::layer` counts on how many bigger faces a face lies, `_faces_layers()` finds them. The shader draws each a little nearer,
  or dials and markings would flicker.
- Lines are quads by `_line_push()`, because those of the GPU are one pixel wide.
- `canvas_size_on_screen()` is 0 for what is outside of the picture or lost in the fog. Below `COARSE_MODEL_SIZE` the coarse model
  is drawn, below `TINY_MODEL_SIZE` nothing. `canvas_model_is_coarse()` knows that a shadow may be near when the aircraft itself is out of the picture.
- By night the `SPOTS_MAX` nearest landing lights (CLA 33 and 34) shine on terrain, models and the ground (`spot_light()`).
- Lamps (CLA 30-34) that are off keep their faces without light and lose their sprite, see `mesh_animate_switch()`.

### Canvas Struct
```
Canvas {
  arena (mu::memory::Arena — per-frame reset)
  target     { color and depth, picture, size, samples }
  atmosphere { sun_dir, light_dir, sunlight, ambient, haze, stars, clouds }
  sky        { tables of sky.cpp }
  clouds     { CloudPictures: shape, shadow on the ground, what the camera sees }

  meshes:   { list_land, list_scenery, list_regular, list_cockpit, list_in_water, list_transparent }
  cockpit_shadow { depth of the cockpit alone, seen from the sun }
  land:     { pictures of land_texture.frag, triangles of the cells of terrains, LandPictures }
  list_terrains (Terrain[])                                   // refined cells
  nature:   { leaves, shapes, list_trees, list_houses }       // squares of trees and villages
  shadows:  { depth, cascades[4], list (Shadow[]) }
  sprites:  { texture (array of SPRITE_*), list (Sprite[]) }
  list_spots (Spot[])                                         // landing lights
  gnd_pics: { GndPic[] }
  zlpoints: { list (ZLPoint[]), list_lights (Lights[]) }
  axes:     { list (Axis[]), line_width, on_top }
  lines:    { list (Line[]), line_width }   // also draws axes and hud_geoms
  text:     { texture of all glyphs, Glyph[128], list_world, list_hud }
  hud_geoms: circles, lines, line strips, filled arcs, filled triangles, texts (StrokeText, letters made of lines)
}
```

### Canvas Draw Call Types
| Type | Fields | Purpose |
|------|--------|---------|
| `canvas_add_mesh()` | Mesh, matrix around the camera, kind, brightness, height of the ground and of the water, paint, is it round | Opaque faces, transparent faces and lights of a mesh |
| `canvas::Mesh` | buf, buf_len, model (around the camera), texture, brightness, colors by height | Opaque triangles, dark if burnt |
| `canvas::TransparentFace` | + first, distance | One transparent face |
| `canvas::Sprite` | 4 vertices { position, color, uv and picture, glow }, distance | Smoke, fire, piece of a trail |
| `canvas::Spot` | position, direction | Landing light |
| `canvas::Shadow` | buf, buf_len, model, cascades (bits) | Something that throws a shadow |
| `canvas::Trees`, `canvas::Houses` | buf, count, place, level, cascades (bits) | Trees of a square, houses of a village |
| `canvas::GndPic::Primitive` | buf, first, buf_len, type, color, gradient | 2D field primitives |
| `canvas::ZLPoint` | center around the camera, color | One light |
| `canvas::Lights` | buf, buf_len, model (around the camera) | Lights of a field |
| `canvas::Axis` | transformation | RGB XYZ gizmo |
| `canvas::Box` | translation, scale, color | AABB debug box, 12 lines |
| `canvas::Line` | p0, p1, color | Debug line |
| `canvas::Text` | str, world_pos, scale, color | World-space billboard text |
| `canvas::hud::Text` | str, [0,1] pos, scale, color | Screen-space text |
| `canvas::hud::StrokeText` | str, [0,1] pos, right, up, color | Letters of the HUD and of gauges, of any size and direction |
| `canvas::Vector` | label, origin, dir, len, color | Force vector (→ Line + Text) |

## Camera System
```
CameraMode, keys are the default ones of BUTTON_FUNCTIONS:
  Cockpit       F1  eye of the pilot (COCKPITP), draws cockpit_model of this aircraft in place of its model
  EXCAMERA      F1  cameras of the .dat file, Camera::camera_index
  BombingAim    F1  after them, as long as there are bombs without high drag
  Chase         F2  behind the tail of the player, turns with the aircraft a moment later. U, M, H and K turn it, F2 brings it back
  FixedPoint    Shift+F2  the player flies by
  VariablePoint Shift+F2  same, but the camera goes ahead whenever it has passed
  Computer      F3  from another aircraft (view_target) to the player
  Weapon        F4  behind what the player fired last, stays where that hit something
  Orbit         F7  around the aircraft and turns with it, U, M, H and K turn it
  FixedAngle    F7  same, but it doesn't turn with the aircraft
  Tower, ILS    F8  viewpoints of the scenery, then ground objects `ILS`, Camera::camera_index
  Observer      F10 stands where the last view was, stick, trigger and SELECTWEAPON fly it and not the aircraft
Without a player the camera flies by W, A, S, D, and the right mouse button turns it.
```
Orbit and FixedAngle begin behind the tail and `CAMERA_ABOVE_TAIL` above it, whenever one comes to them from another view.
F9 chooses `Camera::view_target` of Orbit, FixedAngle, Tower, ILS and Computer. Shift cycles F3, F8 and F9 backward.
Zoom moves Orbit, Chase and FixedAngle (`Camera::zoom_multiplier`). The others stay where they are and magnify the picture, each mode
by its own `Camera::zoom_steps`. The view from the cockpit shakes by `forces.buffet`, others never do. `_place()` is the only place that keeps cameras above the ground or a deck, for all modes.
O opens the menu of the sub window: each number sends the event of a key above to its own camera.
Where an instrument panel is in view the picture shows as much as it needs for all gauges, see `hud_panel_fovy()`.

## Events & Input
```
Events (see Contracts), `BUTTON_FUNCTIONS` and `AXIS_FUNCTIONS` say what sets them:
  One-shot, simulation: afterburner_toggle, brake, landing_gear_toggle, flap_toggle, flap_step_{up/down}, bomb_bay_toggle,
                        reverser_toggle, nozzle_to_{cruise/vertical}, rudder_center, trim_by_stick, mouse_dx, mouse_dy,
                        respawn (not in BUTTON_FUNCTIONS, always Enter), nav_menu, adf_menu, nav_switch, autopilot_menu, radio_menu,
                        menu_digit, radar_range_{cycle/up/down}, hud_color_cycle, velocity_vector_toggle
  One-shot, camera:     cockpit_cycle, outside_cycle, outside_angle_toggle, computer_cycle, weapon_view, tower_cycle, ils_cycle,
                        view_target_cycle, observer_view, sub_window_menu, zoom_{in/out}
  Levers of joysticks, simulation: *_lever, empty unless they moved
  Aircraft: stick_{right/left/front/back}, rudder_{right/left}, throttle_{increase/decrease}, trim_{up/down}, turret_*,
            obs_{left/right}
  Joystick: *_axis, empty if none has the function
  Pilot's head: look_{forward/back/left/right/up/down}
  Camera:   camera_tracking_{up/down/right/left}, camera_flying_{up/down/right/left}, observer_{forward/back}
  vec2 mouse_pos, bool keys_down[]

Signals (persistent until handled):
  quit, wnd_configs_changed, scenery_loaded
```

## Audio System
```
AudioBuffer { Str file_path; Vec<float> samples }  // one channel, 22050 Hz, all have the same RMS (AUDIO_LOUDNESS)
AudioMixer { AudioVoice voices[]; AudioListener; limiter }
  audio_mix(mixer, out, frames)   // stereo floats, no SDL and no allocation, tests call it
AudioDevice { SDL_AudioStream* stream; AudioMixer mixer }
  its thread calls audio_mix(), all audio_device_*() take the lock of the device
  audio_device_update()           // browsers only, once for each picture: AudioVoice::serial is what the page knows a voice by
```
- Each voice has gain, pitch, and a place or none: inverse distance, pan and Doppler, seen from `AudioListener` (the camera).
- At most `AUDIO_SAME_MAX` of the same buffer and `AUDIO_VOICES_MAX` played once, the quietest gives way. Same for loops.
- Gains change gradually over a block of 512 samples, so loops fade in and out. The limiter turns all down when the sum is too loud.
- `sounds.cpp` lists the files that are played. Wind, the rumble before a stall and the motor of the flaps have no file and are made up by `audio_buffer_*()`.

## Asset Pipeline
```
assets/
├─ scenery/     → .fld, .stp            (sce*.lst → SceneryTemplate)
├─ aircraft/    → .dat, .dnm            (air*.lst → AircraftTemplate)
├─ ground/      → .dat, .dnm, .srf      (gro*.lst → GroundObjTemplate)
├─ sound/       → engine0-9.wav, prop0-9.wav, burner.wav
└─ misc/        → particle_tile.png

parser.h → Parser (str, pos, line) + accept/peek/expect/panic/fork
  .fld  → Field tree (recursive: FIELD → GND, SKY..., PCK {TerrMesh/Pict2/FIELD/Surf}, items that place them or have their own data)
          src/field.cpp has a function for each kind of block, keywords can have any order, unknown lines log a warning
  .stp  → StartInfo[] (N ← P IFF/CARRIER ← C POSITION/ATTITUDE/INITSPED/CTLTHROT/CTLLDGEA)
  .yfs  → Mission (field, weather, goals, events, aircraft with their loads and intentions, ground objects), a scenery can have one in
          its list that only brings ground objects
  .dat  → DATMap (key → raw Str; REALPROP n KEY and EXCAMERA "name" folded into key)
  .dnm  → Model (PCK → SRF blocks with FIL/CLA/NST/STA/POS/CNT/REL DEP/NCH)
  .srf  → Mesh (single SURF block: V, F, ZA/GF/ZL/ZZ)

src/gpu.h:
  gpu_init      → the device, for a window or without one
  GpuBuf        → vertices in the GPU: gpu_buf_new(Vec<T>)
  GpuTexture    → with its sampler: gpu_texture_new(info, pixels)
  GpuPipeline   → shaders, primitive, blending and depth: gpu_pipeline_use()
  frame         → gpu_frame_begin, gpu_pass_begin, gpu_uniforms_set, gpu_textures_use, gpu_draw*, gpu_pass_end, gpu_frame_end
```

## Known problems
- `mu::memory::Arena` ignores alignment, which is undefined behaviour (UBSan reports it) but works on x86-64 and arm64.
  It needs a fix in mu, until then sanitizers leave out the check of alignment.
- What was never tried with this version (Windows, Linux on a real computer, a visible window, real joysticks, two computers...) is listed in `README.md`.
- How much forest there is, how high trees are, and all of the villages is invented.
- Water, villages and bent coasts are only at sea level, so lakes in the mountains of our maps are land. What else maps lack is at the end of `docs/maps.md`.
- Lamps and transparent faces throw no shadows. What is glass, how much paint shines, how dirty buildings are, and all of their windows and doors is guessed.
- How big clouds are and how they look is guessed, files only have their altitudes. One sees through them only as a whole: what is behind some of a cloud and
  in front of the rest is hidden by a share that follows from the mean distance.
- How effects look (sizes, times, colors) is guessed, the files only say where smoke and vapor come from. Smoke doesn't touch the
  ground, and wrecks are the same model, burnt and crushed. How fast and how deep they sink is guessed too, no file knows the depth of water.
- `GNDSPECULAR` and `SPEC` are read and not used, because all water mirrors the sun. How high waves are, how deep water is and how wide beaches are is guessed.
- The sub window shows coasts by the map around the big picture, so they are less exact far away from there.
- Only the wheels of an aircraft, its middle and one point at the end without a wheel push it away from the ground. Its collision
  model decides about crashes.
- By their original numbers the engines of B-29, G4M, CESSNA172R, ECLIPSE and ARCHER are too weak for `MAXSPEED` if `REFVCRUS` and `REFTCRUS` are right.
- What realistic flight doesn't reach, what of it is guessed and what nobody has tried is at the end of `docs/realism.md`. The most important: nobody has flown it by hand, TU-160 has its original numbers, the fuel of a cruise is off by up to
  73%, an A320 falls through its limiter when it stands on its tail, F-104 and TORNADO pass half of the gates of a race, and helicopters get higher than real ones.
- `.fld` tokens whose meaning is unknown: `FLG` and `MPS` of ground objects, `RANDOMNOISE`, `SUB DEADLOCKFREEAP`, `CANRESUME`,
  `LOWFUEL`. They are read into fields with a comment that says so.
- `flight.cfg` and `option.cfg` are only read as long as the user has no `settings.cfg`, and of them what `Settings` has. `ANTIALIAS`, `ZBUFFQUAL`
  and other options of old graphics cards aren't.
- Speeds and lengths of catapults and wires are guessed, and so are distances, times and scores of the game modes.
- The gates of a race can be passed at any height and up to 500 m beside them, because computers fly over the hills.
- Regions of friendly tanks, `CANMOVON` and the outside cameras of ground vehicles do nothing. A vehicle drives over all land, and
  its weapon helps to aim.
- There is no refuelling in the air, no file has anything about it.
- How helicopters lean and brake is guessed, no `.dat` file describes a rotor. So is how they climb with realistic flight off.
- `LOOKOFST` isn't read, nobody knows what it means. The colors of the HUD, how fast g make the pilot black out and how early the
  stall and pull-up warnings come are guessed.
- `CAMERADLY` (F8 view with a delay) of `flight.cfg` isn't there. What the menu of the sub window has, when the gear horn and
  `warning.wav` sound, that `notice.wav` is for messages, and how loud everything is are guessed.
- Which part a hit breaks, how much is left of it, and which landing is called soft or hard is guessed. Nothing repairs a part but a new aircraft. The holes that one sees are always at the same place
  for each part, on the same side, and not where the hit was. The shadow has no holes, and ground objects have none either.
- Only aircraft get rounder, not their cockpits and weapons, and nothing on the ground. Straight lines on something round may get a little wavy (paint of two F-15DJ, above the windows of the B747, the frame of the HAWK), and the canopy of the SU-22 has a small dent. To make one round takes up to 12 ms (CONCORDE), once, when it comes near.
- How far gunners miss (`_sway()` in `src/gunners.cpp`), and that the vehicle of ground-to-air takes three times its `STRENGTH`, are guessed.
- Ranges, damage, turning and drag of weapons are guessed for a game that is fun. Smoke oil never runs out. Houses, trees and
  clouds hide nobody from a missile, only the ground does.
- Pilots don't see ground objects in their way when they taxi. How careful those of helicopters are (climb, speeds, 60 m above the ground) is guessed. With realistic flight off their B-29, G4M and
  LANCASTER roll for 48, 48 and 36 seconds until they take off, and a full B-29 stays parked where the runway is too short for it. With it on it's 35, 48 and 18 seconds, and all take off from 3 km.
- Who plays by a page is known to the server only by the name that he chose. All pages have the same address there.
- Multiplayer is only tested on one computer and with simulated loss and latency, and the Winsock part of `src/net_socket.cpp` was never compiled.
  What it leaves out is at the end of `docs/network.md`.
- A route of a scenery isn't checked for other traffic in the air, only runways are.
- Of missions: the numbers of the score and `ENVIRONM NIGHT` are guessed, only `DAY` occurs. A briefing shows only its first picture, no original one has more. Letters that aren't ASCII lose their accents or are question marks, only overcast layers of clouds are saved. Nobody knows what `LANDLWFL`,
  `READINESS`, the numbers of `LANDING_`, `IDANDTAG` and `STARTPOS` mean, they are read, kept and written.
- Wingmen may touch each other when mountains push the formation up. Who waits on a ship for
  its catapult is moved there at once, nobody taxis on a deck. Harriers of computers don't use their nozzles, so they can't land on
  a ship without wires.
- YSFLIGHT can't read our `.replay` files, and another version of the game that changed them can't either. After a jump a replay has no smoke until some seconds
  later.
- What code adds to cockpits is guessed, from pictures of real ones. 9 of the 88 original ones have no room for a stick, 12 none for a throttle and 24 none for pedals, most because of a sloped wall where the legs would be. The F-16 has its stick in the
  middle, and the B-2 and TU-160 have yokes. That of CONCORDE takes a tenth of a second to make.
- How boards, hoods and rims of instrument panels look is guessed, and so is how dark it gets below the eye in a cockpit and how much of the sun is scattered there. Gauges throw no
  shadow, and nothing outside of the cockpit throws one into it: no wing, no hangar, no mountain.
- Travel times, blink periods, the speed that blurs propellers and `MOUSE_SENSITIVITY` are guessed.
- `grep -rn shortcut: src` lists the other approximations.
- In a browser the debug windows are of no use on a phone.
  The first visit compiles the shaders for some seconds.
- The menus have one language.
