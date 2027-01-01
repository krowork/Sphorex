# Themes

Part of the [Sphorex reference](REFERENCE.md).

A theme is what the [viewer](viewer.md) makes a planet look and sound like: the colours and the textures of its materials, the colours of its sky, its clouds, its sun and its light, how loud its sounds are and how its ground sounds under a foot. It is a folder with a text file, and pictures if it wants them: no C++, and nothing to compile. It changes only the picture and the sounds; the planet, its edits and its caches stay as they are.

```bash
./build-viewer/viewer/sphorex_viewer --theme autumn
```

`--theme` takes the name of a theme of [`viewer/assets/themes`](../viewer/assets/themes), or the path of a folder anywhere, with a slash in it (`--theme ./my_theme`). The panel's **theme** slider goes from one to another at once, and its `Save` button keeps the one chosen, as the parameter `deep.view.theme`. Without either, the viewer starts with `four_seasons`. `default` is the look it has by itself, which has no folder and is the same all the year; every other theme starts from it.

## Making one

```
viewer/assets/themes/my_theme/
  theme.params
  textures/          (only if it has pictures)
    bricks.png
```

`theme.params` has a `name = value` a line, and `#` starts a comment:

```
name = My theme
material.leaves.color = 0.67 0.34 0.10
material.rock.texture = bricks.png
sky.day.zenith = 0.24 0.38 0.66
```

What a theme does not say stays as in `default`, so a theme of one line is a theme, and those made today still work when there are new materials. The viewer reads it when it starts, or when the slider reaches it: to see a change in the file, go to another theme and back. A line it cannot read stops it, with its number and what is wrong.

[`autumn`](../viewer/assets/themes/autumn/theme.params) is an example with a picture, and [`four_seasons`](../viewer/assets/themes/four_seasons/theme.params) one with colours for each season and trees bare in winter.

## What it can change

A colour is its red, green and blue, from 0 to 1, with spaces between them. The defaults are in [`theme.cpp`](../viewer/src/scene/theme.cpp), [`theme.hpp`](../viewer/src/scene/theme.hpp) and [`atmosphere.hpp`](../viewer/src/scene/atmosphere.hpp).

| Name | Value |
|---|---|
| `name` | What the panel calls it when it is chosen |
| `material.<material>.color` | A colour |
| `material.<material>.tones` | The colours its cells take near the eye, from one to four ([below](#tones)) |
| `material.<material>.<season>.color` | A colour for `spring`, `summer`, `autumn` or `winter` ([below](#seasons)) |
| `material.<leaves>.<season>.in_leaf` | The share of the trees of those leaves that have them then, 0 to 1 ([below](#seasons)) |
| `material.<material>.texture` | A pattern or a picture ([below](#textures)) |
| `material.<material>.step` | How it sounds under a foot ([below](#sounds)) |
| `sky.day.zenith`, `sky.day.horizon` | The colours of the sky by day, overhead and at the horizon |
| `sky.night.zenith`, `sky.night.horizon` | And by night |
| `sky.sunset` | The glow towards the setting sun, added to the sky |
| `sky.overcast` | The sky by day under clouds |
| `sun.color` | The sun's disc and its glow, high in the sky |
| `sun.low` | All its light in the air, near the horizon |
| `sun.shafts` | Its shafts through the air, high in the sky |
| `air.tint` | How much of the red, the green and the blue the air takes from what is far, over their mean (0 to 4 each; by default `0.75 0.95 1.30`, the blue first) |
| `cloud.<cloud>` | A colour and the opacity, 0 to 1: four numbers. Less opaque clouds cast lighter shadows |
| `cloud.inside` | The tint of the haze around the eye in a cloud (0 to 2 each) |
| `light.night`, `light.day` | The light of the sky on the ground and the water (0 to 2) |
| `light.sun` | The sun's, on the ground that faces it (0 to 2) |
| `light.grain` | How much lighter a cell may be than another of its material (0 to 1; 0: all alike) |
| `light.tones` | How far the tones of a material are from its colour (0 to 1; 0: every cell of its colour) |
| `light.patches` | How much the ground leans to one side or the other of its colour in wide patches (0 to 1; 0: not at all) |
| `light.overhang` | The light left to a face that looks down (0 to 1) |
| `light.corners` | What is left of the sky's light in the most closed corner between cells (0 to 1; 1: corners are no darker) |
| `light.plants_on_walls` | How much of the plants' colour the walls of their layer have, over the soil's (0 to 1) |
| `sound.wind`, `sound.rain`, `sound.river`, `sound.coast`, `sound.sea`, `sound.steps`, `sound.edits` (the cells taken away and put) | How loud each is (0 to 2; 1: as in `default`; 0: not heard) |

**The materials** are those of the palette, with `_` for each space:

- The ground: `water`, `rock`, `soil`, `sand`, `grass`, `dry_grass`, `forest_floor`, `jungle_floor`, `taiga_floor`, `tundra`, `snow`, `ice`, `sea_ice`, `silt`, `sandstone`, `clay`, `moss`.
- The rocks: `limestone`, `shale`, `slate`, `schist`, `gneiss`, `marble`, `granite`, `gabbro`, `basalt`, `andesite`, `tuff`, `peridotite`; `coal`, `rock_salt`, `iron_ore`, `copper_ore`, `gold_ore`, `quartz`, `tin_ore`, `lead_ore`, `zinc_ore`, `silver_ore`, `bauxite`, `nickel_ore`, `chromite`, `platinum_ore`, `titanium_ore`, `manganese_ore`, `tungsten_ore`, `uranium_ore`, `lithium_ore`, `cobalt_ore`, `rare_earth_ore`, `sulfur`, `phosphate`, `graphite`, `gypsum`. `rock` is what they all are from far.
- The plants: `bark`, `pale_bark`, `shrub`, `cactus`, `blossom`, `fern_fronds`; `leaves` (of oaks), `jungle_leaves`, `dry_leaves`, `giant_tree_leaves`, `palm_leaves`, `birch_leaves`, `baobab_leaves`, `bush_leaves`, `banyan_leaves`, `cecropia_leaves`, `beech_leaves`, `poplar_leaves`, `olive_leaves`, `willow_leaves`, `mangrove_leaves`, `dragon_tree_leaves`; `needles` (of spruces), `pine_needles`, `larch_needles`, `mountain_pine_needles`, `cypress_needles`, `stone_pine_needles`, `sequoia_needles`.
- Those of an [extension](extending.md#in-the-viewer), by their names (`mushroom_cap`). A material that is not there is told and left out, so a theme can have those of an extension and be used without it.

`water` has one colour, all the year. Its texture, `waves` by default, is laid at three sizes, over 4, 32 and 256 m, on the sea, the rivers and the lakes.

**The clouds** are `cirrus`, `cirrocumulus`, `cirrostratus`, `altocumulus`, `altostratus`, `nimbostratus`, `stratocumulus`, `stratus`, `cumulus` and `cumulonimbus`, and what falls from them, `rain` and `snow`.

## Tones

Near the eye the cells of a material are not all alike: each takes one of a few tones close to its colour, always the same one, and the ground leans to one side or the other in patches some metres wide, as grass that dries here and there. A theme may give a material its own tones, from one to four colours one after another:

```
material.needles.tones = 0.08 0.24 0.16  0.13 0.30 0.16  0.09 0.28 0.23  0.14 0.26 0.15
material.rock.tones = 0.45 0.43 0.40   # a single one: every cell alike
```

- Each is as likely as the others: to have one more often, write it twice.
- Without a `color`, the material's is the mean of its tones. With one, the tones only say how each cell differs from the others: the colour stays as it is given, and so do those of the seasons.
- A material without tones has some that go with its texture: leaves and grass darker, yellower, bluer and a touch of brown; stone and soil lighter and darker; snow and ice hardly any.
- A material with a picture for texture has hardly any either, unless the theme gives them: its picture has its own colours.
- They fade out from 100 to 250 m, or where a cell is hardly a pixel, and the patches from 150 to 600 m. Farther, a material has only its colour.
- They are whole in cells up to 0.25 m thick, and fainter in larger ones (about a third in those of 0.9 m, the default), where they would look like a mosaic. The textures do the opposite: whole in cells of 0.8 m, and fainter in finer ones, whose tones are the detail.

`light.tones` and `light.patches` make them fainter in every material, and `0` takes them away. `water` has none.

## Seasons

A material may have another colour in some seasons:

```
material.leaves.color = 0.21 0.39 0.11          # all the year
material.leaves.autumn.color = 0.67 0.34 0.10   # but in autumn
material.leaves.winter.color = 0.36 0.27 0.19   # and in winter
```

A season without one has that of all the year. The colours go from one to the next little by little, each place by its own temperature through the year in the planet's climate, colder with the height ([`seasons.hpp`](../viewer/src/scene/seasons.hpp)):

- it is **summer** from 14 °C up and **winter** from 4 °C down, and between them **spring** as it warms and **autumn** as it cools. A place too cold for that has its summer in the warmest part of its year;
- so autumn comes first to the mountains, to the inland and towards the poles, and later to the coasts, and the south has it half a year after the north;
- where it is always warm it is always summer, and where the year swings less than 1.5 °C about its mean there are no seasons: the colour of all the year. Up to 4 °C they show in part.

To see them go by, set the time to run fast in the panel, or start at another date with `--time` (in days). The trees that shed their leaves may be bare in some seasons:

```
material.leaves.autumn.in_leaf = 0.7   # seven oaks in ten have theirs
material.leaves.winter.in_leaf = 0     # none
```

It is for `leaves` (the oaks'), `beech_leaves`, `birch_leaves`, `poplar_leaves`, `willow_leaves` and `larch_needles`, and for the leaves of trees of one's own with a bare design ([`GroundPiece::bare`](../include/sphorex/procgen/piece_catalogue.hpp)). Each tree is whole, with all its leaves or with none, and always sheds them sooner or later than the same others; how many are bare goes by the season of the place, as the colours do. Those that appear as one moves over the map are as the time of the year has them then. Those already there stay as they are, unless their ground is made again (with more detail as one comes near, say), until the view changes for another (the surface, the isometric view, the orbit), one lands or the theme changes: then all are brought up to date. From where the cells are too large for a tree (over 4 m) the woods keep their crowns, in the colour of the season.

Otherwise the seasons change only the colours: the bushes keep their leaves in winter. The [snow of the season](deep-planet.md#snow) lies over them in any theme, in the colour of `snow`. A texture is the same in every season, tinted by the colour. The palette shows the colours of all the year.

## Textures

A texture is one of the patterns that the viewer makes (`rock`, `grains`, `ripples`, `blades`, `litter`, `smooth`, `cracks`, `fibres`, `foliage`, `strata`, `waves`), or the name of a PNG in the theme's `textures` folder. A picture:

- is square, of any size: it is brought to 256 pixels, a smaller one with its pixels as they are, a larger one smoothed;
- lies over 2 m of the ground (on `water`, over 4, 32 and 256 m), again and again, so its edges should meet;
- gives its material its mean colour, unless the theme gives it another with `color`: then the picture only makes it lighter and darker. What is over twice as bright as its mean is cut there, so it should have no small lights on a dark ground;
- has no transparency, on leaves neither.

No texture has holes: the gaps between the leaves are of whole cells. In balls of cells up to 0.5 m thick (`deep.depth` from 47 on, on the Earth), the crowns are of clumps of leaves some 2 m wide, and the sky and the branches are seen between them. The clumps are the same however far the tree is: only its cells are larger. In balls of thicker cells the crowns are smooth and closed.

The textures show near the eye, fainter in [fine cells](#tones), and fade out from 60 to 150 m (the water's larger waves, up to 1 200 m and 2 400 m); farther, a material has only its colour.

## Sounds

The [sounds](deep-planet.md#sounds) come from the planet, the same in every theme: a theme makes each louder or softer, and says what its ground sounds like to who walks on it.

```
sound.wind = 1.3               # a windier planet
sound.steps = 0.5              # and lighter feet
material.grass.step = litter   # on fallen leaves
```

A step is `grass`, `dry_grass`, `moss`, `tundra`, `litter` (dead leaves), `wet_litter` (those of a jungle), `needles`, `earth`, `clay`, `mud`, `sand`, `snow`, `stone`, `sandstone`, `ice`, `sea_ice`, `wood` or `water`, the same in every season. By default each ground has its own; those of an extension sound like `earth`, unless a theme gives them another. A theme cannot bring recordings of its own.

## Sharing one

A theme to go with the viewer is a pull request with its folder in `viewer/assets/themes`. Its pictures must be your own or free to share under the project's [license](../LICENSE); say where they come from in a comment of `theme.params`. A test reads every theme there: `ctest --test-dir build-viewer -R theme`.

## What it cannot change

The shapes of the trees and the stones are the planet's (see [Extending](extending.md#trees-and-stones)), and the shaders are the viewer's. The far stars, the moon, the maps of the climate and the panels look the same in every theme.
