// Sphorex — deterministic hashing: seeds and their independent sub-streams.
//
// Pure functions: the same seed gives the same values on every platform.
// That is why the library draws its numbers with Random rather than with the
// distributions and std::shuffle of <random>, whose results each standard
// library chooses for itself.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace sphorex {

/// SplitMix64 finaliser: good bit diffusion, used to derive seeds and hashes.
[[nodiscard]] constexpr std::uint64_t mix64(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/// Derives an independent seed for a named sub-stream of a generator.
[[nodiscard]] constexpr std::uint64_t derive_seed(std::uint64_t seed, std::uint64_t stream) noexcept {
    return mix64(seed ^ mix64(stream + 0x632BE59BD9B4E019ull));
}

/// A stream of numbers from a seed (SplitMix64): the same on every platform.
class Random {
public:
    explicit constexpr Random(std::uint64_t seed) noexcept : state_(seed) {}

    /// The next 64 bits.
    [[nodiscard]] constexpr std::uint64_t bits() noexcept {
        const std::uint64_t x = state_;
        state_ += 0x9E3779B97F4A7C15ull;
        return mix64(x);
    }
    /// Uniform in [0, 1), in steps of 2^-53.
    [[nodiscard]] constexpr double unit() noexcept { return static_cast<double>(bits() >> 11) * 0x1.0p-53; }
    /// Uniform in [a, b).
    [[nodiscard]] constexpr double uniform(double a, double b) noexcept { return a + (b - a) * unit(); }
    /// Uniform among 0 .. n-1 (n > 0), without the bias of a plain modulo.
    [[nodiscard]] constexpr std::uint64_t below(std::uint64_t n) noexcept {
        const std::uint64_t limit = -n % n;  // 2^64 mod n: the draws under it would favour the low values
        for (;;) {
            const std::uint64_t x = bits();
            if (x >= limit) return x % n;
        }
    }
    /// Puts the items in an order drawn uniformly among all (Fisher–Yates).
    template <class T, std::size_t N>
    constexpr void shuffle(std::span<T, N> items) noexcept {
        for (std::size_t i = items.size(); i > 1; --i) {
            using std::swap;
            swap(items[i - 1], items[static_cast<std::size_t>(below(i))]);
        }
    }

private:
    std::uint64_t state_;
};

}  // namespace sphorex
