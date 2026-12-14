// Sphorex — indices of one kind of thing.
//
// The planet's columns and the climate's mesh cells are both numbered from
// 0, and a column index given where a mesh cell is meant still compiles and
// runs, wrongly. An Index of a kind is built from a number only explicitly,
// so where a function takes one kind the other is refused; it still reads as
// its number, so it indexes vectors and compares with counts as before.
//
//     for (const ColumnIndex c : indices<ColumnIndex>(map.column_count()))
//         t += map.temperature(t_days, c) * weights[c];
#pragma once

#include <compare>
#include <cstddef>
#include <iterator>

namespace sphorex {

template <class Tag>
class Index {
public:
    constexpr Index() noexcept = default;
    constexpr explicit Index(std::size_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr std::size_t value() const noexcept { return value_; }
    constexpr operator std::size_t() const noexcept { return value_; }  // NOLINT: reads as its number

    constexpr Index& operator++() noexcept {
        ++value_;
        return *this;
    }
    /// Steps over `n` indices of the same kind.
    constexpr Index& operator+=(std::size_t n) noexcept {
        value_ += n;
        return *this;
    }

    friend constexpr bool operator==(Index, Index) noexcept = default;
    friend constexpr auto operator<=>(Index, Index) noexcept = default;

private:
    std::size_t value_ = 0;
};

/// A column of the planet: an element of VoxelPlanet::columns(), and the
/// same index in every model given per column (ClimateMap, Rivers, Biomes,
/// PlanetCells).
using ColumnIndex = Index<struct ColumnTag>;
/// A cell of the climate's mesh (ClimateMap::mesh(), YearlyField,
/// Precipitation).
using MeshCellIndex = Index<struct MeshCellTag>;

/// The indices 0 … count − 1 of a kind, for a range-for.
template <class I>
class IndexRange {
public:
    class iterator {
    public:
        using value_type = I;
        using difference_type = std::ptrdiff_t;

        constexpr iterator() noexcept = default;
        constexpr explicit iterator(std::size_t at) noexcept : at_(at) {}
        constexpr I operator*() const noexcept { return I{at_}; }
        constexpr iterator& operator++() noexcept {
            ++at_;
            return *this;
        }
        constexpr iterator operator++(int) noexcept {
            iterator was = *this;
            ++at_;
            return was;
        }
        friend constexpr bool operator==(iterator, iterator) noexcept = default;

    private:
        std::size_t at_ = 0;
    };

    constexpr explicit IndexRange(std::size_t count) noexcept : count_(count) {}
    [[nodiscard]] constexpr iterator begin() const noexcept { return iterator(0); }
    [[nodiscard]] constexpr iterator end() const noexcept { return iterator(count_); }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return count_; }

private:
    std::size_t count_ = 0;
};

template <class I>
[[nodiscard]] constexpr IndexRange<I> indices(std::size_t count) noexcept {
    return IndexRange<I>(count);
}

}  // namespace sphorex
