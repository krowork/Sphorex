# Extending Sphorex

Part of the [Sphorex reference](REFERENCE.md).

A deep planet's ground can be made of other things than the biomes' and have other things standing on it, from a program that uses the library, without changing it. Three examples do what follows, and are built with the tests:

- [`mushroom_wood.cpp`](../examples/mushroom_wood.cpp): giant mushrooms in the temperate forests, among the library's trees.
- [`lava_planet.cpp`](../examples/lava_planet.cpp): lava on the high mountains, a material of its own, where nothing grows.
- [`viewer_mushrooms.cpp`](../examples/viewer_mushrooms.cpp): the mushrooms in the viewer.

## In a project of its own

Once installed (`cmake --install build --prefix <folder>`), the library is found as a CMake package, with that folder in `CMAKE_PREFIX_PATH`:

```cmake
find_package(Sphorex REQUIRED)
target_link_libraries(my_planet PRIVATE sphorex::procgen)
```

## The parts of a planet

`build_deep_planet()` takes a `DeepPlanetParts` ([`deep_planet.hpp`](../include/sphorex/procgen/deep_planet.hpp)), with each part that can be another:

| Part | What it is | By default |
|---|---|---|
| `pieces` | A `PieceCatalogue`: the trees, bushes and stones, and where each grows ([below](#trees-and-stones)) | The library's |
| `surface` | A `DeepSurface`: what the top of the ground is made of, place by place ([`deep_material.hpp`](../include/sphorex/terrain/deep_material.hpp)) | `BiomeSurface` |
| `cover` | A `DeepCover`: what stands on the ground ([`deep_cover.hpp`](../include/sphorex/terrain/deep_cover.hpp)) | `GroundCover` |

`surface` and `cover` are functions, for what the catalogue cannot do. Each is called once, with the planet made so far (its models, its climate, its valleys and its waters) and the part it would have by default. It returns that one, another in its place, or one that holds it and changes some of what it says:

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
- **`Rock` is whichever rock is there.** Where a surface says `DeepMaterial::Rock`, the planet puts the kind its plates give the place (`DeepGeology`), unless its configuration has none (`rocks = false`). For a rock of one's own, a material of one's own.
- **Its `name()` changes with what it does.** The edits kept in a folder are of one ground, and those of another name are refused.
- **A cover speaks of three distances**: pieces near the eye (`places()`, `grow()`), crowns farther off (`canopy()`) and only their colour from afar (`far_top()`). One that leaves something out does so in all three. The two last are given the ground there (`CoverGround`), with how it lies in the relief; a piece asks the probe for that (`CoverProbe::lie()`).

`same_ground()` compares configurations and knows nothing of the parts: with other parts, build the planet again. Given the one before as `previous`, it keeps its models, and the valleys and the rivers do not depend on the parts, so those in the cache still serve.

## Trees and stones

`DeepPlanetParts::pieces` ([`piece_catalogue.hpp`](../include/sphorex/procgen/piece_catalogue.hpp)) begins with the library's pieces in their biomes. `add()` takes another and gives its kind, `grow()` has a kind grow in a biome, and `remove()` and `clear()` take away what does:

```cpp
using namespace sphorex::procgen;

DeepPlanetParts parts;
const PieceKind mushroom = parts.pieces.add({
    .name = "mushroom 1",      // another when its design changes: the edits go by it
    .design = design,          // makes one, see below
    .reach_m = 6.5,            // bounds: what goes past them is cut
    .height_m = 13.0,
    .crown = {55.0, 9.0, kCap} // m² from over it, height and colour: what is seen from afar
});
parts.pieces.remove(surface::Biome::TemperateForest, PieceKind::Oak);
parts.pieces.grow(surface::Biome::TemperateForest, {.kind = mushroom, .chance = 0.15, .habit = GrowthHabit::Wood});
```

The cover does the rest as for its own: the clearings, the stands, the slopes, the canopy and the colour of the woods from far. A piece has at most 30 m of reach and 100 m of height, and those that are large go at the great places (`grow(…, true)`), where the small ones keep off them.

The design is made with the tools of [`piece_modelling.hpp`](../include/sphorex/procgen/piece_modelling.hpp), the library's own: stems, ellipsoids, rods, crowns, stones, or any function of the place that is over 0 within the solid. What makes two of them unlike is drawn from the `Random` it is given, and from nothing else. It is not asked for every one that stands: eight are made of each piece, or one of each age, and what stands is one of them, turned:

```cpp
modelling::Piece design(Random& random, std::optional<double>) {
    const double height = random.uniform(7.0, 11.0);
    modelling::Piece out;
    out.parts.push_back(modelling::stem(kStalk, 0.0, height));
    out.parts.push_back(modelling::part(kCap, modelling::ellipsoid({0.0, 0.0, height}, {4.0, 4.0, 1.8})));
    out.reach = 4.0;
    out.height = height + 1.8;
    out.trunk = height;        // the stem, also in coarser cells
    return out;
}
```

A tree that is not alike at all ages has `aged` too, which makes one of a `TreeAge`; `crown` is then of a mature one, and the cover has more young ones at the edges of the woods and more old ones within. A growth with an `age` is of that one alone: `{.kind = oak, .chance = 0.08, .habit = GrowthHabit::Clearing, .age = TreeAge::Sapling}`.

`piece_design()` gives the library's, and `aged_design()` those of an age, to change something of them: an oak with leaves of another material. `piece_cells()` makes the cells of any, without a planet.

## Materials of one's own

A cell holds a byte. Those under 128 are the library's, which adds its new materials there; those from 128 (`kFirstOwnMaterial`) on are never used by it, and stay free in the files of edits too:

```cpp
constexpr DeepMaterial kLava = own_material(0);   // 0 … 127
constexpr DeepMaterial kBasalt = own_material(1);
```

They are solid and opaque; for something else, set their `ContentKind` in `ChunkStoreConfig::kinds`, or in those given to `build_chunk_mesh()`. Their colour is for the program that draws them to choose: the vertices of a `ChunkMesh` carry the byte. Those of a `ChunkStore` do so up to `own_material(39)`: the bytes from there on mark what is sheltered from the snow (`kShelteredMark`), and the materials past it are all drawn as the 40th, or as the last before it of their `ContentKind`.

## In the viewer

The [viewer](viewer.md) shows a planet of one's own when it is built with a C++ file that gives its parts and what its materials look like:

```bash
cmake -S . -B build-mine -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON \
      -DSPHOREX_VIEWER_EXTENSION=examples/viewer_mushrooms.cpp
cmake --build build-mine
```

The file, its path from the project's folder or whole, defines `make_extension()` ([`extension.hpp`](../viewer/src/scene/extension.hpp)):

```cpp
#include "scene/extension.hpp"

namespace sphorex::viewer {

Extension make_extension() {
    Extension out;
    out.parts.pieces = mushrooms::pieces();
    out.materials = {{.name = "mushroom stalk", .color = {0.86f, 0.80f, 0.68f}, .texture = Pattern::Fibres},
                     {.name = "mushroom cap", .color = {0.72f, 0.16f, 0.12f}, .texture = Pattern::Foliage}};
    return out;
}

}  // namespace sphorex::viewer
```

`materials` are those of `own_material(0)`, `own_material(1)` and so on, 32 at most: a name, a colour (red, green and blue, 0 to 1) and one of the textures the library's have (`Pattern`: rock, grains, ripples, blades, litter, smooth, cracks, fibres, foliage, strata or waves). They are in the palette too, after the library's, to build with. A material without a look is a plain grey. A [theme](themes.md) can give them other colours and textures by their names. The panel's sliders change the planet as ever, always with these parts, and edits made over another ground need another folder (`--deep-edits`).

## What cannot be another yet

- **The biomes** are the library's, and so is how their plants thrive with the moisture. A `DeepSurface` and a `DeepCover` can go by something else.
- **The relief** (`DeepRelief`) is changed by its parameters only. The terrain passes over whole chunks by exact bounds of its height, which another relief would have to give as well.
