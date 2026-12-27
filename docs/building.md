# Building

Part of the [Sphorex reference](REFERENCE.md).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -j8 --output-on-failure
```

Each test is a ctest test of its own (`sphorex_tests.<name>`, and `sphorex_viewer_tests.<name>` with the viewer), so `-j` runs them side by side and `-R` picks some by name; `-L sphorex_tests` runs those of one program. The programs also run on their own: `sphorex_tests [filter]` runs the tests whose name contains the filter, `--list` prints their names and `--only <name>` runs one. A new `TEST_CASE` reaches ctest when its program is built again.

CMake options:

- `BUILD_TESTING` (ON by default).
- `SPHOREX_WARNINGS_AS_ERRORS`.
- `SPHOREX_BUILD_VIEWER` (OFF by default), `SPHOREX_FETCH_RAYLIB` (ON) and `SPHOREX_RAYLIB_TAG` (`5.5`): see [Viewer](viewer.md#viewer).
- `SPHOREX_VIEWER_EXTENSION` (empty): a C++ file with a planet of one's own for the viewer to show, see [Extending](extending.md#in-the-viewer).

Without CMake:

```bash
g++ -std=c++20 -O2 -pthread -Iinclude src/sphorex/*.cpp src/sphorex/{terrain,star,climate,clouds,surface,procgen}/*.cpp tests/*.cpp -o sphorex_tests && ./sphorex_tests
```
