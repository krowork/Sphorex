// Tests of the cell IDs.
#include "test_framework.hpp"

#include <sphorex/sphorex.hpp>

#include <cstdint>
#include <random>
#include <unordered_set>

using namespace sphorex;

TEST_CASE(cell_id_roundtrip) {
    std::mt19937_64 rng(42);
    for (int depth : {0, 1, 2, 7, 20, CellId::kMaxDepth}) {
        for (int base = 0; base < quad_bases(depth); ++base) {
            for (std::uint32_t shell : {0u, 1u, 1234u, CellId::kMaxShells - 1}) {
                const std::uint64_t path = rng() & ((std::uint64_t{1} << quad_bits(depth)) - 1);
                const CellId id = CellId::make(base, depth, path, shell);
                CHECK(id.is_valid());
                CHECK(id.base() == base);
                CHECK(id.depth() == depth);
                CHECK(id.path() == path);
                CHECK(id.quad() == (QuadPath{static_cast<std::uint8_t>(base), path}));
                CHECK(id.shell() == shell);
                CHECK(CellId::from_raw(id.raw()) == id);
                if (depth > 1) {
                    const CellId parent = id.parent();
                    CHECK(parent.depth() == depth - 2 && parent.shell() == shell);
                    CHECK(parent.child(static_cast<int>(path & 3u)) == id);
                }
            }
        }
    }
    CHECK(!CellId{}.is_valid());
    CHECK(CellId{}.to_string() == "CellId(invalid)");
    CHECK(CellId::make(17, 4, 0b0110, 2).to_string() == "B17.D4:12.S2");
    CHECK_THROWS(CellId::make(24));
    CHECK_THROWS(CellId::make(48, 1));
    CHECK_THROWS(CellId::make(-1));
    CHECK_THROWS(CellId::make(0, 41));
    CHECK_THROWS(CellId::make(0, 2, 0b100));
    CHECK_THROWS(CellId::make(0, 3, 0b100));
    CHECK_THROWS(CellId::make(0, 0, 0, CellId::kMaxShells));
    CHECK_THROWS(CellId::make(0).parent());
    CHECK_THROWS(CellId::make(0, 1).parent());
    // Raw value with out-of-range fields → invalid.
    CHECK(!CellId::from_raw(std::uint64_t{24} << CellId::kBaseShift).is_valid());
    CHECK(!CellId::from_raw((std::uint64_t{2} << CellId::kDepthShift) | 0b111).is_valid());
}

TEST_CASE(cell_ids_unique_per_level) {
    const auto cells = surface_cells(6);
    std::unordered_set<CellId> ids;
    for (const auto& c : cells) ids.insert(c.id);
    CHECK(ids.size() == cells.size());
}
