# Viewer

Part of the [Sphorex reference](REFERENCE.md).

`viewer/` contains `sphorex_viewer`, an optional window onto a deep planet: a planet of cells of a metre, generated as the eye needs it, to fly over, walk on and dig. It uses [raylib](https://www.raylib.com/) and links against the core and `sphorex::procgen`; none of the libraries depends on raylib.

<p align="center"><img src="images/deep-surface.jpg" alt="The deep planet from the ground: a valley of dry grass and acacias under wooded hills" width="70%"></p>

It is off by default. Enable it with `SPHOREX_BUILD_VIEWER`:

```bash
cmake -S . -B build-viewer -DCMAKE_BUILD_TYPE=Release -DSPHOREX_BUILD_VIEWER=ON
cmake --build build-viewer
./build-viewer/viewer/sphorex_viewer
```

If raylib 5.5 is not installed, CMake downloads it from its GitHub repository (tag `SPHOREX_RAYLIB_TAG`, default `5.5`). To forbid the download, pass `-DSPHOREX_FETCH_RAYLIB=OFF` and point `CMAKE_PREFIX_PATH` at an installed raylib.

System requirements for building raylib:

- **Linux (Debian/Ubuntu):** `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev`.
- **Windows:** no extra packages; build with Visual Studio or MinGW.

## Command line

`--help` lists every option, with its values and what it does, and exits.

The planet it is made on: `--seed n`, `--plates n`, `--continental f`, `--ocean f` or `--sea-level km`, `--elev-min km` and `--elev-max km` (the relief clamped to a fixed range), and any parameter by name (see [Parameter files](#parameter-files)).

The deep planet: `--deep-edits dir`, `--deep-pixels px`, `--deep-height m`, `--deep-rivers m3/s|off`, `--deep-cache dir|off`, `--deep-orbit` and `--deep-iso m` (see [The deep planet](deep-planet.md)). The eye: `--stand lat lon` (it starts over the land nearest to that latitude and longitude, in degrees, north and east positive; without it, over dry land drawn at random each time), `--look heading pitch` (where it looks at the start, in degrees: the heading from the north towards the east and the pitch over the horizontal), `--zoom x` (the binoculars start x times magnified) and `--time days`. `--map name` starts with a map of the climate over the planet seen from orbit: `temperature`, `rain`, `clouds`, `wind`, `currents` or `off` (see [Maps of the climate](#maps-of-the-climate)). `--samples biome` sets what stands on the ground of a biome ahead of the eye (see [What stands on the ground](planets/biomes.md#what-stands-on-the-ground)). What is shown: `--theme name` its colours and textures (`four_seasons` without it; see [Themes](themes.md)), `--no-clouds` hides the clouds, `--no-rain` the rain and snow under them, and `--no-ui` the controls, the palette and the text; `--hud` shows the lines of numbers at the bottom left, hidden by default.

Runs that end by themselves: `--screenshot file.png` waits for every chunk in view, with the time stopped, saves the image in the working directory and exits; it waits for as long as they keep coming, and if nothing more comes in for two minutes, it says what is missing and exits with status 1, without an image. `--benchmark n` times `n` frames without moving, as fast as they can be drawn, prints their times and exits. `--deep-turns n` waits for all the chunks picked, then turns a quarter to the right `n` times, each once all is in again, and prints how long each took and in how many frames. `--deep-fly m/s fps` waits for all the chunks picked, then flies ahead for 20 s at that speed, 60 m over the ground and turning slowly to the right, at `fps` frames a second at most (0 for all it can), and prints how long the frames took (their median, 90th and 99th percentiles and the longest, and the share over 25 ms, a frame of 60 a second missed), what of that the scene and the drawing took, how much of the window was missing on average, the triangles drawn, and the chunks made a second and how busy the `ChunkStore`'s workers were (`ChunkStore::work_done()`), how many picks were made and how long each took (`DeepWorld::pick_work()`), and how long the GPU took for a frame, for the maps of the shadows, for the ground and for the rest (`GpuTimer`, read as the GPU is done, without waiting): a measure of the frames while the chunks stream in.

`--record n dir` saves `n` frames as `dir/frame_0000.png` and on, each, as `--screenshot` does, once every chunk in view is in (or stops there with status 1, if nothing more comes in for two minutes), and exits; between two it moves as `--record-hours h` (the time goes on by `h` hours), `--record-dig n` (it digs `n` balls 3 m wide where it looks, up to 80 m away, and what comes loose falls all the way before the next frame), `--record-fall s` (it digs only after the first frame, and what comes loose falls for `s` seconds a frame, turning over to the left of the view, where it is seen to), `--record-blast kg` (after the first frame, so much TNT goes off where it looks), `--record-walk m` (the eye walks `m` metres ahead, on the ground, as `W` does), `--record-turn deg` (it turns that much to the right; in the [isometric view](deep-planet.md#isometric-view), round the place it looks at) and, in orbit, `--record-spin deg` (it goes that much to the east round the planet, the planet turning under it) or `--record-land s` (it flies down to stand where `--stand` put it, at `--deep-height` and looking as `--look` says, as a click in orbit does, `s` seconds of the flight a frame; then it stays there) say; the tracers of a map and the waves of the water move a fifteenth of a second between two. It makes the animations of these pages (see [Pictures and animations](#pictures-and-animations)).

A bad number, an option without its values or a file that cannot be read stops the viewer with a message that names the option (`--plates: bad number 'many'`); an unknown argument is only reported.

**GPU.** On a computer with two GPUs the viewer draws on the faster one, the discrete GPU, and prints the one it got (`GPU: ...`) when it starts. On Windows it asks the NVIDIA and AMD drivers for it; on macOS GLFW already does. On Linux it reads the GPUs from sysfs (`viewer/src/gpu_choice.*`) and, when the best one is not the default, names it to the drivers (`DRI_PRIME`, plus the PRIME offload variables for NVIDIA's own driver). To choose another, set `DRI_PRIME` yourself, as `DRI_PRIME=pci-0000_00_02_0`.

## Cameras

The viewer looks at the planet through three cameras. It starts on the surface, unless `--deep-orbit` or `--deep-iso m` says otherwise:

| | Surface | [Isometric](deep-planet.md#isometric-view) | [Orbit](deep-planet.md#orbit) |
|---|---|---|---|
| For | walking, flying, digging and building | looking at a landscape from above, aslant, with no horizon | the whole planet, and the [maps of its climate](#maps-of-the-climate) |
| Key | `O` or `I` again, from the other two | `I` | `O` |
| To start in it | by default | `--deep-iso m` | `--deep-orbit` |
| Mouse | looks around; its buttons dig and build | left drag moves the ground, right drag turns it, a click flies down to stand there | left drag turns the planet, a click flies down to stand there |
| `W` `A` `S` `D` | move the eye; `G` walks or flies | move over the ground; `Q` and `E` turn a quarter | move over the planet |
| Nearer or farther | `PageUp` and `PageDown`: binoculars, up to 60 times | the wheel, `PageUp` and `PageDown`: from 60 m to 400 km from the ground | the wheel: from 40 km over the sea (twice `deep.sky_m`) to 20 radii |
| Digs and builds | yes | no | no |

`O` and `I` also go straight from one of the views from above to the other. Going back to the surface with the key puts the eye where it left it, with its zoom; a click lands it somewhere else, without zoom. `Esc` shows a switch between the three at the top left, `surface`, `isometric` and `orbit`, with a slider of the zoom under it. All the keys are in [Keys](deep-planet.md#keys).

## Parameter files

Any parameter, the planet's and the deep planet's (`deep.*`), can be set by name with `--set name=value` (repeatable) or loaded from a file with `--params file`; the options after them override them. `--print-params` writes every parameter with its current value and exits; its output is a valid parameter file (`examples/deep.params` is what it writes with the defaults, kept so by a test). Files saved by older versions still load: parameters that were merged or removed are converted or ignored (see `parameters.hpp`), and so are those of the former surface camera (`viewer.*`). The panel's `Save` button writes them all to `planet.params`. The libraries read the same file: the planet's and those of the deep planet's ground (see [The deep planet](planets.md#the-deep-planet)), without those of how the viewer shows it.

```bash
./build-viewer/viewer/sphorex_viewer --print-params > my.params   # edit it, then:
./build-viewer/viewer/sphorex_viewer --params my.params --set seed=7
```

## Maps of the climate

From orbit, `M` lays a map of the planet's climate over it, and the next one each time it is pressed, then none: the air's temperature near the ground, the rain and snow, the cloud cover, the wind near the ground and the surface currents of the sea (`ClimateMaps`, `deep_maps.*`, drawn by `deep_maps_draw.*`; `--map` starts with one). They are those of the planet's climate model (`SurfaceClimate`: `ClimateMap::cell_temperature()` and `ocean_current()`, `Precipitation::precipitation()`, `cloud_cover()` and `wind()`) at the time of the view, so the seasons go by on them as the time does, taken again once it moved by an hour. Each cell's value is averaged at the vertices of the climate's mesh and read bilinearly in between, as the clouds read the model, and each cell is drawn as 32 triangles bent onto the sphere, so that the map rounds over the limb, where it fades out. It is drawn over the planet, three quarters opaque, so that the land and the sea show through, and fades in from 200 km over the sea to 1 000 km. A legend at the bottom right of the window (in the middle of its bottom without the text, for pictures) names it, gives the date and the scale of its colours: −40 to 40 °C, 0 to 16 mm of water a day (spread as its square root, so that the deserts' little rain shows), 0 to 100 % of the sky, 0 to 12 m/s of wind, 0 to 0.02 m/s of current.

The winds and the currents are also drawn as tracers that drift along them, as white trails that fade behind them (`Tracer`): 4 000 over the whole planet for the wind and 3 000 over the sea for the currents, each living 1.5 to 4 s and born again elsewhere, at a place drawn evenly over the sphere (the planet's seed draws them). They go two days of wind or three years of current a second, so that a trail is some hundreds of kilometres long: the currents are the mean flow of the sea's wind-driven layer, 500 m deep, over a cell of hundreds of kilometres, some centimetres a second. Under the map of the currents the land is clear, and a tracer that reaches it is born again at sea. The trades blow towards the equator and the westerlies towards the east, round the highs and the lows, and the currents turn in the gyres of the oceans, clockwise in the north and anticlockwise in the south, fastest along the western coasts of the oceans.

<p align="center">
  <img src="images/maps.jpg" alt="The planet from orbit under four maps: the temperature, the rain, the cloud cover and the sea's currents" width="100%">
</p>
<p align="center"><sub>The same side of the planet under the maps of the temperature, the rain, the clouds and the sea's currents (without the clouds themselves).</sub></p>
<p align="center">
  <img src="images/map-wind.gif" alt="Tracers drifting along the winds over the planet seen from orbit" width="32%">
  <img src="images/map-currents.gif" alt="Tracers drifting along the gyres of the oceans" width="32%">
  <img src="images/map-year.gif" alt="The temperature over the planet through a year: the cold follows the winter from one hemisphere to the other" width="32%">
</p>
<p align="center"><sub>The winds and the sea's currents as tracers, the planet turning slowly under them, and the temperature through a year, a fortnight a frame.</sub></p>

## Pictures and animations

The pictures and animations of these pages are taken with the viewer, by `docs/make_images.sh` (some 70 minutes in two runs at once, with ImageMagick): each picture with `--screenshot` and each animation with `--record`, so the same build makes them again, at the same places and times. It keeps the frames in a folder of its own, given or temporary, and takes them in parts (`orbit`, `ground`, `biomes`, `samples`, `moon`, `isometric`, `animations`, `biome-walks`, `maps`), which can be named to take only those. The diagrams of the grid and of the libraries are drawn by `docs/make_diagrams.py`, with Python alone.

<p align="center"><img src="images/walk.gif" alt="A walk on foot along a valley of dry grass, among acacias and baobabs" width="60%"></p>
<p align="center"><sub>A walk on the surface (<code>--record-walk</code>): 0.8 m a frame through a valley of dry grass, up and down its low steps.</sub></p>

## Viewer sources

`viewer/src/` holds a folder per layer, each on top of those before it:

| Folder | Files | What they do | Needs a window |
|---|---|---|---|
| `scene/` | `deep_world.*`, `deep_changes.*`, `chunk_drawing.*`, `cell_outline.*`, `deep_camera.*`, `deep_controls.*`, `falling_cells.*`, `deep_eye.*`, `mesh_residency.*`, `range_allocator.*`, `material_textures.*`, `shadow_grid.hpp`, `flat_key_map.hpp`, `latest_only.hpp`, `background.hpp`, `easing.hpp` | The world: its chunks picked and made on threads, which are drawn meanwhile, its camera, how it flies, walks, orbits and looks from above aslant (eased), and goes from one camera to another, digging, what falls and the water that runs, on a thread of their own, the outline of the cell looked at, which meshes stay on the GPU, the textures of the materials, the grid of the maps of shadows, and long builds on a thread of their own | no |
| `scene/` | `deep_weather.*`, `deep_heaps.*`, `deep_clouds.*`, `atmosphere.*`, `calendar.*` | Its weather as cells (the clouds, their heaps, the rain and snow), the colours of its sky, and the calendar and clock | no |
| `scene/` | `deep_record.*` | When each frame of a record is due, and the move between two | no |
| `scene/` | `roof_over.hpp` | Whether something stands over the eye, which keeps the rain off it | no |
| `scene/` | `loading_watch.hpp` | Whether what a picture waits for still comes, or is stuck | no |
| `scene/` | `deep_samples.*` | The samples of what stands on the ground of a biome | no |
| `scene/` | `extension.*` | What a planet of one's own brings: its parts and the look of its materials ([Extending](extending.md#in-the-viewer)) | no |
| `scene/` | `theme.*` | What it all looks like: the default colours and textures, and the files that change them ([Themes](themes.md)) | no |
| `scene/` | `cell_tones.*` | The tones of the cells near the eye: which cell of its chunk a place is in, the tones of each material and the wide patches | no |
| `scene/` | `seasons.*`, `planet_seasons.*` | The season of each place, by its temperature, for the colours a theme gives them, and the trees' leaves and the sea's ice as the year goes | no |
| `scene/` | `sound_synth.*`, `step_recordings.*`, `soundscape.*` | The sounds of the planet, made sample by sample, the recordings of its steps, and which are heard where the eye is ([Sounds](deep-planet.md#sounds)) | no |
| `scene/` | `minimap.*` | The map of the ground around the eye: its picture, and when it is made again | no |
| `scene/` | `deep_maps.*` | The maps of the climate seen from orbit: their fields, colours and tracers | no |
| `scene/` | `deep_params.hpp`, `parameter_file.*`, `options.*`, `gpu_choice.*`, `frame_pace.*` | Its parameters, by name and in files, the command line, the GPU to draw on, and the frames' pace on the screen's refreshes | no |
| `ui/` | `deep_palette.*`, `deep_panel.*`, `material_colors.hpp`, `theme_picture.*`, `ui.hpp` | The palette of cells and materials, the panel (its icon, sliders and Apply and Save buttons) and the camera's switch and zoom, with their mouse and drawing, the colours of the materials, and the pictures of a theme | no (raylib, but no window) |
| `render/` | `deep_renderer.*`, `deep_renderer_shared.hpp`, `deep_light.*`, `deep_background.*`, `deep_blur.*`, `deep_rays.*`, `deep_cloud_shadow.*`, `deep_terrain_shadow.*`, `deep_sky_meshes.*`, `deep_streaks.*`, `deep_textures.*`, `deep_seasons.*`, `gpu_mesh.*`, `gpu_object.hpp`, `mesh_arena.*`, `chunk_cut.*`, `shader_program.*`, `window_triangle.hpp`, `gl_calls.*`, `screenshot.*`, `deep_maps_draw.*`, `minimap_draw.*` | The meshes on the GPU and how they are drawn, the maps of the climate and their legend, and the map of the ground | yes |
| `app/` | `main.cpp`, `deep_app.*`, `deep_loading.*`, `deep_remake.*`, `deep_hud.*`, `cell_tools.*`, `deep_runs.*`, `deep_timers.*`, `deep_sound.*`, `audio_device.hpp`, `music.*`, `sounds.*`, `assets.hpp`, `themes.hpp`, `no_extension.cpp` | The program's start, the window and its loop, what is made before it shows, the ground made again by the panel, the lines of text, digging and building with the mouse, the pictures, records and timings that end on their own, and the audio device, with the music of the seasons and the sounds of the planet on it | yes |

The shaders are GLSL files in `viewer/shaders/`, one per program and stage, plus `deep_air.glsl` and `deep_shadows.glsl`, which the others use. `viewer/cmake/embed_shaders.cmake` writes them into a generated header, `shaders.hpp`, when they change, so the viewer needs no files to find them.

The tests in `viewer/tests/` follow these layers; those of the weather share a coarse planet, built once per run.
