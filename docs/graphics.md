# Graphics

What the graphics of OpenYSF are, and why. The files of YSFLIGHT only have flat colors and a height every 300 to 2000 m, so
everything else on these pages is made by code so far. Pictures and models of our own may be added to it, see [Our own assets](#our-own-assets). Nothing is copied from YSFLIGHT,
and its formats get no new key or token.

## Decisions

| | |
|---|---|
| Look | Semi-realistic |
| Source of detail | Code, and textures and models of our own where they look better or are less work. A picture that a scenery brings (`TEXMAN`) wins over both |
| Interface | SDL_GPU of SDL 3: Metal on macOS, Vulkan on Linux and Windows. OpenGL is gone |
| Speed | High runs at 60 pictures per second at 1920x1080 on a Mac mini M4, Low at 120 |
| Slow computers | Quality levels of one renderer (low, medium, high). What is solid is the same on all of them |
| Mountains | Finer than the file. The heights of the file stay, flat land stays flat, and physics, pilots and network use the finer shape too |
| Colors | Natural. Color, height and slope decide what grows or lies there, the color of the file only tints it |
| Coasts | Bent, with beaches, at most some hundred metres from the line of the file, never near runways and buildings. Physics uses the same line |
| Sea | Waves only to look at, level for physics, ships don't roll |
| Trees | About a third of the land is forest. To touch one is always a crash, for aircraft and vehicles. Weapons and gunners ignore trees |
| Villages | Few and small, on flat farmland, with small roads and lit windows, not within 2 km of a runway, on small islands or in deserts. Solid like trees |
| Hour | Any, chosen before the flight. It doesn't go on. Missions by `DAY` begin at noon and those by `NIGHT` at midnight |
| Clouds | Volumes that one flies into, lit by the sun, with shadows on the ground |
| Aircraft, ships, buildings | Colors of the files, and their shape as the base: it may get rounder, and parts that they leave out, like the inside of a cockpit. Materials by code or by textures of our own |
| Smoke, fire, trails | As before, with the new light, and [what is stirred up from the ground](#near-the-ground) |

Not part of it: rain and snow, seasons, ray tracing, ships that move with the waves, a time that goes on.

## Rules

- What code invents follows only from the scenery: the same trees, houses, coasts and heights on every computer and quality level.
- A mission of the original files must stay as winnable as it was.
- What only changes the picture, like a rounder shape or a texture, changes nothing of the simulation: aircraft collide by the collision models of the files.
- `.yfs` files only know day and night, so a mission that is saved loses its hour.

## Our own assets

Since 2026-12-26 the repository may have textures, models and other files of our own. Before that all detail had to be made by code.

- They are in `art/`, never in `assets/`. That has the original files of the user, which are never changed and never committed.
- `art/README.md` lists each file with who made it, where it's from and its license. It has to be our own work, or under a license that lets everybody pass it on, like CC0. Nothing is
  copied or traced from an original file.
- The game runs without any of them, with the picture that code makes, and a broken one logs a warning. Tests of the simulation don't need them.
- A page in a browser downloads all of them, so each has to be worth its size there, and phones may leave out big ones.

## Mountains

Between the heights of the file lies a smooth surface through all of them, and in it are gullies: waves that run down the slope, four
sizes of them, each half as wide as the one before and bent by it. How deep they are follows from the slope, so plains have none. The
idea is that of the erosion noise that many write about, the code is our own. A cell of 1500 m gets 32 quads along each side near the
camera, and fewer far away. The simulation computes the same triangles for the three corners that it needs.

## Coasts and water

The files have coasts as polygons with edges of many kilometres. What one sees at a place is what the file has some metres beside it, and how
far that is changes from place to place, so straight edges get bays and capes. Near runways, roads, buildings and mountains it goes down to 0.

All flat land and water is drawn to five pictures around the camera, seen from above. From these a shader finds the distance to the coast, for
beaches, shallow water and surf, and how open the sea is, for the height of the waves. The simulation asks the polygons of the file at the same bent
place. Waves are a picture of many sines in four sizes that glide over each other. Those that are too small for a pixel make the
water rough instead, which widens the path of the sun, as in "Real-time Realistic Ocean Lighting" by Bruneton, Neyret and Holzschuch.

A strip that changes its color from land to water has its coast where the areas of the file (`PST` with `AREA`) end, or in its middle if
they say nothing. Elsewhere pictures and areas of a file may disagree, most in HAWAII: there is land under water that one sees. It stays so.

## Trees, fields and villages

Two sums of smooth noise say what grows at a place: above one limit of the first there is forest, above one of the second there are fields,
up to 1400 m above the sea.
A grid (`LandMap::Cell`) keeps both away from all that somebody has built, from runways and the ways down to them, from roads and starts, and
from land whose color is sand, rock or snow. The GPU makes the ground of it, and the simulation takes the same function for the trees.

A tree stands in each square of 8 m where there is forest, at a random place in it, and all random numbers follow from the place. The trees of a
square of 256 m are made when somebody comes near, by the simulation or the picture, whoever asks first. Near ones have balls of leaves or
branches with needles, far ones a single picture, and beyond 1 to 3 km the ground only looks like a forest from above.

Each square of 5 km tries some places for a village: level farmland, 2 km from runways, and no small island. A main street, up to three side
streets and 10 to 40 houses along them come from random numbers of that square.

What a mission, a game mode or a player brings gets a clearing, because no file knows of our trees.

## Clouds

A layer has a bottom, a top and a coverage. A map of 65 km, which repeats, says how much cloud there is at each place, and the coverage decides from which
value on there is one. That is all the simulation knows. The picture adds billows of 300 m and less by noise in three dimensions.

Rays go through the layers from each second or third pixel, with short steps inside of clouds and long ones outside. At each step a few more towards the sun
tell how much of its light arrives. The result is light, how much it hides, and the mean and spread of the distance. Everything drawn later takes from these
what is nearer than itself: aircraft vanish slowly in a cloud, mountains stand out of a closed layer, and the small window works in the same way.

Shadows on the ground are a picture of the same 65 km, seen from the sun, with the altitude at which the light gets lost.

Quality levels change the number of pixels and steps, not where clouds are.

## Near the ground

A tyre stands still in the air and smokes on asphalt until it turns as fast as the ground goes by: the faster and harder the landing, the more. On open ground wheels throw up dust from 30 km/h on.
Below who hovers, on a rotor or on nozzles, a ring of dust or spray flows outwards, up to about two spans high. Who flies faster than 180 km/h and lower than about 15 m over water has a curtain of spray behind the wings.

Dust has the color that the file gives the ground there, paler, because the ground takes little of it too. Grass gives half as much as sand, and what somebody has built nothing. All of it is gone after 4 seconds,
so nobody lands in the smoke of the one before. Detail Low has none of it. Sizes and amounts are guessed.

## Materials

Files only say which color a face has. Aircraft, weapons, vehicles and ships are painted: about 4 % of the light is mirrored, more when one looks along
the surface, as Fresnel says. That is the sky or the ground in the direction of the mirror, by the same tables that draw the sky, and a highlight of the
sun by the model of Cook and Torrance. Black faces are rubber and mirror nothing. What can't move by its `.dat` file and has no gun is a building, and bare: stains and streaks of
rain on their walls, and dirt where they stand on the ground.

Paint has a surface (`paint.glsl`), from Detail Medium on. Panels lie between planes across the length of the model, and across its height or width between two of these, each a little
bigger or smaller than the next and of another shade. Because they are planes in the whole model, a line goes on over the edges of faces and meshes and never moves on them. Behind each line the
air draws dirt out to streaks. Soot lies behind the exhausts and at the muzzles of guns: flames (`CLA` 2) begin where an engine ends, without any it's what is black and looks back, and
piston engines have it behind the propeller. What is smaller than a pixel fades to its average. Vehicles and ships only get plates, and weapons nothing.

Damage tears holes into an aircraft, at every level of Detail: bare metal around them, soot that the air has drawn back, and the dark inside behind them. The first hits leave a scar behind the
nose, and each part that breaks (`Damage::broken`) has its place: the outer end of the rear edge of ailerons, elevator and flaps, so that a piece is missing there, the wing root for the tank, the
end of an engine, the bay of the gear. All of them get wider with the damage. The places are always the same, on the same side, and
not where the hit was, because `Damage` doesn't know that. Without realistic flight no part breaks, so there ailerons, engine and elevator open one after the other, with each quarter of the
damage. A wreck has all of them.

No file has a word for glass. Blue faces are glass if all of that blue is less than a fifth of the model, and if they aren't a stripe along most of it. That is
right for nearly all canopies and windows, while the Blue Angels and the stripes of airliners stay painted. All types were looked at from the side and from
above, and six were wrong: the canopies of F-16C_THUNDERBIRDS and F-15DJ_EAGLE_SOTOAO were paint, because so much of these is blue, and the nose of the SU-27, a fin of
the MIG-23, a stripe on the engines of the T-400 and the stars of the P-51 were glass. `meshes_correct_glass()` has their names, and where their canopy is.

Edges are soft where the file says so (`R` of a vertex), also between two faces that have vertices of their own at the same place, because there one saw
the seam between two colors. A model that never uses `R` gets soft edges where its faces meet at less than 28 degrees.

Where that light says that faces are one round surface the shape of an aircraft gets round too (`src/round.h`), from Detail Medium on and only near the camera. Each line between two such
faces becomes a curve that begins along the surface at both ends, and the faces between the curves get more triangles, after the PN triangles of Vlachos and others (2001). Both sides
of a line take the same curve, so there are no cracks. A line stays straight if a face beside it has hard edges, shines, is transparent, or carries a marking or a corner of something else, if
its ends don't bend to the same side, if the other side belongs to another mesh, or if it runs along a narrow strip like the front of a fin. So the F-117A looks as before, and wings keep their edges. 87 of the 88 types have something that gets
rounder, most of all canopies, noses, cowls and the radar of the E-2C. Wheels and engine discs that the file lights as flat keep their corners, and so do cockpits, weapons and all that isn't an aircraft.

## Cockpits

74 of the 88 original cockpits have fewer than 60 faces: a floor and two bare walls, up to an edge below the eye. Code adds what they lack: seat, consoles with switches or a shelf for the throttle, stick, wheel or yoke, pedals, a rail along the
edge of the walls, and two hoops of a canopy if the file has no frame at all. The CESSNA_172R, which has no model, gets walls, floor and window posts too.

Which of them follows from the class of the aircraft: fighters have a stick and the throttle at the left, helicopters a lever beside the seat, cabins a yoke for each pilot and throttles between them, light aircraft wheels that come out of the board.
Where they are follows from the model: rays from the eye measure where its walls, floor and board are. A part that would touch the model, hide a gauge or stand in the picture ahead is moved, and left out if there is no place for it.
So the pilot sees as much of the runway, the target and the gauges as before. A test looks through the eyes of all pilots to be sure.

Stick, pedals and throttle move as the controls do, whoever flies.

The sun comes in through the canopy, and only what the cockpit consists of hides it: a depth picture of the cockpit alone, 4 m wide around the eye of the pilot, so a texel is 2 mm. It turns with the aircraft, or edges of shadows would crawl over
the board. Some of the sun comes from everywhere, because lit walls and the canopy scatter it, or switches in the shadow would be black. The gauges shine by themselves in all that. At Detail Low there is no such picture, and a third of the sun
is everywhere.

## Windows and doors

Most buildings of YSFLIGHT are plain blocks. `src/facade.cpp` finds their walls when they are loaded and puts cells of 3 x 3.2 m on them, `facade.glsl` draws
a window, a door or a part of a gate in each. That is off at Detail Low.

- A building is one mesh that can't move or shoot, has at most 60 points of `STRENGTH`, few faces, and walls that stand upright. So bridges, rocks, ships, radars,
  cooling towers, targets with a cross and shelters have none. No list of names is needed for the 108 objects of YSFLIGHT.
- A cell is used only if all of it lies on the wall, nothing stands before it, and there are 2.5 m of room behind it. So no window is cut by a corner or
  a roof, and rows are level on all walls, because they count from the ground.
- Dark or blue faces of the file are its own windows. If it has some the rest of the wall stays as it is, and big ones get frames and floors. One that is
  wider than 8 m, higher than 6 m and begins at the ground is the gate of a hangar, which gets sliding panels, and the walls one row of windows high up.
- Blocks above 50 m have offices with windows side by side, all others have single ones. A third of them is lit by night.
- How much of a pixel is glass is calculated and not sampled, so nothing flickers from far away. Glass, wall and lamps are mixed as the eye sees them, as the
  samples of an edge are, so a building doesn't get brighter where its windows are too small to see.

## Glow

The eye sees light around the sun, fire, flames of afterburners, lamps, and a little around windows that are lit by night. That is off at Detail Low, and takes
half a millisecond at 1920x1080 at the others.

- What shines says so in the alpha channel of the picture, which nobody else needs. A threshold would take white clouds, snow and walls in the sun for lamps,
  because the colors of the picture are those for the eye already.
- `src/glow.cpp` makes a smaller picture of only that, spreads it, and adds it before the HUD is drawn, which stays sharp.
- By day it's less than half as strong as by night. How strong and how wide it is, is guessed.

## Corners

Less light of the sky comes to the ground below a parked aircraft, to the foot of a wall, below wings and between fins (ambient occlusion). That is only at Detail High,
because it takes 0.2 to 0.9 milliseconds at 1920x1080 and one sees less of it than of anything else here.

- `canvas.cpp` draws the depth of all that isn't transparent once more, to a picture half as wide and high. The depth of the big picture has several samples for each pixel, and neither
  SDL_GPU nor WebGL lets a shader read that.
- `corners.frag` looks at 11 places around each pixel, up to 3 to 12 m away. Only what is that near counts, so nothing has a dark edge in front of the sky or the land behind it.
- The shaders take it off the light of the sky alone, before the air and the clouds are put in front. So it's strongest in the shade and below clouds, and doesn't show in fog.
- What isn't in that picture, like glass, leaves and the inside of a cockpit, keeps all of its light.
- It only knows what is in the picture: an aircraft hides less of the ground when one sees it from right above. How dark corners get is guessed.

## Steps

1. SDL 3 and SDL_GPU, with the same picture as before
2. Light and sky
3. Ground and mountains
4. Sea and coasts
5. Trees, farmland and villages
6. Clouds
7. Materials of aircraft, ships and buildings
