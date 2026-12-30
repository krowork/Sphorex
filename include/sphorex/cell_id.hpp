// Sphorex — compact cell identifier.
//
// A quad of a depth (quad_grid.hpp) and a radial shell, in a uint64_t (most to
// least significant):
//
//   63         58 57      52 51          40 39                    0
//  +-------------+----------+--------------+-----------------------+
//  | base        | depth    | shell        | path                  |
//  | 6 bits      | 6 bits   | 12 bits      | 40 bits               |
//  +-------------+----------+--------------+-----------------------+
//
//  * base   (0..23 at even depths, 0..47 at odd ones): QuadPath::base.
//  * depth  (0..40): every one doubles the quads.
//  * shell  (0..4095): radial shell index (0 = innermost).
//  * path:   the low quad_bits(depth) bits, two for each quartering, the
//            first highest (QuadPath::path). A quad is parted in four two
//            depths finer: parent = path >> 2 and child(k) = path << 2 | k.
//
// The natural ordering of IDs (by raw value) groups by base, depth, shell and
// finally path. The raw value ~0 is the invalid ID (its base is 63).
#pragma once

#include "sphorex/quad_grid.hpp"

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
    static constexpr int kBaseBits = 6;

    static constexpr int kPathShift = 0;
    static constexpr int kShellShift = kPathShift + kPathBits;     // 40
    static constexpr int kDepthShift = kShellShift + kShellBits;   // 52
    static constexpr int kBaseShift = kDepthShift + kDepthBits;    // 58
    static_assert(kBaseShift + kBaseBits == 64, "CellId must use exactly 64 bits");

    static constexpr int kMaxDepth = kPathBits;                    // 40
    static constexpr std::uint32_t kMaxShells = 1u << kShellBits;  // 4096
    static constexpr std::uint64_t kInvalidRaw = ~std::uint64_t{0};

    /// Invalid ID.
    constexpr CellId() noexcept = default;

    /// Reinterprets a raw value (no validation; use is_valid()).
    static constexpr CellId from_raw(std::uint64_t raw) noexcept { return CellId(raw); }

    /// Builds an ID, validating every field. Throws std::invalid_argument if
    /// any field is out of range.
    static CellId make(int base, int depth = 0, std::uint64_t path = 0, std::uint32_t shell = 0);

    [[nodiscard]] constexpr std::uint64_t raw() const noexcept { return raw_; }

    [[nodiscard]] constexpr int base() const noexcept { return field_int(kBaseShift, kBaseBits); }
    [[nodiscard]] constexpr int depth() const noexcept { return field_int(kDepthShift, kDepthBits); }
    [[nodiscard]] constexpr std::uint64_t path() const noexcept { return field(kPathShift, kPathBits); }
    [[nodiscard]] constexpr std::uint32_t shell() const noexcept {
        return static_cast<std::uint32_t>(field(kShellShift, kShellBits));
    }
    [[nodiscard]] constexpr QuadPath quad() const noexcept { return {static_cast<std::uint8_t>(base()), path()}; }

    /// Checks that all fields are consistent.
    [[nodiscard]] constexpr bool is_valid() const noexcept {
        const int d = depth();
        return d <= kMaxDepth && base() < quad_bases(d) && (path() >> quad_bits(d)) == 0;
    }

    /// The quad this one is a quarter of, two depths coarser (same shell).
    /// Throws std::logic_error if depth() < 2.
    [[nodiscard]] CellId parent() const;
    /// Quarter `which` (0..3), two depths finer. Throws if kMaxDepth would be
    /// exceeded.
    [[nodiscard]] CellId child(int which) const;
    /// Same surface quad in another radial shell.
    [[nodiscard]] CellId with_shell(std::uint32_t shell) const;
    /// Surface ID (shell 0) — handy as the key of the radial column.
    [[nodiscard]] CellId surface() const { return with_shell(0); }

    /// Human-readable form, the path as a digit (0..3) a quartering, e.g.
    /// "B17.D4:12.S2".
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
