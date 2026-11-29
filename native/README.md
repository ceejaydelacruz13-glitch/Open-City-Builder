# Open City Builder: the native build

This folder is the playable native game: a C++20 decompilation of the original that builds and runs on Linux with
SDL3 and OpenGL 3.3. It is built on [DeSCAi4](https://github.com/CadenKalez/DeSCAi4) by CadenKalez and contributors,
a hand-written decompilation of the later Mac release (GPLv3). Starting from their work let this project move much
faster than it could have alone; we're grateful for it. Their README is kept as
[UPSTREAM-README.md](UPSTREAM-README.md). See the [main README](../README.md) for what plays today and what is still
missing.

No game data is included: the game reads your own copy's data folder and never changes it.

## Building and running

Needs clang with libc++, SDL3, libepoxy, FreeType, libpng and libmpg123; FFmpeg is optional (intro movies).

```bash
scripts/build_linux_game.sh                  # incremental; installs ../bin/open-city-builder
../bin/open-city-builder /path/to/game/folder
scripts/run_tests.sh                         # every unit test, about three minutes
```

The source layout, the tests and the rest of the technical notes are in the
[wiki](https://github.com/codingncaffeine/Open-City-Builder/wiki).

## License

GNU General Public License v3.0 (`LICENSE.txt`).
