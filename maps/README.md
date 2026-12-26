# Maps

Our own sceneries, in the formats of YSFLIGHT. The game lists them beside those of the user, see [docs/maps.md](../docs/maps.md). Nothing here is copied from a file of YSFLIGHT.

`tools/make_map.py` makes all files in `scenery/`, so change the tool and not the files.

| Map | What | Made by |
|---|---|---|
| `NICE` | 100 x 130 km: Côte d'Azur, Maritime Alps and the plain of Cuneo, with a height every 500 m. Airports of Nice, Cannes and Cuneo Levaldigi | `python3 -I tools/make_map.py NICE --center 44.015 7.25 --size 100 130 --spacing 500 --magvar 3 --heights <directory> --runways <directory> --airport LFMN=NICE --airport LFMD=CANNES --airport LIMZ=LEVALDIGI` |

These maps are for a game and not for navigation.

## Where the data is from

**Heights and coasts**: Copernicus DEM GLO-30 (COP-DEM-GLO-30-F), tiles N43 and N44, E006 and E007, with their water masks, from the bucket `copernicus-dem-30m` of AWS. Made smaller, bent flat at airports
and at the border, and changed into the format of the game, which is an adaptation of it:

> produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved

> The organisations in charge of the Copernicus programme by law or by delegation do not incur any liability for any use of the Copernicus WorldDEM-30

Its [licence](https://copernicus-dem-30m.s3.amazonaws.com/Copernicus_DSM_COG_10_N43_00_E007_00_DEM/INFO/eula_F.pdf) lets everybody use, change and give away the data for free. Whoever gives away these maps, or something
made of them, has to keep both sentences with them, to bind those who get them to the same, and must not look as if the European Union, ESA, DLR or Airbus stood behind it. The data comes as it is, without any warranty.

**Runways**: [OurAirports](https://ourairports.com/data/), public domain ([Unlicense](https://github.com/davidmegginson/ourairports-data/blob/main/LICENSE)). It asks for nothing. Taxiways, aprons and where the buildings stand
are invented.
