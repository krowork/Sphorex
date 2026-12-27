# Extending Sphorex

Part of the [Sphorex reference](REFERENCE.md).

A deep planet's ground can be made of other things than the biomes' and have other things standing on it, from a program that uses the library, without changing it. [`examples/lava_planet.cpp`](../examples/lava_planet.cpp) does all of what follows: lava on the high mountains, a material of its own, where nothing grows. It is built and run with the tests.

## In a project of its own

Once installed (`cmake --install build --prefix <folder>`), the library is found as a CMake package, with that folder in `CMAKE_PREFIX_PATH`:

```cmake
find_package(Sphorex REQUIRED)
target_link_libraries(my_planet PRIVATE sphorex::procgen)
```

## The parts of a planet

`build_deep_planet()` takes a `DeepPlanetParts` ([`deep_planet.hpp`](../include/sphorex/procgen/deep_planet.hpp)), with a function for each part that can be another:

| Part | What it is | By default |
|---|---|---|
| `surface` | A `DeepSurface`: what the top of the ground is made of, place by place ([`deep_material.hpp`](../include/sphorex/terrain/deep_material.hpp)) | `BiomeSurface` |
| `cover` | A `DeepCover`: what stands on the ground ([`deep_cover.hpp`](../include/sphorex/terrain/deep_cover.hpp)) | `GroundCover` |

Each is called once, with the planet made so far (its models, its climate, its valleys and its waters) and the part it would have by default. It returns that one, another in its place, or one that holds it and changes some of what it says:

```cpp
using namespace sphorex::procgen;
using namespace sphorex::terrain;

DeepPlanetParts parts;
parts.surface = [](const DeepPlanet&, std::shared_ptr<const DeepSurface> standard) {
    return std::make_shared<const LavaSurface>(std::move(standard));
};
DeepPlanet planet = build_deep_planet(config, deep, "cache", nullptr, {}, parts);
```

What a part must keep to:

- **Its functions are called from several threads at once**, and always say the same of the same place: neighbouring chunks, and the levels of detail of one place, are made apart and have to agree.
- **Its bounds hold.** `max_under_m()`, `max_over_m()` and `reach_m()` tell the terrain which chunks it need not look into: bounds that are too small leave holes in the ground or cut what stands on it; bounds that are too large only cost time.
- **Its `name()` changes with what it does.** The edits kept in a folder are of one ground, and those of another name are refused.
- **A cover speaks of three distances**: pieces near the eye (`places()`, `grow()`), crowns farther off (`canopy()`) and only their colour from afar (`far_top()`). One that leaves something out does so in all three.

`same_ground()` compares configurations and knows nothing of the parts: with other parts, build the planet again. Given the one before as `previous`, it keeps its models, and the valleys and the rivers do not depend on the parts, so those in the cache still serve.

## Materials of one's own

A cell holds a byte. Those under 128 are the library's, which adds its new materials there; those from 128 (`kFirstOwnMaterial`) on are never used by it, and stay free in the files of edits too:

```cpp
constexpr DeepMaterial kLava = own_material(0);   // 0 … 127
constexpr DeepMaterial kBasalt = own_material(1);
```

They are solid and opaque; for something else, set their `ContentKind` in `ChunkStoreConfig::kinds`, or in those given to `build_chunk_mesh()`. Their colour is for the program that draws them to choose: the vertices of a `ChunkMesh` carry the byte. The viewer only has colours for the library's.

## What cannot be another yet

- **The pieces** (`PieceKind`: trees, bushes, stones) and which stand in each biome are fixed. A `DeepCover` can grow others of its own, cell by cell.
- **The relief** (`DeepRelief`) is changed by its parameters only. The terrain passes over whole chunks by exact bounds of its height, which another relief would have to give as well.
