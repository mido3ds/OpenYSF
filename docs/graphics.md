# Graphics

What the graphics of OpenYSF are going to be, and why. The files of YSFLIGHT only have flat colors and a height every 300 to 2000 m, so
everything else on these pages is made by code. Nothing is copied from YSFLIGHT, and no new key, token or file is invented.

## Decisions

| | |
|---|---|
| Look | Semi-realistic |
| Source of detail | Code only: no texture files. A picture that a scenery brings (`TEXMAN`) wins over what code makes |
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
| Aircraft, ships, buildings | Shape and colors of the files, with materials by code: glossy paint, glass |
| Smoke, fire, trails | As before, with the new light |

Not part of it: rain and snow, seasons, ray tracing, ships that move with the waves, texture packs, a time that goes on.

## Rules

- What code invents follows only from the scenery: the same trees, houses, coasts and heights on every computer and quality level.
- A mission of the original files must stay as winnable as it was.
- `.yfs` files only know day and night, so a mission that is saved loses its hour.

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

## Steps

1. SDL 3 and SDL_GPU, with the same picture as before
2. Light and sky
3. Ground and mountains
4. Sea and coasts
5. Trees, farmland and villages
6. Clouds
7. Materials of aircraft, ships and buildings
