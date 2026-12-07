#include "sphorex/cell_id.hpp"

#include <stdexcept>

namespace sphorex {

CellId CellId::make(int octant, int base_triangle, int depth, std::uint64_t path,
                    std::uint32_t shell) {
    if (octant < 0 || octant >= kNumOctants) {
        throw std::invalid_argument("CellId: octante fuera de rango [0, 7]");
    }
    if (base_triangle < 0 || base_triangle >= kTrianglesPerOctant) {
        throw std::invalid_argument("CellId: triángulo base fuera de rango [0, 5]");
    }
    if (depth < 0 || depth > kMaxDepth) {
        throw std::invalid_argument("CellId: profundidad fuera de rango [0, 40]");
    }
    if ((path >> depth) != 0) {
        throw std::invalid_argument("CellId: la ruta usa más bits que la profundidad");
    }
    if (shell >= kMaxShells) {
        throw std::invalid_argument("CellId: capa fuera de rango [0, 4095]");
    }
    const std::uint64_t raw = (static_cast<std::uint64_t>(octant) << kOctantShift) |
                              (static_cast<std::uint64_t>(base_triangle) << kBaseShift) |
                              (static_cast<std::uint64_t>(depth) << kDepthShift) |
                              (static_cast<std::uint64_t>(shell) << kShellShift) |
                              (path << kPathShift);
    return CellId(raw);
}

CellId CellId::from_base_index(int base_index, int depth, std::uint64_t path, std::uint32_t shell) {
    if (base_index < 0 || base_index >= kNumBaseTriangles) {
        throw std::invalid_argument("CellId: índice base fuera de rango [0, 47]");
    }
    return make(base_index / kTrianglesPerOctant, base_index % kTrianglesPerOctant, depth, path,
                shell);
}

CellId CellId::parent() const {
    if (!is_valid() || depth() == 0) {
        throw std::logic_error("CellId::parent: la celda no tiene padre");
    }
    return make(octant(), base_triangle(), depth() - 1, path() >> 1, shell());
}

CellId CellId::child(int which) const {
    if (which != 0 && which != 1) {
        throw std::invalid_argument("CellId::child: el hijo debe ser 0 o 1");
    }
    if (!is_valid() || depth() >= kMaxDepth) {
        throw std::logic_error("CellId::child: profundidad máxima alcanzada");
    }
    return make(octant(), base_triangle(), depth() + 1,
                (path() << 1) | static_cast<std::uint64_t>(which), shell());
}

CellId CellId::with_shell(std::uint32_t new_shell) const {
    if (!is_valid()) {
        throw std::logic_error("CellId::with_shell: ID inválido");
    }
    return make(octant(), base_triangle(), depth(), path(), new_shell);
}

std::string CellId::to_string() const {
    if (!is_valid()) {
        return "CellId(invalid)";
    }
    std::string s = "O" + std::to_string(octant()) + ".T" + std::to_string(base_triangle()) +
                    ".D" + std::to_string(depth());
    if (depth() > 0) {
        s += ':';
        for (int level = 1; level <= depth(); ++level) {
            s += child_at_level(level) ? '1' : '0';
        }
    }
    s += ".S" + std::to_string(shell());
    return s;
}

}  // namespace sphorex
