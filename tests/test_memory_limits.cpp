// Tests of the memory kept for a deep terrain, by the size of its cells.
#include "test_framework.hpp"

#include <sphorex/deep_ball.hpp>
#include <sphorex/terrain/memory_limits.hpp>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

constexpr std::uint64_t kGiB = std::uint64_t{1} << 30;
constexpr std::size_t kLeastBytes = std::size_t{512} << 20;

double cell_m(int depth) { return DeepBall({.radius = 6'391'000.0, .depth = depth}).shell_thickness(); }

}  // namespace

TEST_CASE(memory_limits_are_the_least_for_cells_of_a_metre) {
    for (const int depth : {40, 45}) {
        CHECK(chunk_capacity_bytes(cell_m(depth), 1024 * kGiB) == kLeastBytes);
        CHECK(piece_capacity_cells(cell_m(depth), 24, 1024 * kGiB) == 4'000'000);
    }
}

TEST_CASE(memory_limits_grow_as_the_cells_shrink) {
    const std::uint64_t much = 1024 * kGiB;
    for (int depth = 46; depth < 52; ++depth) {
        CHECK(chunk_capacity_bytes(cell_m(depth + 1), much) > chunk_capacity_bytes(cell_m(depth), much));
        CHECK(piece_capacity_cells(cell_m(depth + 1), 24, much) > piece_capacity_cells(cell_m(depth), 24, much));
    }
    // What a forest was seen to need at depth 50: 1.1 GiB of chunks, and 64
    // million cells of trees.
    CHECK(chunk_capacity_bytes(cell_m(50), much) >= 2 * kGiB);
    CHECK(piece_capacity_cells(cell_m(50), 24, much) >= 64'000'000);
}

TEST_CASE(memory_limits_are_a_share_of_the_computers) {
    CHECK(chunk_capacity_bytes(cell_m(52), 8 * kGiB) == kGiB);
    CHECK(piece_capacity_cells(cell_m(52), 24, 8 * kGiB) * 24 <= kGiB);
    // Never under the least, with little memory or an unknown one.
    for (const std::uint64_t memory : {std::uint64_t{0}, kGiB / 2}) {
        CHECK(chunk_capacity_bytes(cell_m(52), memory) == kLeastBytes);
        CHECK(piece_capacity_cells(cell_m(52), 24, memory) == 4'000'000);
    }
    CHECK(physical_memory_bytes() > 0);
}
