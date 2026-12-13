// Tests of the cell IDs.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <cstdint>
#include <random>
#include <unordered_set>

using namespace sphorex;

TEST_CASE(cell_id_roundtrip) {
    std::mt19937_64 rng(42);
    for (int octant = 0; octant < 8; ++octant) {
        for (int base = 0; base < 6; ++base) {
            for (int depth : {0, 1, 7, 20, CellId::kMaxDepth}) {
                for (std::uint32_t shell : {0u, 1u, 1234u, CellId::kMaxShells - 1}) {
                    const std::uint64_t mask =
                        depth == 0 ? 0 : (~std::uint64_t{0} >> (64 - depth));
                    const std::uint64_t path = rng() & mask;
                    const CellId id = CellId::make(octant, base, depth, path, shell);
                    CHECK(id.is_valid());
                    CHECK(id.octant() == octant);
                    CHECK(id.base_triangle() == base);
                    CHECK(id.base_index() == octant * 6 + base);
                    CHECK(id.depth() == depth);
                    CHECK(id.path() == path);
                    CHECK(id.shell() == shell);
                    CHECK(CellId::from_raw(id.raw()) == id);
                    if (depth > 0) {
                        const CellId parent = id.parent();
                        CHECK(parent.child(id.child_at_level(depth)) == id);
                        CHECK(parent.shell() == shell);
                    }
                }
            }
        }
    }
    CHECK(!CellId{}.is_valid());
    CHECK(CellId{}.to_string() == "CellId(invalid)");
    CHECK(CellId::make(3, 5, 4, 0b0110, 2).to_string() == "O3.T5.D4:0110.S2");
    CHECK_THROWS(CellId::make(8, 0));
    CHECK_THROWS(CellId::make(0, 6));
    CHECK_THROWS(CellId::make(0, 0, 41));
    CHECK_THROWS(CellId::make(0, 0, 2, 0b100));
    CHECK_THROWS(CellId::make(0, 0, 0, 0, CellId::kMaxShells));
    CHECK_THROWS(CellId::make(0, 0).parent());
    // Raw value with out-of-range fields → invalid.
    CHECK(!CellId::from_raw(std::uint64_t{6} << CellId::kBaseShift).is_valid());
    CHECK(!CellId::from_raw((std::uint64_t{2} << CellId::kDepthShift) | 0b111).is_valid());
}

TEST_CASE(cell_ids_unique_per_level) {
    const auto cells = surface_cells(6);
    std::unordered_set<CellId> ids;
    for (const auto& c : cells) ids.insert(c.id);
    CHECK(ids.size() == cells.size());
}
