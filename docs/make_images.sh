#!/usr/bin/env bash
# Renders the documentation's pictures and animations again with the viewer,
# into docs/images. Needs the viewer built (build-viewer, or $VIEWER), a
# window to draw in and ImageMagick 7 (magick). Takes some 70 minutes in two
# runs at once (see below).
#
#   docs/make_images.sh [work folder] [part...]
#
# The parts are orbit, ground, biomes, samples, moon, isometric, physics,
# animations, biome-walks, maps and map-pictures (the maps' pictures without their
# animations); all but map-pictures, which maps includes, by default. The animations may be made
# apart, as sky-animations, walk-animations and flight-animations, and the
# walks in the biomes as open-walks and forest-walks: two runs at once, each
# with a work folder of its own, take some 2 GB of memory each. The diagrams
# of the grid are drawn by docs/make_diagrams.py instead.
# The frames are kept in the work folder (a temporary one by default). Every
# picture is taken with --screenshot or --record, which wait for all in view
# before saving, so the same build makes the same pictures.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
viewer=${VIEWER:-$root/build-viewer/viewer/sphorex_viewer}
out=$root/docs/images
work=${1:-$(mktemp -d)}
shift $(($# > 0 ? 1 : 0))
(($# > 0)) || set -- orbit ground biomes samples moon isometric physics animations biome-walks maps
parts=("$@")
mkdir -p "$work" "$out"
cd "$work"
echo "frames in $work"

# shot name args...: one picture, name.png.
shot() {
    local name=$1
    shift
    "$viewer" --no-ui --screenshot "$name.png" "$@" > "$name.log" 2>&1 || { echo "failed: $name" >&2; exit 1; }
}
# record name frames args...: frames in name/frame_0000.png and on.
record() {
    local name=$1 frames=$2
    shift 2
    rm -rf "$name"
    "$viewer" --no-ui --record "$frames" "$name" "$@" > "$name.log" 2>&1 || { echo "failed: $name" >&2; exit 1; }
}
# gif name delay width [crop]: name/*.png as an animation, `delay` hundredths
# of a second a frame, `width` pixels wide, cropped first around the middle.
gif() {
    local name=$1 delay=$2 width=$3 crop=${4:-}
    local args=()
    [[ -n $crop ]] && args=(-gravity center -crop "$crop+0+0" +repage)
    magick "$name"/frame_*.png "${args[@]}" -resize "${width}x" -fuzz 2% -layers Optimize -set delay "$delay" \
        -loop 0 "$out/$name.gif"
}
# jpg name width [crop]: name.png as a JPEG.
jpg() {
    local name=$1 width=$2 crop=${3:-}
    local args=()
    [[ -n $crop ]] && args=(-gravity center -crop "$crop+0+0" +repage)
    magick "$name.png" "${args[@]}" -resize "${width}x" -quality 85 "$out/$name.jpg"
}

# Places: a tropical forest, a valley of dry grass, a river in its valley,
# one lined with jungle through the savanna, and a side of the planet with
# land and sea, by day, from orbit.
tropic=(--stand 2.43 122.60)
valley=(--stand 11.4549 -92.0626)
river_valley=(--stand -1.9064 142.5133 --deep-height 600 --look 275 -18)
river_woods=(--stand -14.9153 -153.8043 --no-clouds)
side=(--stand 15 150 --time 0.3)

orbit() {
    echo "the planet from orbit and from the ground"
    shot deep-orbit --deep-orbit "${side[@]}"
    jpg deep-orbit 760 860x860
    shot deep-surface "${valley[@]}" --deep-height 1.7 --look 45 0
    jpg deep-surface 1020
    # The plates' land and sea, under no clouds.
    shot orbit-terrain --deep-orbit --no-clouds "${side[@]}"
    jpg orbit-terrain 760 860x860
}

ground() {
    echo "the ground of the biomes, and the rivers"
    shot coast-tropical "${tropic[@]}" --deep-height 40 --look 0 -3
    jpg coast-tropical 1020
    shot desert --stand -23.25 142.50 --deep-height 40 --look 0 -3
    jpg desert 1020
    # A desert, for the clouds over it.
    shot altocumulus --stand -20.3250 140.1391 --deep-height 40 --look 28 -1
    jpg altocumulus 1020
    shot snowy-peaks --stand 45.30 -24.89 --deep-height 400 --look 0 0
    jpg snowy-peaks 1020
    # One of the widest rivers, near its mouth, and one in its valley.
    shot river --stand -0.4758 76.2333 --deep-height 600 --look 274 -20
    jpg river 1020
    shot river-valley "${river_valley[@]}"
    jpg river-valley 1020
    shot river-woods "${river_woods[@]}" --deep-height 300 --look 305 -20
    jpg river-woods 1020
}

biomes() {
    echo "the ground of more biomes, and a plateau under snow"
    shot grassland --stand -31.0140 -171.4819 --deep-height 40 --look 135 -3
    jpg grassland 1020
    # Dry grass down to a shallow sea.
    shot savanna --stand -16.8884 -168.7220 --deep-height 40 --look 180 -5
    jpg savanna 1020
    shot taiga --stand -50.2411 -55.5410 --deep-height 40 --look 0 -3
    jpg taiga 1020
    shot tundra --stand 41.88 5.26 --deep-height 40 --look 0 -3
    jpg tundra 1020
    shot ice-sheet --stand 33.5787 -98.6478 --deep-height 300 --look 0 -10
    jpg ice-sheet 1020
}

samples() {
    echo "what stands on the ground of each biome"
    # sample biome latitude longitude: its pieces, 5 m over the ground there.
    sample() {
        shot "samples-$1" --stand "$2" "$3" --deep-height 5 --look 0 3 --no-clouds --samples "$1"
    }
    sample tropical-forest 2.43 122.60
    sample savanna 13.59 60.27
    sample desert -23.25 142.50
    sample cold-desert -27.96 138.02
    sample grassland -31.0140 -171.4819
    sample temperate-forest -0.0580 -113.8439
    sample taiga -50.2411 -55.5410
    sample cold-steppe 13.59 60.27
    sample tundra 7.8169 147.1491
    sample ice -16.3196 -107.9733
    magick montage samples-{tropical-forest,savanna,desert,cold-desert,grassland,temperate-forest,taiga,cold-steppe,tundra,ice}.png \
        -tile 2x5 -geometry 800x+4+4 -quality 85 "$out/samples.jpg"
}

moon() {
    echo "the full moon rising at dusk, through the binoculars"
    shot moon --stand 38.6 14.3 --deep-height 1500 --time 112.9874 --look 103.8 8.4 --zoom 40 --no-clouds
    jpg moon 600 760x560
}

isometric() {
    echo "the isometric view: the snowy peaks, and a turn round a river"
    shot isometric --stand 45.30 -24.89 --look 0 0 --deep-iso 8000 --no-clouds
    jpg isometric 1020
    # The river of river-woods, once all round.
    record isometric-turn 60 "${river_woods[@]}" --look 305 0 --deep-iso 1200 --record-turn 6
    gif isometric-turn 10 480
}

physics() {
    echo "a birch cut through, a pillar of sandstone blown up, and one with a hole"
    # In cells of 32 cm, its trunk cut 44 m away.
    record felled 46 --stand -50.45273 -55.80706 --deep-height 1.7 --look 246 0 --no-clouds \
        --set deep.depth=48 --record-dig 3 --record-fall 0.12
    gif felled 10 560
    local pillar=(--stand -23.249109290093678 142.499578476932 --deep-height 1.7 --no-clouds)
    record blast 44 "${pillar[@]}" --look 336 4 --record-blast 500 --record-fall 0.1
    gif blast 10 560
    # Dug through at the foot, where what is left bears it, and at the neck.
    record pillar-foot 8 "${pillar[@]}" --look 336 5 --record-dig 3
    record pillar-neck 8 "${pillar[@]}" --look 336 17 --record-dig 4 --record-fall 0.6
    magick pillar-foot/frame_0000.png pillar-foot/frame_0007.png pillar-neck/frame_0007.png -gravity center \
        -crop 620x860+0+0 +repage -resize 340x +append -quality 85 "$out/pillar.jpg"
}

animations() {
    sky_animations
    walk_animations
    flight_animations
}

sky_animations() {
    echo "the planet turning, a day in the tropics, and its cumulus"
    record orbit-spin 24 --deep-orbit --stand 20 180 --time 0.3 --record-spin -15
    gif orbit-spin 18 400 760x560
    record day-coast 24 "${tropic[@]}" --deep-height 40 --look 0 -3 --time 0 --record-hours 1
    gif day-coast 25 480
    record cumulus 30 "${tropic[@]}" --deep-height 40 --look 0 6 --time 0.33 --record-hours 0.0504
    gif cumulus 15 480
    echo "a storm's morning in the tropics"
    # The towers grow from 07:00 and rain in showers from some 09:00, ten minutes a frame.
    record storm 24 --stand -4 -34 --deep-height 40 --look 0 5 --time 39.64 --record-hours 0.1667
    gif storm 25 480
}

walk_animations() {
    echo "a walk along a valley, and a climb up a hillside"
    record walk 80 "${valley[@]}" --deep-height 1.7 --look 45 0 --record-walk 0.8 --record-turn -0.25
    gif walk 8 480
    # Up a hillside of sand, in the afternoon sun.
    record hillside 64 --stand -20.8807 140.6621 --deep-height 1.7 --look 90 0 --time 3.507 --record-walk 1.5
    gif hillside 8 480
}

flight_animations() {
    echo "a flight down from orbit to a river"
    # Down to the river of river-valley, a twentieth of the flight's seconds
    # a frame; it lands at the 80th.
    record landing 84 --deep-orbit "${river_valley[@]}" --record-land 0.05
    gif landing 8 480
    echo "a moat dug all around, in the tropical forest"
    # A ball dug where the eye looks, turning 12° a frame: twice round.
    record dig 60 "${tropic[@]}" --deep-height 1.7 --look 0 -28 --time 0.36 --record-dig 1 --record-turn 12
    gif dig 8 480
}

# biome_walk biome latitude longitude heading [args...]: some 40 m on foot
# there, in the morning. The places are where the biome is by itself, or nearly.
biome_walk() {
    local biome=$1 latitude=$2 longitude=$3 heading=$4
    shift 4
    record "walk-$biome" 48 --stand "$latitude" "$longitude" --deep-height 1.7 --look "$heading" 0 \
        --record-walk 0.8 "$@"
    gif "walk-$biome" 8 400
}

biome_walks() {
    open_walks
    forest_walks
}

open_walks() {
    echo "walks in the open biomes"
    biome_walk savanna 13.59 60.27 0
    biome_walk desert -22.5912 147.4851 315
    biome_walk cold-desert -25.9602 145.1259 45 --no-clouds  # else overcast
    biome_walk grassland -31.0140 -171.4819 135
    biome_walk tundra -13.8465 -93.8198 270
    biome_walk ice -38.2140 54.1262 225 --no-clouds  # else in the fog
}

forest_walks() {
    echo "walks in the forests"
    biome_walk tropical-forest -7.2349 140.5942 315
    biome_walk temperate-forest -0.0580 -113.8439 270
    biome_walk taiga -50.45273 -55.80706 240 --no-clouds  # else overcast
}

# The maps' pictures: the four side by side, and three of them alone.
map_pictures() {
    echo "the maps of the climate from orbit"
    local over=(--deep-orbit --no-clouds "${side[@]}")
    for map in temperature rain clouds currents; do
        shot "map-$map" "${over[@]}" --map "$map"
    done
    magick map-temperature.png map-rain.png map-clouds.png map-currents.png -gravity center -crop 760x860+0+0 \
        +repage -resize 380x +append -quality 85 "$out/maps.jpg"
    for map in temperature rain clouds; do
        jpg "map-$map" 440 760x860
    done
}

maps() {
    map_pictures
    local over=(--deep-orbit --no-clouds "${side[@]}")
    # The winds and the currents drifting, the planet turning slowly under them.
    record map-wind 48 "${over[@]}" --map wind --record-spin -1
    gif map-wind 7 440 760x860
    record map-currents 48 "${over[@]}" --map currents --record-spin -1
    gif map-currents 7 440 760x860
    # The temperature over a year, a fortnight a frame.
    record map-year 26 "${over[@]}" --map temperature --record-hours 337.15
    gif map-year 20 440 760x860
}

for part in "${parts[@]}"; do
    case $part in
        orbit | ground | biomes | samples | moon | isometric | physics | animations | maps) "$part" ;;
        sky-animations) sky_animations ;;
        walk-animations) walk_animations ;;
        flight-animations) flight_animations ;;
        biome-walks) biome_walks ;;
        open-walks) open_walks ;;
        forest-walks) forest_walks ;;
        map-pictures) map_pictures ;;
        *) echo "unknown part: $part (orbit, ground, biomes, samples, moon, isometric, physics, animations, sky-animations, walk-animations, flight-animations, biome-walks, open-walks, forest-walks, maps or map-pictures)" >&2; exit 1 ;;
    esac
done
ls -la "$out"
