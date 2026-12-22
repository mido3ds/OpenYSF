# OpenYSF
A [ysflight](https://ysflight.org/) clone, for learning and fun.
Aims to be backward compatible with ysflight assets

![screenshot](./screenshot.png)

# Assets
OpenYSF uses assets from the original game.

1. [Download ysflight](https://ysflight.org/download/)
2. Copy all Ysflight files into `<repo>/assets`, so you end with `<repo>/assets/aircraft` and `<repo>/assets/ground` and so on

Or keep them where they are, and tell OpenYSF by one of:
- `open-ysf --assets <dir>`
- the environment variable `OPENYSF_ASSETS_DIR=<dir>`
- `cmake -DOPENYSF_ASSETS_DIR=<dir>` when you build

# Build Dependencies
- cmake 3.21.0
- C/C++ compiler (MSVC/Clang/GCC)
- OpenGL
- (Linux) Zenity

```sh
cmake -S. -Bbuild

cmake --build build --target open-ysf -j

./build/bin/Debug/open-ysf
```

# Tests
```sh
cmake --build build -j
ctest --test-dir build -j

# only some of them
./build/bin/Debug/open-ysf-tests parser
```
Tests that need the original game files are skipped when the files are missing.

# License
TODO

I (mido3ds) do NOT own the name `ysflight` and do NOT claim ownership of any of `ysflight` assets.
But, I (mido3ds) own the source code in this repo (without the empbedded dnm/fld/srf/dat/stp files).
