# What each type can do

`test_assets_realism_types` compares every type of `realism/aircraft/` with these published numbers, all `.txt` files here together. It reads them when it
runs, so nobody has to build anything after a change, and prints what a type does beside what it should:

```
OPENYSF_REALISM_TYPES=f16,f15 build/bin/Debug/open-ysf-tests test_assets_realism_types
```

A file has any number of types:

```
TYPE f16 "F-16C_FIGHTINGFALCON"
stall     26000lb  0ft      -       clean               130kt      # <source: document, page>
turn      22000lb  20000ft  0.9M    clean,ab            12.45dps   # <source>
run       155000lb 0ft      -       flap=0.5,power=0.9  3550ft     # <source>
info fuel 26000lb  30000ft  480kt   clean               2636lb/h   # <source, and why it isn't tested>
```

The name is the `IDENTIFY` of one aircraft that the file in `realism/aircraft/` is for. Then each line has what is measured, the weight, the altitude, the speed or `-`,
the configuration, the published value, and its source, without which the line is a mistake. All that isn't `info` has to be right within 10%, and
a type needs at least three of these. For helicopters that's the top speed, the climb and the highest hover. What no source has is left out.

| | Unit | |
|---|---|---|
| `stall` | speed | level flight at 1 g, without power |
| `top` | speed | fastest level flight |
| `climb` | `fpm` or `m/s` | at that speed, or the best one |
| `run` | `ft` or `m` | from standing until the wheels leave the ground, with the gear down. The altitude has to be 0 |
| `hover` | `ft` or `m` | the highest altitude where a helicopter hovers, whatever altitude the line has. Without `wheels=` it's far above the ground |
| `load` | `g` | most that it holds without getting slower or lower, at that speed |
| `turn` | `dps` | the same as a rate, in degrees per second |
| `fuel` | `lb/h`, `kg/h` or `kg/s` | in level flight at that speed |
| `aoa` | `deg` | angle of attack in level flight at that speed, without what the engine lifts |
| `roll` | `dps` | how fast it rolls at that speed, with the stick all the way at its side |

- Weights are in `lb`, `kg` or `t`, lengths in `ft` or `m`, speeds in `kt`, `mph`, `km/h` or `m/s`, and `M` is the Mach number at that altitude. All
  speeds are true airspeeds, so convert indicated ones, and say from what.
- Configurations: `clean`, `takeoff` (flaps down), `landing` (flaps and gear down), `flap=<0 to 1>`, `ab` (with afterburner), `power=<0 to 1>` (part of
  all the engine can do), and for a `run` `nose=<degrees>`, the angle of attack that its pilots take off with if a source has it, else it's 15 at most. A
  `hover` can have `wheels=<height above the ground>`, such as `wheels=10ft`. Several are joined by a comma.
- The air is that of the standard atmosphere without wind.
