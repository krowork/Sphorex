// Sphorex Viewer — whether what a picture waits for still comes: a slow
// computer takes long, but goes on; what is stuck does not.
#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace sphorex::viewer {

class LoadingWatch {
public:
    /// How far the loading is: counts of what is done and of what is left,
    /// any of which changes as it goes on.
    using Progress = std::array<std::size_t, 8>;

    /// It is stuck after this long without a change (s): far longer than any
    /// one thing takes to make (some seconds, for a whole sky).
    static constexpr double kStuckS = 120.0;

    /// After each frame, at a time `now` (s): has nothing changed in kStuckS?
    [[nodiscard]] bool stuck(const Progress& progress, double now) {
        if (!last_ || *last_ != progress) {
            last_ = progress;
            changed_at_ = now;
        }
        return now - changed_at_ >= kStuckS;
    }

    /// What is waited for from now on is something else.
    void restart() noexcept { last_.reset(); }

private:
    std::optional<Progress> last_;
    double changed_at_ = 0.0;
};

}  // namespace sphorex::viewer
