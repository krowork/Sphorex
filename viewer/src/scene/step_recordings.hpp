// Sphorex Viewer — recordings of feet on some grounds, for the steps of
// sound_synth.hpp. There are fewer of them than grounds: each ground is made
// of one or two, slower or faster and duller. Who loads them gives their
// samples (app/sounds.cpp reads those in assets/steps).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace sphorex::viewer {

/// What was trodden on. "Grass" is dry sand too, for the ear: it crackles.
/// Brush and Rustle have no files: they are made of each of Grass and Leaves,
/// without their crackles, for what is green and bends under a foot.
enum class StepTake : std::uint8_t { Grass, Stone, Leaves, Gravel, Mud, Wood, Snow, Brush, Rustle };
/// Those with files.
inline constexpr std::size_t kStepTakes = 7;
/// Their files are these, then _1, _2... (grass_1.ogg).
inline constexpr std::array<std::string_view, kStepTakes> kStepTakeNames{"grass", "stone", "leaves", "gravel",
                                                                         "mud",   "wood",  "snow"};

class StepRecordings {
public:
    /// How loud a footfall is, at its loudest 50 ms (its root mean square).
    static constexpr double kLoudness = 0.2;

    /// Adds a footfall, in samples of one channel at `rate`: cut to where it
    /// begins, without the rumble under it, as loud as the others and faded
    /// out at its end. One that is silent is left out.
    void add(StepTake of, std::vector<float> samples, double rate);

    struct Take {
        std::vector<float> samples;
        double rate = 44'100.0;
    };
    [[nodiscard]] const std::vector<Take>& of(StepTake what) const { return takes_[static_cast<std::size_t>(what)]; }
    /// The weight that lands, for under any of them: the feet on stone, played
    /// kWeightRate as fast, and of that only the lowest sounds.
    [[nodiscard]] const std::vector<Take>& weights() const { return weights_; }
    static constexpr double kWeightRate = 0.38;
    /// Is there some of each?
    [[nodiscard]] bool complete() const;

private:
    std::array<std::vector<Take>, kStepTakes + 2> takes_;  ///< and Brush and Rustle
    std::vector<Take> weights_;
};

}  // namespace sphorex::viewer
