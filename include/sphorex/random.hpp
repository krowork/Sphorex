// Sphorex — deterministic hashing: seeds and their independent sub-streams.
//
// Pure functions: the same seed gives the same values on every platform.
#pragma once

#include <cstdint>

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

}  // namespace sphorex
