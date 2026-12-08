// Sphorex — compact cell identifier.
//
// Bit layout of the uint64_t (most to least significant):
//
//   63      61 60    58 57      52 51          40 39                    0
//  +----------+--------+----------+--------------+-----------------------+
//  | octant   | base   | depth    | shell        | path                  |
//  | 3 bits   | 3 bits | 6 bits   | 12 bits      | 40 bits               |
//  +----------+--------+----------+--------------+-----------------------+
//
//  * octant (0..7): bit0 = x<0, bit1 = y<0, bit2 = z<0.
//  * base   (0..5): base triangle within the octant (see grid.hpp).
//  * depth  (0..40): number of bisections applied.
//  * shell  (0..4095): radial shell index (0 = innermost).
//  * path:   the low `depth` bits encode the bisection path; bit (depth-1)
//            is the first bisection and bit 0 the last one.
//            0 = child 0, 1 = child 1 (see SphericalTri::bisect). Hence
//            parent = path >> 1 and child(k) = (path << 1) | k.
//
// The natural ordering of IDs (by raw value) groups by octant, base triangle,
// depth, shell and finally path. The raw value ~0 is the invalid ID (its base
// field is 7).
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace sphorex {

class CellId {
public:
    static constexpr int kPathBits = 40;
    static constexpr int kShellBits = 12;
    static constexpr int kDepthBits = 6;
    static constexpr int kBaseBits = 3;
    static constexpr int kOctantBits = 3;

    static constexpr int kPathShift = 0;
    static constexpr int kShellShift = kPathShift + kPathBits;     // 40
    static constexpr int kDepthShift = kShellShift + kShellBits;   // 52
    static constexpr int kBaseShift = kDepthShift + kDepthBits;    // 58
    static constexpr int kOctantShift = kBaseShift + kBaseBits;    // 61
    static_assert(kOctantShift + kOctantBits == 64, "CellId must use exactly 64 bits");

    static constexpr int kNumOctants = 8;
    static constexpr int kTrianglesPerOctant = 6;
    static constexpr int kNumBaseTriangles = kNumOctants * kTrianglesPerOctant;  // 48
    static constexpr int kMaxDepth = kPathBits;                                  // 40
    static constexpr std::uint32_t kMaxShells = 1u << kShellBits;                // 4096
    static constexpr std::uint64_t kInvalidRaw = ~std::uint64_t{0};

    /// Invalid ID.
    constexpr CellId() noexcept = default;

    /// Reinterprets a raw value (no validation; use is_valid()).
    static constexpr CellId from_raw(std::uint64_t raw) noexcept { return CellId(raw); }

    /// Builds an ID, validating every field. Throws std::invalid_argument if
    /// any field is out of range.
    static CellId make(int octant, int base_triangle, int depth = 0, std::uint64_t path = 0,
                       std::uint32_t shell = 0);

    /// Same as make() but with the global base triangle index
    /// (0..47 = octant * 6 + base_triangle).
    static CellId from_base_index(int base_index, int depth = 0, std::uint64_t path = 0,
                                  std::uint32_t shell = 0);

    [[nodiscard]] constexpr std::uint64_t raw() const noexcept { return raw_; }

    [[nodiscard]] constexpr int octant() const noexcept { return field_int(kOctantShift, kOctantBits); }
    [[nodiscard]] constexpr int base_triangle() const noexcept { return field_int(kBaseShift, kBaseBits); }
    [[nodiscard]] constexpr int base_index() const noexcept {
        return octant() * kTrianglesPerOctant + base_triangle();
    }
    [[nodiscard]] constexpr int depth() const noexcept { return field_int(kDepthShift, kDepthBits); }
    [[nodiscard]] constexpr std::uint64_t path() const noexcept { return field(kPathShift, kPathBits); }
    [[nodiscard]] constexpr std::uint32_t shell() const noexcept {
        return static_cast<std::uint32_t>(field(kShellShift, kShellBits));
    }

    /// Child (0/1) chosen at bisection number `level` (1..depth).
    [[nodiscard]] constexpr int child_at_level(int level) const noexcept {
        return static_cast<int>((path() >> (depth() - level)) & 1u);
    }

    /// Checks that all fields are consistent.
    [[nodiscard]] constexpr bool is_valid() const noexcept {
        const int d = depth();
        return base_triangle() < kTrianglesPerOctant && d <= kMaxDepth &&
               (path() >> d) == 0;  // the path only uses the low `depth` bits
    }

    /// Parent cell in the bisection hierarchy (same shell). Throws
    /// std::logic_error if depth() == 0.
    [[nodiscard]] CellId parent() const;
    /// Child `which` (0 or 1). Throws if kMaxDepth would be exceeded.
    [[nodiscard]] CellId child(int which) const;
    /// Same surface triangle in another radial shell.
    [[nodiscard]] CellId with_shell(std::uint32_t shell) const;
    /// Surface ID (shell 0) — handy as the key of the radial column.
    [[nodiscard]] CellId surface() const { return with_shell(0); }

    /// Human-readable form, e.g. "O3.T5.D4:0110.S2".
    [[nodiscard]] std::string to_string() const;

    friend constexpr auto operator<=>(const CellId&, const CellId&) = default;

private:
    constexpr explicit CellId(std::uint64_t raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr std::uint64_t field(int shift, int bits) const noexcept {
        return (raw_ >> shift) & ((std::uint64_t{1} << bits) - 1u);
    }
    [[nodiscard]] constexpr int field_int(int shift, int bits) const noexcept {
        return static_cast<int>(field(shift, bits));
    }

    std::uint64_t raw_ = kInvalidRaw;
};

}  // namespace sphorex

template <>
struct std::hash<sphorex::CellId> {
    std::size_t operator()(const sphorex::CellId& id) const noexcept {
        return std::hash<std::uint64_t>{}(id.raw());
    }
};
