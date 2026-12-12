#!/bin/sh
# Downloads Vivaldi's Four Seasons for the viewer's music of the seasons
# (assets/music/<season>/, one file per movement, about 43 MB in all).
#
# Recordings: John Harrison (violin), Robert Turizziani (conductor), Wichita
# State University Chamber Players, from Wikimedia Commons, under CC BY-SA
# (https://creativecommons.org/licenses/by-sa/4.0/). Composition: Antonio
# Vivaldi, Le quattro stagioni (1725).
set -eu
dir="$(cd "$(dirname "$0")" && pwd)/music"
base=https://upload.wikimedia.org/wikipedia/commons
fetch() {  # season, file name, path on Commons
    mkdir -p "$dir/$1"
    [ -s "$dir/$1/$2" ] && return 0
    echo "$1/$2"
    # Wikimedia limits the rate of downloads: a pause between them, and retries.
    curl -fL --retry 5 --retry-delay 30 --max-time 300 -A "SphorexViewer/1.0 (fetch_music.sh)" -o "$dir/$1/$2.part" "$base/$3"
    mv "$dir/$1/$2.part" "$dir/$1/$2"
    sleep 5
}
fetch spring 1-allegro.ogg f/ff/Vivaldi_-_Four_Seasons_1_Spring_mvt_1_Allegro_-_John_Harrison_violin.oga
fetch spring 2-largo.ogg 9/9f/Vivaldi_-_Four_Seasons_1_Spring_mvt_2_Largo_-_John_Harrison_violin.oga
fetch spring 3-allegro.ogg d/d9/Vivaldi_-_Four_Seasons_1_Spring_mvt_3_Allegro_-_John_Harrison_violin.oga
fetch summer 1-allegro-non-molto.ogg a/a5/Vivaldi_-_Four_Seasons_2_Summer_mvt_1_Allegro_non_molto_-_John_Harrison_violin.oga
fetch summer 2-adagio.ogg 5/55/Vivaldi_-_Four_Seasons_2_Summer_mvt_2_Adagio_-_John_Harrison_violin.oga
fetch summer 3-presto.ogg f/fa/Vivaldi_-_Four_Seasons_2_Summer_mvt_3_Presto_-_John_Harrison_violin.oga
fetch autumn 1-allegro.ogg 0/0f/Vivaldi_-_Four_Seasons_3_Autumn_mvt_1_Allegro_-_John_Harrison_violin.oga
fetch autumn 2-adagio-molto.ogg 8/8b/Vivaldi_-_Four_Seasons_3_Autumn_mvt_2_Adagio_molto_-_John_Harrison_violin.oga
fetch autumn 3-allegro.ogg c/cf/Vivaldi_-_Four_Seasons_3_Autumn_mvt_3_Allegro_-_John_Harrison_violin.oga
fetch winter 1-allegro-non-molto.ogg 2/2a/Vivaldi_-_Four_Seasons_4_Winter_mvt_1_Allegro_non_molto_-_John_Harrison_violin.oga
fetch winter 2-largo.ogg b/b1/11_-_Vivaldi_Winter_mvt_2_Largo_-_John_Harrison_violin.ogg
fetch winter 3-allegro.ogg 2/21/12_-_Vivaldi_Winter_mvt_3_Allegro_-_John_Harrison_violin.ogg
echo "done: $dir"
