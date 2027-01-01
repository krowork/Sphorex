# The deep planet

Part of the [Sphorex reference](REFERENCE.md).

The viewer opens a planet of cells of a metre: a `DeepBall` of depth 45 over the Earth's radius with 20 km of air, and its `DeepTerrain`, from a procedural planet of the planet options (`--seed`, `--plates`, `--ocean`, `--sea-level`, its grid `grid.*`…). It takes that planet's sea, climate, biomes and rivers (all built by the library's [`build_deep_planet()`](planets.md#the-deep-planet)), keeps the cells dug and built as `DeepEdits`, and has a `ChunkStore` mesh what the eye sees. How the viewer's sources are laid out, file by file, is in [Viewer sources](viewer.md#viewer-sources); each header says how its part works.

## Starting

The planet's models are built at the start, and its valleys carved and its rivers laid the first time, then read from a cache. All of it, up to the first chunks the eye sees, is made on a thread of its own while the window shows a bar of how far it has gone and the stage under way; closing the window meanwhile stops it.

| Option | |
|---|---|
| `--stand lat lon` | stand 1.7 m over the land nearest to there, looking north 0.1 rad under the horizon. Without it, over a place of dry land (no sea, river or lake) drawn at random each time, facing a heading drawn too |
| `--look heading pitch` | look that way at the start |
| `--deep-height m` | start higher over the ground |
| `--deep-orbit` | start in orbit (see [Orbit](#orbit)) |
| `--deep-iso m` | start in the isometric view, `m` metres from the ground (see [Isometric view](#isometric-view)) |
| `--time t` | the date and time to start at (see [Weather](#weather)) |
| `--deep-pixels px` | how large the cells look at most: 6 by default; 3 for twice the triangles, 12 for half |
| `--deep-rivers m³/s` | lay the rivers of this discharge or more: 10 by default, `off` for none |
| `--deep-cache dir` | where the valleys carved and the rivers laid are kept: `$XDG_CACHE_HOME/sphorex` or `~/.cache/sphorex` by default, `off` for nowhere. Once they take more than 2 GB, those unused for the longest are removed as others are kept |
| `--deep-edits dir` | keep the edits in a folder, to find them there the next time (without it, they are lost on leaving) |
| `--no-clouds`, `--no-rain` | no clouds; clouds without rain or snow |
| `--hud` | lines of text at the bottom left: the frames a second and other numbers, the date, the climate and the cell under the feet, the weather |

`--screenshot`, `--benchmark`, `--deep-turns` and `--deep-fly` start at 20° N 10° E and flying, with the time standing still and no sounds or music, so that they are alike from one run to the next.

## Parameters

All of these, and every other number of the deep planet that is not the planet's own, are parameters `deep.*` of the parameter file, each with its default and what it does: those of its ground in [`deep_planet.hpp`](../include/sphorex/procgen/deep_planet.hpp), and those of how it is seen (`deep.pixels`, `deep.height_m`, `deep.cache`, `deep.edits`, `deep.max_fps`, `deep.cloud_pixels`, `deep.heaps.*`, `deep.view.*`) in [`deep_params.hpp`](../viewer/src/scene/deep_params.hpp). `--print-params` writes them with the planet's, and `--params` and `--set` read them (see [Parameter files](viewer.md#parameter-files)).

| Parameters | What they set |
|---|---|
| `deep.pixels`, `deep.height_m`, `deep.rivers_m3s`, `deep.cache`, `deep.edits` | as the options above |
| `deep.far_coarser` | how many times larger than `deep.pixels` the cells far from the eye may look: 2 by default, 1 for as fine at any distance. They are as fine as `deep.pixels` says to 50 m, or as far as the ground under the eye if that is more, and from there coarsen in proportion to the distance; the binoculars take it back as they magnify |
| `deep.max_fps` | frames a second at most, 60 by default, so that the GPU does not work and warm for frames the eye does not need; 0 for as many as the screen shows. It is taken to a whole number of the screen's refreshes a frame, so that the view moves evenly: on a screen of 144 Hz, 60 becomes 72 ([`frame_pace.hpp`](../viewer/src/scene/frame_pace.hpp)) |
| `deep.depth` (40 to 54), `deep.sky_m` | the ball: how fine its cells are, and how much air is over the sea |
| `deep.cloud_pixels` | how large the clouds' cells look at most (20 by default) |
| `deep.valleys.*` | the valleys that water cuts in the terrain and their gullies (`DeepValleyParams`; `deep.valleys.carved = false` for none) |
| `deep.terrain.*`, `deep.mountains.*`, `deep.regions.*`, `deep.caves.*` | the terrain's detail, its mountains, its plains and old massifs, and its caves (`DeepTerrainParams`, `DeepMountainParams`, `DeepRegionParams`, `DeepCaveParams`; `deep.caves.depth_m = 0` for no caves) |
| `deep.cover` | trees, bushes and stones over the ground, this many times as many as [by its biomes](planets/biomes.md#over-the-planet) (1; 0: none) |
| `deep.rivers.*`, `deep.waters.*` | the rivers and lakes (`DeepRiverParams`) and the shapes of their banks, valleys and meanders (`DeepWaterParams`); meanders that would fold the ground over itself are refused when the planet is made |
| `deep.view.*` | how the water and the air are drawn (`DeepView`): the light the water takes per metre, the haze and its height, the sky's height, the blur of what is far on the surface, and, on by default, the textures of the materials near the eye (`deep.view.textures`), what falls fading from cell to cell (`deep.view.fall_fades`; in cells finer than 25 cm, `deep.view.fall_fades_fine`, off by default), the [snow of the season](#snow) (`deep.view.snow`) and the [sea's ice](#sea-ice) (`deep.view.sea_ice`), and the [theme](themes.md) (`deep.view.theme`). These change only the picture, not the terrain, but for the sea's ice, which is of cells |
| `deep.heaps.*` | the cumulus and cumulonimbus (`HeapParams`, [`deep_heaps.hpp`](../viewer/src/scene/deep_heaps.hpp)); numbers that only make sense together are refused once all the options are read |

The sea, the plates and the range of the relief still come from the planet. A ball of another depth or a terrain of other detail, mountains, valleys or caves is another terrain: the edits of `--deep-edits` are refused for it, and its rivers are laid again (the cache knows them apart), as they are for rivers or waters of other parameters.

## Chunks

Each frame the chunks the eye needs are picked again, finer near it and coarser far away, once it has moved or turned enough, and asked of the store nearest first: first those in the window, then those in a margin around it, for turning, then those wholly under the ground near the eye, which only the caves' entrances show. With them a backdrop is picked all around the eye, much coarser. While a chunk picked has no mesh yet, what was drawn there stays, whole, until what takes its place is complete ([`chunk_drawing.hpp`](../viewer/src/scene/chunk_drawing.hpp)); where nothing was, as on turning, the backdrop or a coarser chunk drawn before fills the gap: so the view is there at once, coarse, and sharpens as its chunks come. What fills a gap is cut along its edges by the GPU, as its cells would stick out of the finer ground beside it; under it goes the ground of the whole chunk, sunk some cells, which shows only through the cracks along the cut ([`chunk_cut.hpp`](../viewer/src/render/chunk_cut.hpp)). The picks are made on a thread of their own, so the frames go on meanwhile ([`deep_world.hpp`](../viewer/src/scene/deep_world.hpp)).

A chunk picked finer stays so until the eye is a quarter farther than where it got finer, also while it is out of the view, so that nothing goes to and fro between two levels. Where there would be more chunks than `DeepWorld::kMostPicked`, as from over a forest in the isometric view, the cells of all are picked larger.

The meshes are sent to the GPU as they come, some each frame, and those no longer picked are kept while they fit, for turning back ([`mesh_residency.hpp`](../viewer/src/scene/mesh_residency.hpp)). They share two large buffers of the GPU, and where the GPU can, the chunks of each pass are drawn in one call ([`mesh_arena.hpp`](../viewer/src/render/mesh_arena.hpp)). Each chunk is drawn from its origin less the eye, taken in doubles, so the floats on the GPU are never more than some kilometres from the eye; the depth is the logarithm of the distance, a part in a million from 5 cm to 100 000 km.

## Ground and water

The ground is drawn first, then the water over it from both sides, blended: its colour lets through what is behind it as water does, `1 − exp(−σ·d)` over the way `d` through it (σ = 0.06 per metre by default, `deep.view.water_sigma`: the bottom is gone some 50 m down; rivers and lakes, which carry silt, 0.35, `deep.view.fresh_sigma`: some 8 m), so shallow water shows the sand and deep water is dark blue, with the sky reflected at grazing angles. Near the eye it shows waves, a [texture](themes.md#textures) that moves in real time, however fast the planet's goes: on the sea and the lakes each of its sizes drifts its own way, and in the rivers they run with the water, down their winding course, from 0.6 m/s on the flat to 2.5 in a gorge and slower by the banks (`DeepWaters::flow()`, which the normals of the water's top carry to the shader, in cells up to 32 m thick). Under the water, everything fades into its colour by the way to it, with the σ of that water. Each face has the colour of its material, with a grain fixed to the world; the sides of a layer of plants show the soil under them. In the corners between cells, at the foot of a step or within a crown, less of the sky's light comes in, as the mesh tells at each vertex ([The faces of a chunk](grid.md#the-deep-ball)); it fades out from 120 to 300 m from the eye, where the cells grow larger. `light.corners` of a [theme](themes.md) sets how dark they get. The sun casts the terrain's shadows ([`deep_shadows.glsl`](../viewer/shaders/deep_shadows.glsl)), and on the surface what is far is blurred. The trees and the hills up to 400 m from the eye cast theirs in view or not, so the shadows do not come and go as it turns; and the map's texels stay in place on the ground as the eye moves ([`shadow_grid.hpp`](../viewer/src/scene/shadow_grid.hpp)).

<p align="center"><img src="images/savanna.jpg" alt="Dry grass, acacias and mangroves down to a beach and a shallow sea whose water shows its sandy bottom" width="70%"></p>
<p align="center"><sub>Shallow water shows the sand under it, and darkens as it deepens.</sub></p>

A second line over the view gives the climate of the ground under the eye: its biome and the material under the feet (up to 20 m down), its height, mean and summer temperatures, rain and ice sheet (`DeepClimate::climate_at`), or how deep the sea is.

## Snow

Besides the ground that has snow all the year, the snow of the season lies on the ground and the trees, and goes with the thaw ([`seasons.hpp`](../viewer/src/scene/seasons.hpp)). Each place has its snowpack by the rule of the [rivers](planets/rivers.md): while it is colder than `precip.snow_temperature_c` what falls piles up, and while it is warmer it melts at `precip.melt_mm_per_degree_day`. So it comes first to the heights and lasts longest there, the south has it half a year after the north, and dry places have little.

* **How much.** The temperature goes through the year as the wave of the [seasons](themes.md#seasons), colder with the height, and what falls is the mean of the year's, not of the season's nor of the storms of the day: a snowfall does not whiten the ground by itself. The ground begins to show through under 25 mm of water, cell by cell near the eye, and is bare at 2 mm.
* **Where.** On what looks up to the sky, less on slopes and on the leaves, and not on walls. There is none in the caves, under a roof, under the water nor at the bottom of a deep pit: the mesh marks those faces ([`deep_mesh.hpp`](../include/sphorex/deep_mesh.hpp), Shelter). The [materials of one's own](extending.md) have none either.

It is only drawn: the cells stay as they are, and digging finds no snow. `--set deep.view.snow=false` leaves it out.

## Sea ice

The cold seas have the ice of the planet's [climate](planets/climate.md#sea-ice), which grows through the winter and breaks up in spring. It is of cells, as the ground is: where the sea is frozen, its topmost cell is of `DeepMaterial::SeaIce` instead of water, in every level ([`sea_ice.hpp`](../include/sphorex/terrain/sea_ice.hpp)). So it is a cell thick and flush with the water, bears who walks on it, and may be dug and built on; the snow of the season lies on it as on the ground.

In cells up to 8 m it is floes some 30 m across, with water between them that narrows as they close. Coarser cells, larger than the floes, are each of ice or not by chance. Both have as much ice, on average, as the climate says, so the sea looks as white from far as from near.

The viewer takes the ice's cover from the climate at twelve times of the year, and goes from one to the next ([`seasons.hpp`](../viewer/src/scene/seasons.hpp)). It changes in 72 steps a year, at each of which the chunks that have ice, or may have it, are made again in the background (`ChunkStore::renew_ice()`): some hundredths of a second from orbit, up to two seconds by the pack. What is built on the ice stays when it melts. The climate has ice on the sea alone, so the rivers and the lakes never freeze. `--set deep.view.sea_ice=false` leaves it out.

## Moon

The deep planet has the moon of its planet (`star::Moon`), where it is in the sky at the time, as large as it is from the eye, with its true phase. It is lit by the sun: its dust, its markings turning with it, the planet's shine on its night side, and the planet's shadow, which leaves it red in an eclipse. The air's sky is over it, so by day it is pale. It hides the stars and the sun behind it, the clouds hide it, and under the horizon there is none. In an eclipse of the sun, the light of the sun on the ground drops by the share of its disc that the moon hides from the eye (`Moon::starlight_at`). On the Earth it is half a degree across, some 9 pixels in a window 860 high.

<p align="center"><img src="images/moon.jpg" alt="The full moon rising at dusk, its dark seas and bright highlands, through the viewer's binoculars" width="45%"></p>
<p align="center"><sub>The full moon rising as the sun sets, 40 times magnified (<code>--zoom 40</code>).</sub></p>

## Weather

The deep planet has the date and the star of its planet. The time starts at 10:00 local time under the eye on the day of `--time` (day 0 without it; with it, at that very time) and goes on as the clock's; `T` and `Y` move it an hour a second. The sun is the star's (`StarSystem::star_direction`), so the days and nights, the seasons and the latitudes are those of the planet. Over it are its clouds, as blocks, and its rain and snow, from the clouds of its climate (`CloudField`):

* **The map.** A `WeatherMap` samples the `CloudField` on a grid 400 km across under the eye: the air of each place, its clouds' genus, how much of the sky they cover, their base and top, their rain and wind, and the high ice clouds over them. Over land the heaps follow the day: the sky clears at night, a few shallow cumulus come out in the morning, and they cover most of the sky and tower in the afternoon; the sea warms the air as much by night as by day. The map is made again as the eye moves away and the time goes on; past it the sky is clear ([`deep_weather.hpp`](../viewer/src/scene/deep_weather.hpp)).
* **The heaps** (cumulus, cumulonimbus) are clouds of rising air: each a thermal with a flat base, rising over it in bubbles, with smaller ones bulging from them, the cauliflower of a cumulus. They rise at points scattered over the planet from its seed, so as to cover the map's share of the sky, live less than an hour each, and drift with the wind; so some are always being born, growing and dying. The deepest rain under their middle ([`deep_heaps.hpp`](../viewer/src/scene/deep_heaps.hpp)).
* **The layers and ripples** are seeded noise cut at the threshold that leaves the map's cover above it, as `CloudField` does: cells of the air that overturns in the layer, each on a flat base and thinning to its edges, with a thin layer of high clouds over them. The noise drifts with the wind, and every hour a new pattern forms as the old one dissolves, so the clouds move and change without jumping.
* **Rain and snow** fall from the heaps that rain, from the cores of the ripples and from the sheets that rain at least `clouds.rain_from_mm_day`, down to the ground: snow where the air is colder than the climate's snow temperature. They are streaks around the eye that fall with the wind.
* **The blocks.** `DeepClouds` makes the clouds as the cells of a ball of their own, 6 levels coarser than the world's (cells of some 58 m), picked all around the eye out to the map's edge, coarser with distance, on the threads of the world's chunks when those have none to make. Only the shell of each cloud has faces. Past the map, and over the whole planet once the eye is high, the far clouds are one layer of blocks drawn from the `CloudField` itself, so that they show from orbit ([`deep_clouds.hpp`](../viewer/src/scene/deep_clouds.hpp)).
* **How they are drawn.** Each block has the colour and opacity of its genus, lit towards the sun and darkened by the clouds towards it, and fades into the sky through the air as the ground does. A new sky fades in over the last. The clouds cast soft shadows, as wide as their penumbra, on the ground, the water and the shafts of light (their map is softened once, each time it is drawn: [`deep_cloud_soften.frag`](../viewer/shaders/deep_cloud_soften.frag)); the sky turns grey under them. Inside a cloud the view fills with a grey haze ([`deep_renderer.hpp`](../viewer/src/render/deep_renderer.hpp), [`deep_shadows.glsl`](../viewer/shaders/deep_shadows.glsl)).

<p align="center">
  <img src="images/day-coast.gif" alt="A day over a tropical forest: night, then cumulus that grow in the morning and fade in the evening, then night again" width="49%">
  <img src="images/cumulus.gif" alt="Cumulus growing, drifting and dissolving over a tropical forest" width="49%">
</p>
<p align="center"><sub>A day over the forest of the first picture, an hour a frame (left): the heaps come out in the morning and go at night. The heaps of that morning, three minutes a frame (right): each grows, drifts with the wind and dissolves.</sub></p>

## Keys

| Keys | |
|---|---|
| mouse | look around (on the surface; in orbit and in the isometric view the cursor is free) |
| `Esc` | show the controls below, with the cursor free to click them: the view stops following the mouse; again, hide them and look around |
| `W` `A` `S` `D`, `Space`, `C` | move, up, down (left `Shift`: 8 times faster; the wheel sets the speed) |
| `G` | walk on the ground, falling and jumping (`Space`; it starts so), or fly. Walking, steps of up to a cell are climbed, as those of the hillsides are |
| `PageUp` / `PageDown` | zoom in and out, as binoculars do: up to 60 times, from 60° to 1° across; the mouse turns as many times less (on the surface; `--zoom` to start zoomed) |
| `O` | to orbit and back to where the eye was (see [Orbit](#orbit)) |
| `I` | to the isometric view and back to where the eye was (see [Isometric view](#isometric-view)) |
| left drag, left click in orbit or in the isometric view | move the planet under the eye; fly down to stand where it is clicked |
| `Q` / `E`, right drag in the isometric view | turn it a quarter; turn it freely |
| right click | on the surface, open the [palette](#palette), to choose the material of a cell, or to erase; again, or `Esc`, or a click out of it, close it |
| left click | do what was chosen there, where the centre of the view meets the ground, up to 12 m away: put that cell against it, or take away the cell looked at (so it starts) or a ball there. An outline marks it beforehand: white on the cell to take away, with a circle around the ball if it is one, green where the new cell would go, with its faces filled, to see through, and red if the body is in its way, over a thin white grid of the squares under that cell and those around it at its height, five by five, that fades away from it; its edges fade with their depth |
| middle click | put a ball of water 2.4 m wide there, which falls and spreads a little |
| `X`, `Shift` `X` | blow up what is looked at, up to 80 m away: 50 kg of TNT, or 500 kg. It opens a crater, by what the ground is of, throws blocks of it around and pushes over the trees and walls around that do not bear it; the eye is not harmed ([how](planets/physics.md#explosions)) |
| `T`, `Y` | the time later or earlier, an hour a second (else it goes on as the clock's) |
| `N` | the music of the season under the eye on or off (off at the start; see [Panel](#panel)) |
| `F` | what falls goes from cell to cell of the grid, fading, or moves smoothly |
| `B` | the sounds of the planet on or off (on at the start; see [Sounds](#sounds)) |
| `M` | on the surface and in the isometric view, the [map of the ground around](#map-of-the-ground) on or off (on at the start); in orbit, the next map of the climate: temperature, rain, clouds, wind, currents, then none (see [Maps of the climate](viewer.md#maps-of-the-climate)) |
| `F5` | save the edits (also on leaving) |
| `surface`, `isometric`, `orbit` switch at the top left | to that camera; the `zoom` slider under it sets, in orbit, the height over the sea, in the isometric view, how far the ground is and, on the surface, the binoculars' zoom (log scale, nearer or bigger to the right; the wheel over it moves it a twentieth) |
| the cross at the top right | leave, saving the edits |
| the icon beside it | open or close the panel |
| the question mark beside that | show or hide these keys, where the panel is |
| `F12` | screenshot |

The switch, the zoom and the panel are on the screen only once `Esc` has shown them. Neither flying nor walking goes into a cell that is not air or water, edits included.

Water runs into what is dug beside it, or under it, some cells at a time, up to its level ([`WaterFlow`](planets/terrain.md#edits)). As the water of the sea, a lake or a river would come back at once, erasing goes through it to the ground behind; water that was poured is erased.

What is left with nothing to hold it up falls, straight down, to be cells of the grid again where it stops ([Physics](planets/physics.md)): a tree, once its trunk is cut through, a tower or a wall, once cut across, and then it turns over, away from the eye if it stood well, to lie on the ground; what it hits may come down with it, if it is not too strong for it: a wall, a pillar, a much thinner tree. What is of stone breaks where it is weakest as it hits the ground. What is left too heavy for what holds it, a roof with too wide a room under it or a tower on too thin a leg, comes down too. It is drawn in one of two ways, which `F`, the panel, or `deep.view.fall_fades` and, for cells finer than 25 cm, `deep.view.fall_fades_fine` choose: on the grid, always in whole cells, fading out of some as it fades into those under them, or moving smoothly ([`falling_cells.hpp`](../viewer/src/scene/falling_cells.hpp)), as it does by default in those fine cells, and then no cells are worked out for it on its way. What an explosion throws goes from cell to cell too as it flies, or smoothly, turning. All of it, with the water that runs, is worked out and written on another thread a step at a time (`DeepChanges::fall_meanwhile()`, in [`deep_changes.hpp`](../viewer/src/scene/deep_changes.hpp)), and so are explosions (`explode_meanwhile()`): the frames go on, and draw what falls some 50 ms behind, between two steps, so that it moves evenly however long they take. The crater is there some frames later in fine cells, and what was falling waits for it where it is. What is dug or put meanwhile waits its turn there too (`put_meanwhile()`), some frames at most but with a large tree half written. It casts no shadow while it falls. Who stands where it lands comes out on top of it. Saving has it land at once.

With the binoculars the window shows things up to 60 times bigger, but no nearer. Their detail grows only as the square root of the zoom, so with the full zoom the far cells look up to eight times larger than without it; what is picked all around the eye, the backdrop and the clouds, keeps the detail of the view without a zoom ([`deep_camera.hpp`](../viewer/src/scene/deep_camera.hpp)). Going to orbit leaves the zoom, and coming back with `O` takes it up again; landing by a click starts without it.

## Map of the ground

On the surface and in the isometric view, a round map at the bottom right of the window shows the ground around the eye, or around the place looked at, from straight above ([`minimap.hpp`](../viewer/src/scene/minimap.hpp)). The way looked at is up, along the arrow in its middle; the `N` on its rim is the north, and the bar under it its scale. On the surface it reaches 500 m; in the isometric view, about as far as the eye is from the ground, doubling as it goes farther. `M` hides it and brings it back; `--no-ui` leaves it out, and so do the timings.

Each point has the theme's colour of the top of the ground there, in its season and under its snow, or that of the water, darker the deeper, with the ice of the sea; the slopes are shaded as if lit from the north-west, at any hour. It is asked of the terrain, not of the chunks loaded, so it shows neither the edits nor the trees and stones that stand on the ground, bare rock is all of one colour, and under the ground it shows what is over it.

It is a picture of 320 by 320 points that reaches half as far again as what is shown, so walking and turning only move it. It is made again, on threads of its own of low priority, once the eye has moved by 0.3 of what is shown, or its reach, the ground, the theme, the ice or the time of the year (in 72 steps) change. Meanwhile the last one is shown, so flying fast it may fall behind and leave part of the disc dark.

## Palette

The right button opens it in the middle of the window, with the cursor free ([`deep_palette.hpp`](../viewer/src/ui/deep_palette.hpp)). It shows two grids at a time; the name of what is under the mouse, or else of what is chosen, is beside each title:

* **Cell.** A cell to put, of the material chosen; and a cross that erases.
* **Material.** Every material of the ground and of what stands on it, and water.
* **Size.** With the cross chosen, instead of the materials: how much a click takes away, a single cell (so it starts) or a ball from 2 to 8 m wide around the place looked at.

The tool chosen is shown in the middle of the window's bottom, and the left button uses it, once a click. Nothing solid is put where the body is.

## Panel

The panel opens just under its icon at the top right; with `--hud`, lines of text (the frame's numbers, the date, the climate and the weather) are at the bottom left ([`deep_panel.hpp`](../viewer/src/ui/deep_panel.hpp)). It has sliders, which the wheel over them also moves a step:

* **Time.** How fast the time runs, from 1 to 10 000 times the clock's; at the left end it stands still.
* **Sounds.** A switch, as `B`: the [sounds](#sounds) of the planet.
* **Music.** A switch, as `N`: the music of the seasons, Vivaldi's Four Seasons, one concerto for the season of the hemisphere under the eye. Its files are in `viewer/assets/music` (or `assets/music` next to the installed program), which `viewer/assets/fetch_music.sh` downloads (about 43 MB, see `NOTICE`): a folder per season whose files are played in the order of their names, or one file. A new season is heard once it has lasted two seconds, so the time running fast does not jump from one to the next, and the old one fades out as the new one fades in. Without the files, or without an audio device, it is silent ([`music.hpp`](../viewer/src/app/music.hpp)).
* **Frames.** `deep.max_fps`, from 30 to 240 a second; at the left end, as many as the screen shows. It says how many a second the screen's pace makes of it, and one in how many refreshes.
* **Detail.** The [theme](themes.md), `deep.view.theme`; a switch of the textures of the materials near the eye, `deep.view.textures` (on by default; if the viewer starts with them off, they take about a second to show the first time, while they are made); one of what falls fading from cell to cell, `deep.view.fall_fades` (on by default; as `F`), or `deep.view.fall_fades_fine` in cells finer than 25 cm (off by default), and `deep.pixels`, `deep.far_coarser` and `deep.cloud_pixels`.
* **Water and air.** Six more of `deep.view.*`, changed while dragging.
* **Terrain.** `deep.depth`, as the size of its cells in metres (the depth after it, 40 to 54; finer to the right, √2 times a step), `deep.terrain.detail_amplitude_m` and `detail_wavelength_m`, `deep.mountains.amplitude` and `ridges`, `deep.regions.massifs` and `plains`, `deep.valleys.cut` and `gullies`, `deep.caves.depth_m`, and `deep.rivers_m3s` (none at the left end).

Time, sounds, music, frames, theme, textures, water and air change at once. The cells of the detail and the terrain have amber tracks and wait for the `Apply` button: until then their values are amber, marked `*`, and the panel says that changes wait. With only the detail changed, `Apply` picks the ground's chunks and makes the sky again. With the terrain changed, it makes the ground again (its rivers laid again, or read from the cache) on a thread of its own, while the frames go on with the old one and a bar at the top of the window says how far it has gone; then, in a frame, the new ground takes the old one's place. `Apply` clicked again meanwhile starts again from the panel as it is then. The eye keeps its height over the new ground. The edits are saved first; a folder of edits belongs to one ground, and refuses another: then the old ground stays and the panel says so.

Its `Save` button writes every parameter, the planet's and the deep planet's as the sliders have them (applied or not), to `planet.params` in the current folder, and the edits (kept only with `deep.edits`). `--params planet.params` starts from them the next time.

## Sounds

The planet is heard as well as seen: the wind, the rain, the rivers, the surf of the coasts, the open sea and one's own steps. Each sound is made as it plays, from noise through moving filters and short tones for drops and bubbles ([`sound_synth.hpp`](../viewer/src/scene/sound_synth.hpp)); but the steps are recordings of feet, in `viewer/assets/steps`, all but those in water. What is heard comes from the planet itself ([`soundscape.hpp`](../viewer/src/scene/soundscape.hpp)):

* **Wind.** As strong as that of the weather over the eye, in gusts. It fades as the air thins, down in the caves and under water; in orbit there is silence.
* **Rain.** While it falls on the eye, as hard as it does, softer under a tree or a roof. Snow makes no sound.
* **Rivers.** From some hundreds of metres, louder towards them, from their side. One that runs gently babbles, and one in a gorge roars. Lakes are quiet.
* **Coast.** Waves that swell, break and run back where the sea meets the land, larger with the wind.
* **Sea.** The swell, near the sea and over it. Where it is frozen there is neither sea nor surf.
* **Steps.** On foot, one for each stride, the longer the faster one goes, and one on landing from a jump. Each ground sounds its own way: green grass or dry, moss, tundra, the floors of the three forests, soil, clay, silt, sand, snow, rock, sandstone, ice, the ice of the sea, wood and water. They are made of recordings of seven grounds, one or two for each, slower or faster and duller, over the thump of the weight and with a little of the echo of what is around, and never the same one twice running if there are more ([`step_recordings.hpp`](../viewer/src/scene/step_recordings.hpp)). Those on what is green, grass, moss, tundra and the floors of the forests, have the crackles of theirs taken out: only the swish is left.
* **Digging and building.** Two short notes, that fall when a cell is taken away and rise when one is put, lower for a ball of them. They are a signal, not a sound of the planet: the same whatever the cell is of, and nothing muffles them.

A [theme](themes.md#sounds) may make each louder or softer, and change what a material sounds like under a foot.

The waters are looked for on the ground as it was made: those dug or poured by hand are not heard, but for the steps in them. Pictures, records and timings are silent, as is the viewer without an audio device.

## Orbit

<p align="center"><img src="images/orbit-spin.gif" alt="The planet from orbit turning under its star: day, the terminator and night pass by" width="45%"></p>
<p align="center"><sub>From orbit, the planet turned 15° a frame under the star at one time: its lit side, its clouds and its night.</sub></p>

In orbit (`O`, or `--deep-orbit` to start there) the eye looks straight down at the planet's centre with the north up, over the place it left, at twice the planet's radius over the sea, where all of it is in view. `O` flies up there over some seconds, turning to look down, so that what is seen from higher has the time to be made. The cursor stays free: dragging with the left button turns the planet round under the eye, and a click flies over the planet along the great circle to the place under the cursor and down to stand `deep.height_m` over the ground or the water there, walking on land and flying over the sea. A drag, a key, the wheel or the zoom slider stops a flight where it is. `W` `A` `S` `D` move the planet north, west, south and east, the slower the nearer, and the wheel or the zoom slider brings it nearer or farther, from twice `deep.sky_m` over the sea, over the clouds, to 20 radii. It keeps away from the poles, neither digs nor builds, and `O` again puts the eye back where it was ([`deep_controls.hpp`](../viewer/src/scene/deep_controls.hpp)).

<p align="center"><img src="images/landing.gif" alt="A flight down from orbit: the planet grows, the clouds pass by, and the eye comes to 600 m over a river winding through a forest" width="60%"></p>
<p align="center"><sub>Down from orbit to the river of the rivers' pictures, 600 m over it (<code>--record-land</code>): the chunks grow finer as the eye comes down, through the cumulus, until the river.</sub></p>

## Isometric view

`I` (or `--deep-iso m` to start there) looks down at the ground under the eye at the angle of an isometric drawing, 35.26° under the horizon, through a window only 20° high: what is far looks almost as large as what is near. It is still a perspective, not a parallel projection. The eye flies there in 2.5 s, to 600 m from the ground with the heading it had or, from orbit, to 400 km from it with the north up; `I` again puts it back where it was on the surface.

The wheel, `PageUp` and `PageDown` or the zoom slider bring it nearer or farther, from 400 km (some 230 km up) to 60 m: from over the clouds, down through them, to the trees. The clouds stay where they are, so those between the eye and the ground hide it until the eye is under them, and within one the view is lost in its haze. Dragging with the left button moves the ground, which stays under the cursor, and `W` `A` `S` `D` move the eye over it (left `Shift`: 3 times faster). `Q` and `E` turn it a quarter round the place looked at, and dragging with the right button turns it freely. A click flies down to stand there, as in orbit. Behind a hill the eye rises over it, looking more steeply at the same place. It neither digs nor builds.

As there is no horizon in the window, its detail is that of its narrow view in full, not as its square root as with the binoculars, the sharp map of the terrain's shadows is around the place looked at rather than the eye, and nothing far is blurred (`DeepIso` in [`deep_controls.hpp`](../viewer/src/scene/deep_controls.hpp), `DeepCamera::focus_m`).

<p align="center">
  <img src="images/isometric.jpg" alt="Snowy peaks and the valleys among them in the isometric view, without a horizon" width="49%">
  <img src="images/isometric-turn.gif" alt="The isometric view turning once round a river lined with jungle that winds through a savanna" width="49%">
</p>
<p align="center"><sub>Left: the snowy peaks from 8 km (<code>--deep-iso 8000</code>). Right: once round a river through the savanna, 1 200 m from it, 6° a frame (<code>--record-turn</code>).</sub></p>

## What it costs

On the Earth with the default parameters, a laptop's RTX 3060, 11 threads and a window of 1360 × 860:

| | |
|---|---|
| Start | the planet's models in some 4 s, and its valleys and rivers in some 100 s more the first time (then from the cache) |
| On the ground, 1.7 m up | some 1 300 chunks and 5 to 6 M triangles drawn (130 MiB on the GPU, 155 MiB held by the store), all ready 1 to 2 s after the start |
| 1 500 m up | 900 chunks and 4.9 M triangles |
| Binoculars, 30 m over the ground, looking at the horizon | some 1 400 chunks picked without a zoom, 2 100 at 5 times, 3 100 at 20 and 3 900 at 60 |
| The sky under the nimbostratus of the default place | 734 chunks, 384 with clouds, of 3.2 M triangles, made in 1.5 s; a frame takes 10.2 ms rather than 7.7 without clouds (`--benchmark`) |
| The sky under the cumulus of 12° N 150° W | 724 chunks, 530 with clouds, of 3.1 M triangles, made in 1.6 s; 14.8 ms rather than 11.8 |
| The far clouds | from twice the planet's radius over the sea, some 30 chunks of 0.1 M triangles in 0.17 s; from 1 500 km, some 130 of 0.6 M in 0.5 s |
| Digging | some 50 cells changed in 25 ms, and their meshes made again in 7 ms |

The first sky's size is printed at the start.
