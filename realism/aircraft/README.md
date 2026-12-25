# Corrected numbers of aircraft

With "Realistic flight" on, the game lays these files over the original `.dat` files of YSFLIGHT when it loads an aircraft, see
[docs/realism.md](../../docs/realism.md). The original files stay as they are, and nothing here is copied from them.

A file looks like a `.dat` file and is for one type, whatever its name:

```
# where the numbers come from, if one source has most of them
IDENTIFY "NAME_OF_THE_AIRCRAFT"
IDENTIFY "NAME_OF_A_VARIANT"
WEIGHCLN <value with unit>   # <source: document, page>
```

- `IDENTIFY` is that of the original file. All variants and paint schemes that fly the same have a line of their own. No name may be in
  two files.
- Every other key replaces that of the original file, or is added. Allowed are the ones of the table `KEYS` in `src/realism.cpp`: mass,
  engine, fuel, wings, speeds, turning and landing. All of them are keys that original files have.
- Behind each number is its source: a document and the page. A number that is calculated says from what. None is from memory.
- Either all of `REFVCRUS`, `REFACRUS`, `REFTCRUS`, `REFVLAND`, `REFAOALD`, `REFTHRLD`, `WINGAREA` and `WEIGHCLN` are there or none of them,
  because the lift and the drag of the wings follow from all together. Helicopters are free of that.
- Some keys mean something of their own for a helicopter. `PROPELLR` is the power that its gears hold or its engines have, and `REFACRUS` is up to
  where they have all of it, above that it goes down with the density of the air. `PROPEFCY` is the ideal power of a hover divided by the real one,
  with all fuel and nothing loaded. The drag of the body follows from `MAXSPEED`, where level flight takes all the power. `FUELMILI` is for all of
  `PROPELLR`.
- A unit stands behind its number without a space: `kg`, `t` or `lb` for weights, fuel and thrust, `HP` for power, `m/s`, `kt`, `km/h` or `MACH`
  for speeds, `m`, `ft`, `km` or `SM` for lengths, `m^2` for areas, `deg` or `rad` for angles, and `%` for `INITFUEL`. A number without the unit
  that it needs is a mistake, even 0. `MACH` is always 340.29 m/s, the speed of sound at the sea.

What the type can do then is compared with published numbers, see [tests/realism](../../tests/realism/README.md). Numbers that nobody publishes, such as the
throttle in the cruise, are fitted to these and say so.

A file with a mistake isn't used at all, and the log says why. `open-ysf-tests realism` finds such files too.
