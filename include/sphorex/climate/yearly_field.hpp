// Sphorex climate — a quantity of every cell of the climate mesh through the
// year.
#pragma once

#include "sphorex/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sphorex::climate {

namespace detail {
struct Moment;  // a time between two samples (src/sphorex/climate/detail.hpp)
}

/// What sample k of a year stands for.
enum class SampleKind : std::uint8_t {
    State,  ///< the state at t = k·year/samples
    Mean,   ///< the mean over the interval that starts there
};

/// One value per sample of the year and cell. Between the samples it is
/// interpolated linearly, from one state to the next or from the middle of one
/// interval to that of the next, and the year repeats itself. Only for T =
/// double and Vec3.
template <class T>
class YearlyField {
public:
    /// No samples and no cells.
    YearlyField() = default;
    /// All `value` (zero by default), to be filled through sample().
    YearlyField(int samples, std::size_t cells, double year_days, SampleKind kind, const T& value = T{})
        : samples_(samples), cells_(cells), year_days_(year_days), kind_(kind),
          values_(static_cast<std::size_t>(samples) * cells, value) {}

    [[nodiscard]] int samples_per_year() const noexcept { return samples_; }
    [[nodiscard]] std::size_t cell_count() const noexcept { return cells_; }
    [[nodiscard]] SampleKind kind() const noexcept { return kind_; }

    /// Sample k (0 ≤ k < samples_per_year()) of cell i.
    [[nodiscard]] const T& sample(int k, std::size_t i) const { return values_[index(k, i)]; }
    [[nodiscard]] T& sample(int k, std::size_t i) { return values_[index(k, i)]; }
    /// Every sample, k-major (samples_per_year() × cell_count()).
    [[nodiscard]] std::span<const T> samples() const noexcept { return values_; }

    /// The value of cell i (< cell_count()) at time t (days, periodic in the
    /// year).
    [[nodiscard]] T at(double t_days, std::size_t i) const;
    /// at(t, i) of every cell (e.g. for ClimateMap::column_field).
    [[nodiscard]] std::vector<T> field(double t_days) const;

private:
    [[nodiscard]] std::size_t index(int k, std::size_t i) const {
        return static_cast<std::size_t>(k) * cells_ + i;
    }
    /// The samples around time t.
    [[nodiscard]] detail::Moment moment(double t_days) const;

    int samples_ = 0;
    std::size_t cells_ = 0;
    double year_days_ = 0.0;
    SampleKind kind_ = SampleKind::State;
    std::vector<T> values_;
};

extern template class YearlyField<double>;
extern template class YearlyField<Vec3>;

}  // namespace sphorex::climate
