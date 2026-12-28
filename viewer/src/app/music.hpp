// Sphorex Viewer — the music of the seasons: Vivaldi's Four Seasons, one
// concerto for each season of the place the calendar is read at.
//
// Its files are in assets/music: spring, summer, autumn and winter, each a
// file (spring.ogg, spring.mp3...) or a folder whose files are played in the
// order of their names (the movements). A season without files is silent.
#pragma once

#include "app/audio_device.hpp"
#include "scene/calendar.hpp"

#include <raylib.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

class SeasonMusic {
public:
    /// Finds the files under `folder`. The device must outlive it; without
    /// one, it is silent.
    SeasonMusic(const std::string& folder, const AudioDevice& device);
    ~SeasonMusic();
    SeasonMusic(const SeasonMusic&) = delete;
    SeasonMusic& operator=(const SeasonMusic&) = delete;

    /// Some season has music.
    [[nodiscard]] bool any() const;

    /// Lets `seconds` of real time pass with this season, or with none
    /// (silence). A new season is only followed once it has lasted a moment,
    /// so that the time running fast does not jump from one to the next; the
    /// old one then fades out as the new one fades in.
    void update(std::optional<Season> season, double seconds);

private:
    struct Voice {
        std::vector<std::string> files;
        std::size_t track = 0;
        std::optional<Music> music;  ///< open while it is heard
        double volume = 0.0;
    };
    void start(Voice& voice);
    static void stop(Voice& voice);

    bool audio_ = false;
    std::array<Voice, 4> voices_;
    std::optional<Season> playing_;
    std::optional<Season> asked_;
    double asked_for_ = 0.0;  ///< seconds the asked season has lasted
};

}  // namespace sphorex::viewer
