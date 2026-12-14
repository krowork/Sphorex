// Sphorex Viewer — the simulated time: its speed, its pauses and the weather's
// own clock. Free of any windowing dependency, like scene.hpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

namespace sphorex::viewer {

/// Time speed slider: position 0 stops the time; positions 1..100 go
/// logarithmically from 1 simulated minute to 100 simulated days per second.
struct TimeSpeed {
    static constexpr double kMaxPosition = 100.0;
    static constexpr double kDefaultPosition = 45.0;  // about 3.3 hours per second

    [[nodiscard]] static double days_per_second(double position) {
        if (position <= 0.0) return 0.0;
        const double lo = std::log10(1.0 / 1440.0);
        const double hi = std::log10(100.0);
        const double t = (std::min(position, kMaxPosition) - 1.0) / (kMaxPosition - 1.0);
        return std::pow(10.0, lo + (hi - lo) * t);
    }

    [[nodiscard]] static std::string format(double position) {
        const double d = days_per_second(position);
        char b[48];
        if (d <= 0.0) return "stopped";
        if (d < 1.0 / 24.0) std::snprintf(b, sizeof b, "%.1f min/s", d * 1440.0);
        else if (d < 1.0) std::snprintf(b, sizeof b, "%.2f h/s", d * 24.0);
        else std::snprintf(b, sizeof b, "%.1f days/s", d);
        return b;
    }
};

/// Fastest time speed (days per second) at which the clouds' pattern moves.
inline constexpr double kWeatherDaysPerSecond = 2.0;

/// The time shown. Single clouds cannot be followed when the days fly by:
/// their pattern is then held still and only the cover follows the seasons, so
/// the weather has a clock of its own, which falls behind.
class SimClock {
public:
    /// `speed`: a TimeSpeed position.
    explicit SimClock(double days = 0.0, double speed = TimeSpeed::kDefaultPosition)
        : days_(days), weather_days_(days), speed_(speed) {}

    /// Simulated time.
    [[nodiscard]] double days() const { return days_; }
    /// Clock of the clouds' pattern.
    [[nodiscard]] double weather_days() const { return weather_days_; }
    /// TimeSpeed position (0 = stopped).
    [[nodiscard]] double speed() const { return speed_; }
    void set_speed(double position) { speed_ = position; }

    /// Lets this much real time pass.
    void advance(double seconds) {
        const double days = TimeSpeed::days_per_second(speed_) * seconds;
        days_ += days;
        if (weather_moves()) weather_days_ += days;
    }

    /// Stops the time, or restarts it at the speed it had before.
    void toggle_pause() {
        if (speed_ > 0.0) {
            resume_speed_ = speed_;
            speed_ = 0.0;
        } else {
            speed_ = resume_speed_ > 0.0 ? resume_speed_ : TimeSpeed::kDefaultPosition;
        }
    }

    /// Weather time of the storms shown; none while the time runs too fast to
    /// follow them.
    [[nodiscard]] std::optional<double> storm_days() const {
        return weather_moves() ? std::optional(weather_days_) : std::nullopt;
    }
    /// The hour of storm_days(), to know when the storms have moved.
    [[nodiscard]] long long storm_hour() const {
        return weather_moves() ? static_cast<long long>(std::floor(weather_days_ * 24.0))
                               : std::numeric_limits<long long>::min();
    }

private:
    [[nodiscard]] bool weather_moves() const { return TimeSpeed::days_per_second(speed_) <= kWeatherDaysPerSecond; }

    double days_;
    double weather_days_;
    double speed_;
    double resume_speed_ = 0.0;  ///< speed restored by toggle_pause()
};

}  // namespace sphorex::viewer
