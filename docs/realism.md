# Realistic flight

Status: specification of 2026-12-24. Steps 1 to 7 of the *Order of the work* are written: engines, drag, fuel and loads, stall, spin and buffet, wind, propellers,
helicopters and the Harrier, and the numbers of all types but one.

Aircraft shall fly as the real ones do, and still be flown with a keyboard and a mouse. Two things are in the way. Many numbers of
the original `.dat` files are far from real: an F-15C can fly at full dry power for 4.8 hours. And a lot of what real air does to an
aircraft is in no file and not in the code: nothing spins, propellers pull nobody to the side, and a helicopter never lacks power.

## Decisions

| | |
|---|---|
| Numbers | Our own small file for each type, with corrected values of existing keys. It's laid over the original `.dat` when that is loaded |
| Switch | "Realistic flight", one for numbers and behaviour together, on by default. Off is exactly the flight of before |
| What no file says | General formulas from existing keys, and typical values for a class of aircraft |
| Stall | Buffet, a wing that drops, spin and recovery. Who can stall by the stick alone is as in reality |
| Buffet | The cockpit shakes and rumbles. The shaking can be turned off |
| Energy | Thrust by Mach number and altitude, slow jet engines, real fuel burn, loads that make an aircraft sluggish |
| Propellers | Torque, slipstream and P-factor. The pilot corrects them at take-off, in normal flight the trim does |
| Wind | Less near the ground, rough air near the ground and over hills |
| Helicopters | As easy to control as before, with limited power, ground cushion, vortex ring and autorotation |
| Computer pilots | The same physics as the player |
| Multiplayer | The host decides |
| Missions, game modes | Follow the switch |
| Proof | Tests compare each type with published numbers, within 10% |
| Delivery | One pull request, all types in it |

Not part of it: weapons and damage, smarter computer pilots, air traffic control, engine failures, icing, thermals, computer pilots in
helicopters.

## Rules

- `assets/` is never written, and no part of an original file is committed. Our files have only keys that original files have.
- With the switch off every number of the simulation is what it was before, to the last bit on the same computer.
- Nothing is random. The same flight with the same controls ends in the same way, in a replay and in a test.
- A number of a real aircraft has a source, which is written next to it. No number is taken from memory.
- A formula is preferred to a table, and a table for a class of aircraft to one for each type.

## The switch

`Settings::realistic_flight` is what the user wants: a row in the table of `config.cpp`, and a toggle in the "Game" options, which is
disabled for a client in a network game. Who has a `settings.cfg` without it gets the default, so it's on for him too.

`World::is_realistic` is what this flight has. It's set when a scenery is loaded, which every flight, mission and game mode begins with, and
doesn't change before the next one. `aircraft_load()` and the physics read only this one. So the switch does nothing in a flight that goes on.
Aircraft may outlive the scenery, as that of a player who joins a server does. If the value changes all of them are loaded again.

In a network game the server puts its `World::is_realistic` in `WELCOME`, beside the scenery, because both change at the same time. The
client takes it before it loads the scenery. It doesn't go to `NetEnvironment`, which may come at any moment, and the setting of the
client isn't touched, so his next own flight is as he likes it. `NET_VERSION` becomes 7.

For scripts there is `set settings.realistic_flight`, which counts from the next `load-scenery` on, and `realistic` in `state`.
The option `--realistic 0|1` of the command line is for games that don't read the options of the user (`--headless`, `--control` and
`--dedicated`): their first flight has begun before anybody can set something, and a dedicated server has no menu at all. With
`OPENYSF_CONFIG_DIR` the first two read them after all, so they refuse the option as any other game does, and `settings.cfg` decides.

## Numbers: `realism/aircraft/*.dat`

A directory `realism/` at the top of the repository, found by a compile definition as the font is. A file looks like a `.dat` file:

```
IDENTIFY "F-15C_EAGLE"
IDENTIFY "F-15J_EAGLE"
WEIGHCLN <value with unit>   # <source: document, page>
```

- `IDENTIFY` says for which aircraft it is, and may come more than once, for variants and paint schemes. The name of the file means
  nothing. An add-on that is also called `f15.dat` but is another aircraft gets nothing of ours.
- Each other key replaces all lines of that key in the original, in `DATMap::map` and in `DATMap::lines`. One that the original lacks
  is added. `REALPROP 0 CD` is one key, as it is in `DATMap`.
- Only keys about mass, engine, fuel, wings, speeds, turning and landing are allowed. A key about the model, the cockpit or weapons is a
  mistake that a test finds. So is a key that no original file has, a number without its unit, or an `IDENTIFY` that is in two of our files.
- Four places read the `.dat` of an aircraft: `aircraft_load()`, `mode_start()`, the demo of `flight_setup.cpp`, and the list of
  `shell_flight.cpp`. All get it from one new function, `aircraft_dat(template, realistic)`. `mode_start()` and the list run before the scenery
  is loaded, so they ask for what the user wants, and the two others for what the flight has.
- A malformed or missing file of ours logs a warning, and the aircraft flies with its original numbers.
- An aircraft that we have no file for keeps its numbers and gets the new behaviour.

The reference values stay what the wings are made of: `_aircraft_fit_coeffs()` still solves for lift and drag from cruise and landing. So a
corrected type has all of `REFVCRUS`, `REFACRUS`, `REFTCRUS`, `REFVLAND`, `REFAOALD`, `REFTHRLD`, `WINGAREA` and `WEIGHCLN` from the same
kind of source, or none of them. Half of them real and half not would make a wing that nothing has.

No key has the angle of attack in the cruise. With the switch off it's 0. That is right for the fast and low cruise of the original files, but from a real one,
slow and high, all that is faster or lower would be flown with the nose far below the flight path, and the gun would point there. So with the switch on it's as much
less than `REFAOALD` as a wing of that span needs for the difference in lift, by Helmbold's equation, and between 0 and 5 degrees.

The 88 original files are 72 types, without the variants: ten more F-15, and one more each of F-16, F-18C, F-4E, Hawk, U-125 and UH-60. The first ten
prove the method: F-16C, F-15C, A-10A, MiG-21, AV-8B, P-51, Spitfire, Cessna 172R, B747 and C-130. Now each original aircraft is in exactly one file, but the TU-160: only two of
its published numbers can be true at once, and three are needed, so it flies by its original ones.

Aircraft begin with 75% of their fuel in all original files. With their real weight and thrust some airliners and bombers need a longer runway than the 3 km that missions and modes begin
on, and computers would stay parked. These have their own `INITFUEL`: B747 40%, B777, B-2 and B-52 50%, B767 and CONCORDE 60%.

## Energy and engines

- **Thrust** depends on Mach number and air density by the simple formulas for classes of engines in Mattingly, Heiser and Pratt, *Aircraft
  Engine Design*, second edition, equations 2.53 to 2.55b. The class follows from keys: with `AFTBURNR` or a supersonic `MAXSPEED` it's a low-bypass engine,
  `CATEGORY` `NORMAL`, `UTILITY` and `HEAVYBOMBER` have a high-bypass one, all other jets are turbojets. Some have the class of their real engine by their name, because with
  that of the keys they miss published numbers: high bypass for A-10, S-3 and T-400, low bypass for F-117A and B-2, and a turbojet for F-100D, F-104, F-4E, F-5, MIG-21 and
  CONCORDE. As a turbojet an A-10 that climbs right is 18% too slow, and an F-5 with a low-bypass engine burns 23% more than published and not 4%. `THRMILIT` and `THRAFTBN` are at the sea and standing still, so the factors of the book that
  make dry thrust from that with afterburner are left out. The callers of `aircraft_calc_thrust()` stay as they are, because in the standard atmosphere the
  speed of sound follows from the density.
  - With afterburner a low-bypass engine has the better one of its own formula and that of a turbojet. Its own one alone ends at Mach 2.2, where an F-15 still flies.
  - The air in the inlet gets too hot for the engine beyond 1.0 times its temperature at the sea, with afterburner 1.08 times. That fits the F100 engine of NASA
    TP-1538 best. An engine is also made for the cruise of its aircraft, or Concorde would have no thrust there.
- **Propellers** lose power with the density of the air, but those of `WW2...` have a supercharger and keep all of it up to 5,000 m, a B-29 has turbochargers and keeps it up to 9,570 m,
  and turboprops up to 3,000 m, because their turbine can do more near the ground than the gearbox may take.
- **Drag by lift** is a parabola around the angle without lift. With the switch off it begins at 0 degrees, where a wing already lifts what it carries in the
  cruise. Both reference points stay what they are. In the cruise at most half of the drag is by lift, because nobody cruises slower than at his best glide.
- **Drag** near the speed of sound grows by Mach number and not by speed. It's highest at Mach 1.1, and after that it goes evenly to what the engine can
  overcome at `MAXSPEED`. At the peak it leaves the engine enough for the drag by lift too, or a heavy SU-24 stays at Mach 1.06. If it grew until `MAXSPEED` an F-16 would fly Mach 1.3 without its afterburner. `CRITSPED` and a subsonic `MAXSPEED` count at the altitude
  of the cruise, a supersonic one at 11 km, which is what "Mach 2" is published for. Before a cruise that is slower than sound it never grows, so our files only have `CRITSPED` where it does something or where that of the
  original file would be too late. A CONCORDE and an F-22 cruise faster than sound, and the drag of their files is that of Mach 2 and 1.6. They have the peak at Mach 1.1 too, from `CRITSPED` on, and it's gone at 0.9 times the speed
  of the cruise. How high it is follows from what the engine can overcome at 11 km, because a full CONCORDE can't fly as slowly as sound at 50,000 ft. Beyond a subsonic `MAXSPEED` it grows by the 10th power of the Mach number,
  because in the thick air below its cruise the engines of a B747 would push it to Mach 1.03. What breaks an aircraft is the same Mach number at every altitude then,
  so nobody breaks in level flight.
- **Fuel** burns by the thrust that the engine makes, `FUELMILI / THRMILIT` for each newton, and not less than at idle, which is 10% of `FUELMILI`. So who flies high
  flies far. Each newton costs more the faster it flies: 1.7 times as much at Mach 0.8 for a high-bypass engine and 1.3 times for the others, as in the
  engine databank of the ICAO. The afterburner burns `FUELABRN` more.
- **Spool-up**: a jet needs 5 seconds from idle to full power and is slowest near idle, which is what 14 CFR 33.73(b) allows. A piston engine follows at once, a
  turboprop needs 2. The afterburner lights when the engine is at 80%, and all of it burns after 4 seconds. One sees and hears it from
  then on. This replaces `ENGINE_PROPELLERS_RESISTENCE`. A helicopter needs 2 seconds as a turboprop, and its rotor has a speed of its own.
- **Loads**: the springs and the roll of `_turn()` get weaker by what fuel and weapons add to the inertia. What hangs far out on the wings
  counts more for the roll. `aircraft_turning()` knows that, for the physics and for the pilots.
- **Roll**: below the speed where the wings reach the allowed g, the rate goes with the airspeed, because a full aileron makes the same spiral
  through the air at any speed. `MXIPTROL` is what it is at that speed, so a rate that is published for a slower one is converted.

## Stall and spin

Below the critical angle everything stays as it is: the stick asks for an angle of attack, springs bring the nose there, and the limit of g
holds. The new part begins there.

- Each half of the wing has its own angle of attack, from the roll rate, the sideslip and the gusts at its own place, and its own lift
  by the curve that `aircraft_calc_lift_coeff()` has. The difference rolls the aircraft, that of the drag turns it. The place is where an even wing damps a roll
  as if all of the half was there, at 1/√3 of the half span. A sideslip gives the half behind the fuselage 0.7 degrees more for each of its own, which is guessed.
- That only counts once a half is beyond its own critical angle, before that all of it is 0. The first of the two may stall while the middle of the wing still flies.
- Below the stall that damps a roll. Beyond it the wing that goes down loses more lift, so it goes on: that is the spin. No state says
  "is in a spin", it follows from the two halves.
- A half that has stalled gets the drag of a plate while its lift decays (`CLDECAY1`): the force is as strong as before, but right across it. With the drag of a wing that
  flies there is no spin but a dive in circles, which got as fast as 2.6 times the stall speed. Now it's 1.3 to 1.9 times and stays so, also after 40 seconds and with full
  throttle. Only a B747 never gets deep into the stall: after 30 seconds of full stick and rudder it's in a dive, and then flies again at 2.4 times that speed with 5 g.
- The nose and the tail are heavy and want away from the axis of a spin, so they lift the nose. That is Euler's equation for the pitch, it needs no number. Together with
  the drag it holds the wings beyond the stall for as long as one wants, and the nose goes around the horizon. An F-15C turns once in 2.8 seconds then. The real one needed about 3
  (NASA CR-3479, page 12), and a model of it 5 in a slower spin (NASA TN D-8052, page 24). But they lay flatter, 75 and 61 degrees from their way and not 32.
- With more of the wing stalled ailerons do less, and may turn it the wrong way. They need no factor for that: the half whose aileron goes down has the greater
  angle of attack, so it stalls deeper. Between `MANESPD1` and `MANESPD2` that is less, as much as they do less there. The rudder keeps a part of its effect, else
  nobody gets out: what it can do at that speed anyway.
- What damps the roll without the wings is guessed, twice as strong as `CROLLMAN`. It's the same with the ailerons in the middle and beside it, because
  a mouse leaves them a little beside it, and also below `MANESPD1`. Where thrust turns an aircraft after a stall (`PSTM*`) it does that as before.
- How much the fin holds of the turn around the flight path is guessed too: 5% as long as the rudder is held into the spin or the stick back, and half of it when one lets go.
  With 5% in both an A-6 goes on spinning then, and with full throttle a P-51 does too. With half of it while the stick is back no wing drops by the stick alone.
- Perfect symmetry never drops a wing, and keys are perfectly symmetric. So each aircraft hangs a little to the left, as if it was rigged
  badly, 0.3 degrees more at the left half and less at the right one. Before the stall that does nothing.
- **Recovery**: rudder against the turn and stick forward ends it quickly. To let go of all keys ends it too, more slowly, and at once in
  trainers and light aircraft.
- The stick forward asks for 70% of the negative critical angle at most. Else who holds it there after a spin begins the next one, upside down. The rest is what a full rudder
  takes from one half.
- `_trim_follow()` goes back to the middle while the wings are stalled. Else it would hold the player in the spin by what it had pulled before. And the trim asks for
  80% of the critical angle at most, or a B747 without thrust stalls when nobody holds the stick. After the spin it goes on with the dive, the player has to pull
  out.
- **Who can stall**: 80 of the 88 original files let the stick go beyond the stall (`MXIPTAOA` above `CRITAOAP`). Our file of a type with a
  limiter has `MXIPTAOA` below it. No new key is needed, and an F-16 doesn't spin by the stick alone. `MANESPD2` is as slow as in the original file of the F-16 then, 80 kt, which is below every
  stall. With the 90 to 160 kt of the others the elevator got weak before that, and with flaps and gear out the nose went up to 6 degrees beyond the stall. A TORNADO and a B-2 stall at a guessed angle, because none is published. The others have it 3 degrees above as in the original
  files, because a key is always the whole stick, and who holds it in the take-off run would never get off the ground if he stalled deeper.
- **Buffet** goes from 0 to 1 between 80% of the critical angle and the stall. The view from the cockpit shakes by it and a rumble gets louder, which
  `audio_buffer_*()` makes as it makes the wind. It's in `ReplayAircraft`, so that a replay shakes too. `Settings::buffet_shake` turns off the
  shaking only, it's the user's own and not the server's. Other views never shake.

## Propellers

One number says how strong the propeller pulls to the side, in parts of the full rudder. It comes from the torque of the engine, the turning air behind
the propeller that hits the fin, and the blade that bites more when the nose is up. It's greatest at full power and low speed, and fades with
the square of the speed.

- It's added to the rudder, for the wheels on the ground and for the sideslip in the air. So a P-51 swings when it takes off, and the pedals hold it.
- The torque also lowers a wing, which matters at low speed only.
- From 1.2 to 1.5 times the stall speed the trim takes over all of it, also for who trims by himself. There is no key for a rudder trim.
- All propellers turn clockwise for the pilot, so they pull to the left. `REALPROP n CLOCKWISE` of the original files says "clockwise" for every
  engine that it's about, but not from where one looks. That it's meant from the cockpit is guessed.
- With several engines the torque counts by the mass and the span of the aircraft, which makes it small.
- At no throttle setting may it need more than 70% of the pedals, else nobody can take off with keys.
- The number is the torque divided by weight and span, times 40, which is guessed. So fighters of the war need 0.67 to 0.7, a C172 0.1 and a C-130 0.16. Who has no `REALPROP` gets the torque
  of blades with 150 radians/s, and a fifth of the torque lowers the wing, because the others are rigged against it. With a third of it an MU-2 rolls over when a key pulls it off
  too early.
- It lowers the wing as much with the stick exactly in the middle, where keys leave it, as beside it, where a mouse does. The same goes for gusts.
- As long as the nose or tail wheel is on the ground only 2% of it is left. The same pedal turns the wheel by 29 degrees and the air by 5, and tires hold the nose. So a P-51 swings when its tail comes up,
  and leaves a runway of 45 m without pedals. A C172 is 12 m aside when it flies.
- Who holds the whole stick back from less than the landing speed on may lose a wing and stay on the ground, also with keys for pedals and ailerons: P-51, Spitfire, C172, ECLIPSE, PIPER_ARCHER, FW190 and A6M5 at some of these speeds.
  With these keys all 13 types that were tried take off, if one lets go of the stick when the cockpit shakes.

## Wind and air

- `World::wind` stays the wind of the free air, 600 m above the ground and higher. So clouds, saved missions, the menu and the network don't change.
  Below that `wind_at()` makes it weaker by the power law with 1/7, to about 56% at 10 m, and turns it a little: to the left, as on the northern half of the earth, by 10 degrees at 10 m, which is guessed.
  The height is above the ground or the sea and not above a deck, so on a carrier one has 61%.
- Near the ground the wind makes gusts by itself, as strong and as large as in the low-altitude model of MIL-F-8785C. `Environment::turbulence` comes on
  top of that, as strong at the ground as high up. In calm air there are none. All of it follows from the wind 20 ft above the ground: a tenth of that up and down, twice as much level at 10 m, and the same from
  1000 ft on. Up to there they get larger with the height, and then they fade until 600 m. The smallest are 16 m, so below 23 m those up and down are larger than in the model.
  They are made of noise on a grid, which is stronger and flat at the corners. Its strength is divided out, else the level ones would be 11% too strong 10 m above the ground and those up and down 12% too weak. The grid
  of each size is somewhere else, else gusts would roll nobody above a runway at x=0.
- Air follows the slopes: it rises where the wind blows up a hill and sinks behind it, less with height, and it's rougher behind. The slope comes from
  `scenery_surface_at()` at a few places around, for aircraft only and not for bombs and flares, which are many. These are 200 m before and after, along the wind. How it fades (to a third in 300 m), that it follows no slope above
  0.6, and how rough it is behind are guessed. From 300 m on it also fades until 600 m, else one would feel a step
  there, of 1.6 m/s above the steepest slope in a wind of 20 m/s.
- Both halves of the wing ask for the wind at their own place, so gusts roll an aircraft. `wind_around()` has all of that: what the slopes do and the gusts of both halves. A helicopter has no halves.
- Who stands on his wheels only has the air from the front for his wings and tail, or gusts would lift his nose wheel in a wind from the side and turn him. So lift, drag, stick, pedals and fin get weaker the more
  it comes from the side, and only the force on the side of the fuselage has all of it.
- `aircraft_bomb_impact()`, the start in the air and the smoke used `world.wind` directly. They get the wind of their height by `wind_steady_at()`, without gusts, because nobody can predict them.

## Helicopters and the Harrier

The throttle still asks for a climb and the stick for a lean, a stick in the middle still brings it to a hover, and the heading holds itself. New is
what the engine can do for that.

- **Power needed** is that of momentum theory for the lift, plus a part for the blades, plus the drag of the body. The last one is chosen so that level
  flight at `MAXSPEED` takes all of it. **Power there is** follows from `PROPELLR` and the density of the air. `PROPELLR` is what the gears hold, and `REFACRUS`
  the altitude up to where the engine has all of it. `PROPEFCY` is the ideal power of a hover divided by the real one, with all fuel and nothing loaded.
- So a heavy helicopter can't hover high up, and it can when it moves, because the rotor gets fresh air. Near the ground it needs less (Cheeseman and Bennett).
  When a tandem flies fast one of its rotors is in the air that the other has pushed down, so both need nearly twice as much for the lift. How that begins is guessed: it never needs more
  than in a hover.
- Full throttle climbs as fast as the power allows, and only the power ends the climb. A V-107 with 19,000 lb still climbs 100 ft/min at about 15,000 ft, which is the service ceiling that
  Jane's has (1977-78, page 131).
- But who asks for a height holds it at any price, and the rotor pays that with its speed. When that gets less than 95%
  the stick leans less and less, as a careful pilot does, or an overloaded helicopter would fly into the ground. He asks for 1.2 times the weight at most then, which is guessed: with more
  the rotor gets so slow that the stick does nothing anymore, and nobody gets away from there.
- **Vortex ring**: who sinks fast and nearly straight down falls through his own air, and more throttle doesn't help. To fly forward does. It begins at 0.45 times the speed of the air that
  the rotor pushes down in a hover, ends at twice that, and nobody has it who flies forward at 0.95 times that (NASA/TP-2005-213477, table 4). In it a helicopter falls 1.5 times as fast as that air,
  11 m/s for a V-107 and 22 for an AH-64. The view shakes, one hears it, and the HUD says `VORTEX RING`.
- Half of the throttle of a hover never gets there: it lands softly from any height, also in the gusts of 8 m/s of wind and with a turbulence of 1, because the throttle asks for sinking through
  the air and not over the ground. Only a stronger gust from below can begin one: with a turbulence of 2 a V-107 had some damage in 5 of 40 landings, and was lost in one of them.
- All of the throttle down lands softly from 50 m too, but from 60 m on for a V-107, 80 to 90 for AH-1 and UH-60 and 110 for an AH-64 it ends in a vortex ring and a wreck. That is what is
  harder than before, all the rest a player does with the same keys.
- **Rotor speed** is new state. It drops when more power is asked for than there is, and then the tail rotor can't hold the nose, which turns to
  the right. Thin air alone never turns it. A helicopter with two big rotors, like the V-107, only sinks. On the ground it runs out within a minute when the throttle is down, and needs some
  seconds before it lifts again.
  It isn't sent over the network: others see a rotor that turns as fast as it should in the air, and as the throttle says on the ground.
- **Autorotation**: without fuel the air that comes from below turns the rotor. It sinks steadily, slowest with some speed forward, and what is
  in the rotor is enough for one soft landing with the throttle pulled up near the ground. The throttle is the lever for the angle of the blades then: down lets the air turn them, up spends what
  is in them. Who loses the engine in a hover and has no speed is lost, as in reality.
- **Radius of the rotor**: no key has it. It's the reach of the largest part that spins (CLA 3) with its children in the model. A second one that
  is at least half as large makes it a tandem. If that gives nothing between 40% and 100% of `HTRADIUS`, it's 65% of that. The models have 6.58 m for the AH-1 (6.71 m is real), 6.33 m for the
  AH-64 (7.32), 8.25 m for both UH-60 (8.18) and 7.72 m for the V-107 (7.62), whose blades would be 0.1 m without the children of the hub. The real ones are half of the diameters in
  AD-A128532 (Appendix B), AD-A170594 (Appendix B, pdf page 64), AD-A180181 (pdf page 20) and Jane's 1977-78 (page 131), whose addresses are at `TIP_SPEED` in `src/helicopter.cpp`.
- **Missiles**: `AGM65` weighs 300 kg, and no helicopter carries that one. On a helicopter it weighs what an AGM-114 of an AH-64 does, 45 kg. With 8 of 300 kg an AH-64 with real
  numbers never gets higher than 9 m, and the rules don't allow to change what its file loads.

The Harrier hovers as before. With its real weight and thrust it can do that only with little fuel and few weapons. So one that begins in the air without speed, by a mission or a script, has only
as much fuel as it can hover with, as if it had burnt the rest: an AV-8B without weapons 2,200 kg, and with those of its own file 950 kg. If that isn't enough for a minute, because it carries too much or is too high up, it begins on its
wings, 1.3 times as fast as it stalls and with full throttle. Its weapons stay. It takes off vertically with 30% of its fuel and not with all of it, with more it rolls. No scenery or mission of the original
files begins with one in a hover.

## Computer pilots

They already ask the flight model what an aircraft can do (`aircraft_stall_speed()`, `aircraft_calc_thrust()`), so much follows by itself. What has to change:

- `pilot_steer()` counts on the springs of `_turn()`. It has to know that they are weaker with loads, and that the roll depends on the speed.
- Who pulls up from a dive has to begin earlier in a big aircraft, whose nose follows the stick seconds later.
- It adds the rudder against the pull of the propeller, and keeps the stick below the stall in gusts too: it asks for 85% of the critical angle at most, and for
  less while it rolls, as much as the half that goes down has more. It also rolls no harder than that half can stand. Gusts of 5 m/s stall none of the first ten types.
- Where a stronger gust stalls it and a wing drops, the ailerons go with that wing until it flies again. Against it they would hold it in a spin.
- What it can climb is through the air. In air that sinks faster it sinks too, and doesn't get slower and slower.
- In a fight it bends a steep climb down while it still has the speed for that, and it pulls hard when the ground ahead is nearer than a gentle climb can clear. It looks at the
  ground each half second of its way, because a ridge fits between 2 and 4 seconds. A wingman who follows his leader in a dive pulls up by himself.
- Two that turn equally well turn back to each other in the same time, meet head-on and do that again until the fuel is gone. So after a minute who is higher passes 1.5 radii of his circle beside the other one, and turns in
  2 radii before him. Of 640 duels of 10 pairs 58 have no winner after 10 minutes and 20 end with both dead, without this it was 83 and 45. If he does so from the first pass on it's 15 of 320, but then a MIG-23 beats an F-15C.
- Who fights near a mountain has to know how wide his circle is. The wings also carry him in it, so of 1.3 g only 0.8 turn him.
- Pilots who wait for thrust have to give throttle earlier, most of all in a landing that goes wrong and in a formation.
- `Pilot::returns_to_base` and the fuel for that have to fit the real consumption.
- Approaches end in the weaker wind near the ground.
- They look for a runway that is long enough to take off from. With the switch on they know that the flaps come out for that, and that drag takes a part of the thrust, which is most of it in a weak propeller aircraft.
  A CONCORDE isn't a Harrier for them, though its nose has the key of a nozzle. On a runway that is just as long as they want all 83 that they fly are in the air before its end, an ARCHER with 112 m left and all others with more.
- Who comes on a runway in the wrong direction takes some more of it to line up, more for a longer aircraft. With the 60 m of before an A320 snaked along all of it.
- The way down to a ship is 5 degrees steep and has no flare, which would miss the wires. With real landing speeds they touched with 5.3 to 7 m/s, and more than 5 costs strength. So they come in flatter, sink 3.5 m/s,
  and aim 15 m further, or they would be too low above the end of the deck. All 83 catch the wires of three carriers without damage, only the slowest three were tried on just one.
- With a tail wheel they hold the tail down, because the wheel steers better than the fin, but only as far as the wings carry less than 80% of the weight before they fly and 90% after a landing. With more they hop. When
  they let it up at 0.9 times the stall speed after a landing, HURRICANE and FW190 left the runway in 5 m/s from the side. Who has a nose wheel pushes it down. When the wheel is up they ask for the sideslip that
  turns the nose as fast as the wheel would. So all 13 types that were tried stay on the runway in 10 m/s from ahead and 5 from the side, and all but the B-29 in 10 from the side.
- In rough air they brake the fall all the way down to the ground, and give throttle where the air sinks with them.

Retuning them is the largest risk of all this. A pilot never gets other physics to make a test pass.

## Tests

- **Off is as before**: before anything changes, a new test flies the aircraft of the fixtures through turns, a stall, a landing and a hover, and its
  numbers are recorded from the code of today. They have to stay. For the original aircraft a tool compares two builds, its numbers aren't committed.
- **All old tests of flight, pilots, fights, modes and missions run twice**, with the switch off and on. Those that say what isn't true anymore with it on (no
  spin, endless power) get a second version. The other old tests run with it off, tests and harness say so by themselves.
- `test_realism.cpp`, with the fixtures: files laid over others, the switch and when it counts, thrust and fuel by altitude, a loaded aircraft that
  rolls slower, wind by height, still air that stays still, a hill, the swing at take-off, a Harrier that begins in a hover. `test_helicopter.cpp` has the power of a hover,
  what is too heavy for it, vortex ring, autorotation, and landings of the original ones with the throttle down.
- **Spin**, with a stick that goes beyond the stall: full stick and rudder at the stall make at least two turns within 20 seconds, but not a B747, a C-130 or a B-52,
  which are too heavy for that. The nose goes around too, and the airspeed stays below 1.7 times the stall speed. Rudder against it and stick forward end it within
  two more turns, and so does letting go, of all types and with full throttle too. Who holds that for some seconds more doesn't stall again. With a limiter the
  stick alone never stalls it, back or forward. After a spin that one lets go of a B777 takes the longest to fly again, 4 seconds.
- `test_assets_realism.cpp`, with the original files: a table of what each type can do, with its weight, altitude and source. Tested are the stall speed, the top
  speed at its best altitude, the first climb and the run to take off. The sustained turn of fighters and the top speed at the sea are tested where there is a source. Of
  helicopters it's the top speed, the climb and the highest hover. How fast it rolls and its angle in level flight are tested where a source has
  them too. All within 10%. A number that no public source has is left out with a comment, and a type with fewer than three isn't done. The numbers are in
  `tests/realism/`, one or more files that the test reads when it runs, see the README there. It has 483 numbers of 71 types that are tested, and 122 more that are only printed, each with the reason.
- Many numbers of the rarer types are published without a weight. A top speed, a climb or a load then takes the one that the same source calls normal, or else the empty weight, the pilot and half of the
  fuel, and the line says so. A stall or a run without a weight is only printed.
- **All take off**: computers get every original aircraft into the air from a runway of 3 km, with the switch on and off.
- **Missions**: `test_assets_winning` has to win what it wins today. If it doesn't, the pilots change and not the missions.
- **Network**: a client whose own switch is off flies realistically with a server that has it on, and has his own setting again after that.
- **Speed**: a step of the simulation with 20 aircraft takes at most 1.3 times as long in a Release build.

## Order of the work

One pull request, and in it at least one commit for each step. After each one all tests pass.

1. Record the flight of today. The switch, the files laid over others, menu, scripts, network.
2. Energy and engines, with the numbers and the table of the first ten types.
3. Stall, spin and buffet.
4. Wind and air.
5. Propellers.
6. Helicopters and the Harrier.
7. The other 62 types.
8. `AGENTS.md`, `README.md` and this page. "An arcade game" isn't true anymore, and "Don't add a factor to make something feel right" is then about the flight
   with the switch off.

Steps 3 to 6 may change what the types of step 2 can do. The table of the tests shows it, and their numbers are corrected again in that step.

## What isn't known yet

- What a TU-160 can do. With its published top speed and its run at 275 t it climbs 111 m/s and not 65, and nobody tells the thrust or the weight of that climb. `tests/realism/airliners_and_heavies.txt` has all that was found.
- What the rarer types can do beside their three numbers. F-18C, EUROFIGHTER, F-22, DRAKEN, F-1, T-2, T-4, F-117A, B-2, CONCORDE, MIRAGE2000, TORNADO, KFIR, AMX, SU-22, SU-24 and G4M have no more that can be tested. The third
  one of a TORNADO and the angles of a CONCORDE are near what their files say anyway. An F-2 has some numbers of an F-16C, an MU-2S those of an MU-2K, and an F-4EJ those of an F-4E. How a B-2 lands follows from its other numbers.
- How fast most types roll. Where nobody has published it, `MXIPTROL` is the one of the original file. All types keep the span of the original file, because no key has it alone.
- Why some climb better than published where they do the rest right: A300 31%, E-2C 25 to 31% up high, HAWK and CONCORDE 20%, B737 16 to 19% at the sea, A320 15% and B777 12% at 20,000 ft. Others climb worse, a B767 by 15%, a B737 by 21% and a
  B777 by 13% at 30,000 ft. A U-125 is 23% too slow at 35,000 ft. All these are printed and not tested, and so are runs whose source has no weight.
- What a CONCORDE and an F-22 can do slower than they cruise. Nobody has published how fast they are near the sea without afterburner. With the peak at Mach 1.1 an F-22 reaches Mach 1.06 near the sea without afterburner and not 1.26 as without the peak. A CONCORDE still reaches 1.33 there and
  not 1.54, because its drag is small and the engine would overcome no higher peak at 11 km with full tanks. At 30,000 ft it needs its afterburner to get faster than Mach 1.07, as the real one does from Mach 0.93 to 1.7.
- How to get higher with a B-52 and an S-3. Where their manuals have the last 100 to 560 ft/min they sink 200 to 600 ft/min, because high-bypass engines of the formula lose more of their thrust up there.
  A T-400 climbs 36% better than published, and a CONCORDE needs 10 to 13% less of a runway.
- How much fuel an A6M5 and a G4M need at full power and an F-22 with afterburner. Nobody has published it, so they have what is typical: the two 0.66 lb/h for each horsepower,
  which is the mean of FW190, HURRICANE, P-51 and Spitfire, and the F-22 1.80 lb/h for each pound of thrust, that of F-15, F-16, F-18C and F-18E.
- How to get the fuel of a cruise right. The classes of engines are enough for what an aircraft can do, but not for that. F-15, A-10, F-5, B737, B767 and B777 burn within 10% of what is published.
  An F-16 burns 19% more, an F-4E 20%, a HAWK 24%, a MiG-21 40%, an AV-8B 41% and a CONCORDE at Mach 2 73%. An A320 burns 15% less, a B747 21%, an A300 29%, a C-130 and a T-400 31% and a U-125 45%.
  Piston engines have only one consumption too, so an A6M5 burns 49% more, a P-51 39% more, a HURRICANE 35% more and a Spitfire 17% less.
- How an F-104 can win against a MIG-21, or lose. It flies wide circles at 300 m/s around one that is half as fast, and neither stays behind the other: about two of three duels with guns have no winner after 10 minutes.
- How equal A-10 and SU-25 are. Slow and near the ground none of them gets behind the other, 39 of 64 duels have no winner. With the switch off it's 14 of 32.
- How to make the thrust without afterburner fall faster with the altitude. The formula is up to a quarter off for an F100, and an F-15 without afterburner is 16%
  too fast at 30,000 ft. With a drag that is right there it would be too slow near the sea.
- How to tell ailerons that get heavy from others. A Spitfire rolls best at 200 mph and half as fast at 390, but `MXIPTROL` is for all speeds above the one where
  the wings reach the allowed g. So it's 30% too slow below that and more than twice too fast in a dive. A P-51 fits.
- How much energy is in a rotor (2.5 seconds of a hover), how fast the nose turns when the tail rotor gets too slow, and how much of the power the blades take (0.2, which fits the manuals of all four). When a vortex
  ring is complete (1.1 times the air of a hover) is guessed too, and what a Harrier keeps in reserve (3% of its thrust).
- Why an AH-64 climbs 9% slower than its manual says and hovers up to 9% higher. One wants more power and the other less. The rotor of its model is 14% too small, which `PROPEFCY` makes up for.
- What the UH-60J can do. It has the numbers of the UH-60A.
- How high helicopters get. No blade stalls in thin air, so AH-1, AH-64 and UH-60 with the weights of the tests still climb 100 ft/min at 20,000 to 23,000 ft, and light ones get to 8 km and more. We have a source
  only for the V-107.
- How a light aircraft gets through a thunderstorm. None of 36 PIPER_ARCHER, C172 or ECLIPSE that circled 800 m high for three minutes was lost in gusts of 10 m/s, but where
  the air sinks faster than it climbs an ECLIPSE came down to 73 m. That was before ARCHER and ECLIPSE had numbers of ours.
- How to keep all fighting pilots off a mountain. Of 224 aircraft in 44 fights at SMALL_MAP an A-10 and a MIG-21 flew into it, which came out of a dive right in front of a slope that is steeper
  than they can climb. With the switch off it's two as well.
- How to land and take off with a B-29 in 10 m/s from the side. The pedals give 5 degrees of sideslip and the wind alone makes more, so computers are up to 30 m beside the middle of the runway then, which is 45 m wide. A Spitfire
  just stays on it with 22 m. With the switch off types with a tail wheel leave it by 76 to 243 m in half of that wind.
- How to land softly in rough air. In 10 m/s with a turbulence of 2 one of 208 landings of 13 types brought some damage, a B747 that touched with 5.4 m/s, and 47 do with the switch
  off. With a turbulence of 3 it's 10 of 312, and one of these, a G4M, was lost.
- How it feels. Tests can't tell, somebody has to fly it. Nobody has seen yet how much the view shakes, 0.3 degrees at most, or heard the rumble.
