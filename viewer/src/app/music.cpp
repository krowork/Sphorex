#include "app/music.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

namespace sphorex::viewer {

namespace {

constexpr double kHoldSeconds = 2.0;  ///< a new season lasts this long before it is heard
constexpr double kFadeSeconds = 2.5;
constexpr float kVolume = 0.6f;

bool playable(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".ogg" || ext == ".mp3" || ext == ".wav" || ext == ".qoa";
}

/// The files of a season, in the order they are played.
std::vector<std::string> season_files(const std::filesystem::path& folder, const char* name) {
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    std::error_code ec;
    if (fs::is_directory(folder / name, ec)) {
        for (const fs::directory_entry& e : fs::directory_iterator(folder / name, ec)) {
            if (e.is_regular_file(ec) && playable(e.path())) files.push_back(e.path().string());
        }
        std::ranges::sort(files);
        return files;
    }
    for (const char* ext : {".ogg", ".mp3", ".wav", ".qoa"}) {
        const fs::path p = folder / (std::string(name) + ext);
        if (fs::is_regular_file(p, ec)) return {p.string()};
    }
    return files;
}

}  // namespace

SeasonMusic::SeasonMusic(const std::string& folder) {
    for (const Season s : {Season::Spring, Season::Summer, Season::Autumn, Season::Winter}) {
        voices_[static_cast<std::size_t>(s)].files = season_files(folder, season_name(s));
    }
    if (!any()) return;
    InitAudioDevice();
    audio_ = IsAudioDeviceReady();
    if (!audio_) std::fprintf(stderr, "no audio device: the seasons are silent\n");
}

SeasonMusic::~SeasonMusic() {
    for (Voice& v : voices_) stop(v);
    if (audio_) CloseAudioDevice();
}

bool SeasonMusic::any() const {
    return std::ranges::any_of(voices_, [](const Voice& v) { return !v.files.empty(); });
}

void SeasonMusic::start(Voice& voice) {
    // Files that cannot be read are passed over.
    for (std::size_t tries = 0; tries < voice.files.size() && !voice.music; ++tries) {
        Music m = LoadMusicStream(voice.files[voice.track].c_str());
        if (IsMusicValid(m)) {
            m.looping = voice.files.size() == 1;
            SetMusicVolume(m, static_cast<float>(voice.volume) * kVolume);
            PlayMusicStream(m);
            voice.music = m;
        } else {
            std::fprintf(stderr, "cannot play %s\n", voice.files[voice.track].c_str());
            voice.track = (voice.track + 1) % voice.files.size();
        }
    }
}

void SeasonMusic::stop(Voice& voice) {
    if (!voice.music) return;
    StopMusicStream(*voice.music);
    UnloadMusicStream(*voice.music);
    voice.music.reset();
}

void SeasonMusic::update(std::optional<Season> season, double seconds) {
    if (!audio_) return;
    if (season != asked_) {
        asked_ = season;
        asked_for_ = 0.0;
    }
    asked_for_ += seconds;
    if (asked_ != playing_ && (asked_for_ >= kHoldSeconds || !playing_)) playing_ = asked_;

    for (std::size_t i = 0; i < voices_.size(); ++i) {
        Voice& v = voices_[i];
        const bool heard = playing_ && static_cast<std::size_t>(*playing_) == i;
        const double step = seconds / kFadeSeconds;
        v.volume = std::clamp(v.volume + (heard ? step : -step), 0.0, 1.0);
        if (v.volume <= 0.0) {
            // It starts again from its first movement the next time.
            stop(v);
            v.track = 0;
            continue;
        }
        if (!v.music) start(v);
        if (!v.music) continue;
        UpdateMusicStream(*v.music);
        SetMusicVolume(*v.music, static_cast<float>(v.volume) * kVolume);
        if (!IsMusicStreamPlaying(*v.music)) {
            // That movement is over: the next one, and after the last the first.
            stop(v);
            v.track = (v.track + 1) % v.files.size();
            start(v);
        }
    }
}

}  // namespace sphorex::viewer
