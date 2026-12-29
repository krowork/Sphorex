// Sphorex Viewer — --record: when each of its frames is due and where it is
// saved, and the move between two of them. Free of any windowing dependency:
// app/deep_runs.cpp saves the pictures.
#pragma once

#include "scene/blast_looks.hpp"
#include "scene/deep_camera.hpp"
#include "scene/deep_controls.hpp"
#include "scene/deep_maps.hpp"
#include "scene/deep_world.hpp"
#include "scene/options.hpp"

#include <filesystem>
#include <optional>

namespace sphorex::viewer {

/// What moves between two frames of a record.
struct RecordScene {
    DeepWorld& world;
    DeepCamera& camera;
    DeepWalker& walker;
    double& t_days;
    DeepOrbit* orbit = nullptr;   ///< null: not in orbit
    DeepIso* iso = nullptr;       ///< null: not in the isometric view
    ClimateMaps* maps = nullptr;  ///< null: the planet has none
    double* waves_s = nullptr;    ///< how long the water's waves have drifted; null: they stand still
    /// The eye left on the surface, which --record-land flies down to.
    const DeepCamera& left_eye;
};

class DeepRecorder {
public:
    /// Of the record that the options ask for, which must outlive it.
    explicit DeepRecorder(const Options& options) : options_(options) {}

    /// After each frame, with whether all in view is in: the picture to save
    /// it as, once it is and a few frames after the last move, however long
    /// that takes; none before.
    [[nodiscard]] std::optional<std::filesystem::path> due(bool all_in);
    /// The picture to save next.
    [[nodiscard]] std::filesystem::path next() const;
    /// The picture due was saved. True once all are.
    bool saved();

    struct Moved {
        bool dug = false;     ///< the cells changed
        bool landed = false;  ///< the flight down from orbit is over
        std::optional<Blast> blast;  ///< it went off
        double seconds = 0.0;        ///< what falls went on for so long
    };
    /// The move between two frames: the time, digging, a walk and a turn on
    /// the ground, a turn round the place looked at in the isometric view, a
    /// spin or the flight down in orbit, and the drift of the tracers and the
    /// waves.
    Moved step(const RecordScene& scene) const;

private:
    void step_orbit(const RecordScene& scene) const;
    void step_iso(const RecordScene& scene) const;
    [[nodiscard]] Moved step_ground(const RecordScene& scene) const;

    const Options& options_;
    int saved_ = 0;   ///< frames saved
    int waited_ = 0;  ///< frames since the last was saved
};

}  // namespace sphorex::viewer
