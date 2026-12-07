// Sphorex — identificador compacto de celda.
//
// Disposición de bits del uint64_t (de más a menos significativo):
//
//   63      61 60    58 57      52 51          40 39                    0
//  +----------+--------+----------+--------------+-----------------------+
//  | octante  | base   | depth    | shell        | path                  |
//  | 3 bits   | 3 bits | 6 bits   | 12 bits      | 40 bits               |
//  +----------+--------+----------+--------------+-----------------------+
//
//  * octante (0..7): bit0 = x<0, bit1 = y<0, bit2 = z<0.
//  * base    (0..5): triángulo base dentro del octante (ver grid.hpp).
//  * depth   (0..40): número de bisecciones aplicadas.
//  * shell   (0..4095): índice de capa radial (0 = la más interior).
//  * path:    los `depth` bits bajos codifican la ruta de bisección; el bit
//             (depth-1) es la primera bisección y el bit 0 la última.
//             0 = hijo 0, 1 = hijo 1 (ver SphericalTri::bisect). Así
//             parent = path >> 1 y child(k) = (path << 1) | k.
//
// El orden natural de los ID (por valor raw) agrupa por octante, triángulo
// base, profundidad, capa y finalmente ruta. El valor raw = ~0 es el ID
// inválido (su campo base vale 7).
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
    static_assert(kOctantShift + kOctantBits == 64, "CellId debe ocupar exactamente 64 bits");

    static constexpr int kNumOctants = 8;
    static constexpr int kTrianglesPerOctant = 6;
    static constexpr int kNumBaseTriangles = kNumOctants * kTrianglesPerOctant;  // 48
    static constexpr int kMaxDepth = kPathBits;                                  // 40
    static constexpr std::uint32_t kMaxShells = 1u << kShellBits;                // 4096
    static constexpr std::uint64_t kInvalidRaw = ~std::uint64_t{0};

    /// ID inválido.
    constexpr CellId() noexcept = default;

    /// Reinterpreta un valor crudo (no valida; usar is_valid()).
    static constexpr CellId from_raw(std::uint64_t raw) noexcept { return CellId(raw); }

    /// Construye un ID validando cada campo. Lanza std::invalid_argument si
    /// algún campo está fuera de rango.
    static CellId make(int octant, int base_triangle, int depth = 0, std::uint64_t path = 0,
                       std::uint32_t shell = 0);

    /// Igual que make() pero con el índice global de triángulo base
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

    /// Hijo (0/1) elegido en la bisección número `level` (1..depth).
    [[nodiscard]] constexpr int child_at_level(int level) const noexcept {
        return static_cast<int>((path() >> (depth() - level)) & 1u);
    }

    /// Comprueba que todos los campos sean coherentes.
    [[nodiscard]] constexpr bool is_valid() const noexcept {
        const int d = depth();
        return base_triangle() < kTrianglesPerOctant && d <= kMaxDepth &&
               (path() >> d) == 0;  // la ruta sólo usa los `depth` bits bajos
    }

    /// Celda padre en la jerarquía de bisección (misma capa). Lanza
    /// std::logic_error si depth() == 0.
    [[nodiscard]] CellId parent() const;
    /// Hijo `which` (0 o 1). Lanza si se excede kMaxDepth.
    [[nodiscard]] CellId child(int which) const;
    /// Mismo triángulo superficial en otra capa radial.
    [[nodiscard]] CellId with_shell(std::uint32_t shell) const;
    /// ID superficial (capa 0) — útil como clave de la columna radial.
    [[nodiscard]] CellId surface() const { return with_shell(0); }

    /// Representación legible, p.ej. "O3.T5.D4:0110.S2".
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
