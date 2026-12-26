# Maps

`maps/` has sceneries of our own, made from data of real places. `NICE` is the first one and a prototype: 100 x 130 km with the Côte d'Azur, the Maritime Alps and the plain of Cuneo.

The idea: heights, coasts and runways are real, and the game adds gullies, bent coasts, forests, fields and villages by code, as it does for the sceneries of YSFLIGHT ([graphics.md](graphics.md)). The files
are `.fld`, `.stp` and `.lst` with nothing in them that the original ones don't have. Buildings, ILS and lamps are ground objects of YSFLIGHT, named and not copied.

## Rules

- A map changes the simulation, so it's in `maps/` and not among what is only seen. Our tools make it, and nobody edits its files.
- A scenery with the same name in the YSFLIGHT files of the user wins.
- In a network game everybody needs the same map. Who doesn't have it is told so and leaves: "you don't have its scenery 'NICE'". Only the ground objects are compared, so nobody notices when only the heights
  differ. A map whose land has changed needs another name, until `WELCOME` has a hash of the land too.
- A replay or a flight that was saved on a map can't be opened without it.
- What a map is made of has to allow that we give it away. [maps/README.md](../maps/README.md) has the sources and the sentences that have to stay with the files.

## Make one

`tools/make_map.py` needs numpy, tifffile and imagecodecs, the game and its tests don't:

```sh
python3 -m venv <venv> && <venv>/bin/pip install numpy tifffile imagecodecs

# for each degree, here N43 E007
name=Copernicus_DSM_COG_10_N43_00_E007_00
curl -O https://copernicus-dem-30m.s3.amazonaws.com/${name}_DEM/${name}_DEM.tif
curl -O https://copernicus-dem-30m.s3.amazonaws.com/${name}_DEM/AUXFILES/${name}_WBM.tif

curl -O https://davidmegginson.github.io/ourairports-data/runways.csv
```

`maps/README.md` has the command that made each map, which takes some seconds. The files come from others: keep them out of the repository, each kind in a directory of its own, and run Python with `-I`.

- **Heights**: the mean of a part of each cell, because the data has trees and houses on it, and the mean of a whole cell makes round hills of the Alps. Land below 6 m becomes 0, there the game has villages and bends coasts.
  In the sea they are below 0, so that the ground meets the water at the coast.
- **Coasts** follow the water mask of the DEM, 18 m exact, cut into squares of 10 km.
- **Runways** have place, direction, length and width of OurAirports, and all cells that they touch are flat. Taxiways, aprons and buildings are invented. There is an ILS if a runway has lamps and no hill is in the way of 3 degrees.
- **The end**: heights go down to 0 on the last 3 km, and flat land and sea go on for 100 km.

**500 m** between two heights is the best for now. 250 m has sharper ridges, but takes 4 times the space.

## What the size costs

What a picture takes doesn't grow with the map: far away many cells are one piece, and only the land around the camera has its finest shape in the memory of the GPU. What still grows is in proportion to the number of heights: the file, the time
to load it, the memory of the simulation, and the triangles of the land map. A release build on an M4, memory while it flies without graphics:

| Map | Heights | Loads in | Memory | Picture of 1280 x 720, low settings, low in the mountains and 5000 m above them |
|---|---|---|---|---|
| `HAWAII` of YSFLIGHT | 2,900 | 0.28 s | 318 MB | 1.5 and 1.2 ms |
| `NICE` | 52,000 | 0.24 s | 295 MB | 1.4 and 1.3 ms |
| `NICE` with 250 m | 209,000 | 0.27 s | 358 MB | 1.4 and 1.3 ms |
| 300 x 300 km with 500 m | 361,000 | 0.58 s | 500 MB | 1.5 and 1.4 ms |

- These times say nothing about a phone. Compare a new map there with `HAWAII`, by `?fps`, and in Chrome on a computer by `?depth=slow`.
- Mountains cost more than the sea, because each pixel of them takes several pictures of land, and on browsers without `EXT_clip_control` (Firefox, and phones) ridges behind ridges cost too. `NICE` shows more of them than `HAWAII`.
- **No side of a texture is above 4096 pixels**, `TEXTURE_SIDE_MAX`. Browsers on Android make none that is bigger, and once all mountains of `NICE` were missing there. So a terrain has at most 4095 cells along a side, or it's drawn as in the file.

## Far above the sea

Levaldigi is at 379 m. What works there as at the sea: flat runways with their paint and lamps, ILS, regions, buildings, forests, fields, computers that take off and land. What doesn't:

- **Water**: lakes and rivers are only drawn, and only are water, at height 0. All others are land.
- **Villages** need the same (`scenery_surface_at()` has to say 0).
- `Primitive2D::is_in_map` and bent coasts are for sea level, so land has the edges of the cells.

## What is missing

- Cities. Nice, Cannes and Monaco are grass and fields. ESA WorldCover knows where they are, but the game needs a way to draw that many houses, and the files have no word for a city.
- Lakes, rivers and villages above the sea, see above. Where the real forests are.
- Roads and railways.
- On a map of 300 x 300 km: Lake Geneva and the lakes of Italy. Lone peaks like the Matterhorn are too round there. See below for what the size costs.
- Missions and gates of a race. The other game modes work.
