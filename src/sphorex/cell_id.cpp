#include "sphorex/cell_id.hpp"

#include <stdexcept>

namespace sphorex {

CellId CellId::make(int base, int depth, std::uint64_t path, std::uint32_t shell) {
    if (depth < 0 || depth > kMaxDepth) {
        throw std::invalid_argument("CellId: depth out of range [0, 40]");
    }
    if (base < 0 || base >= quad_bases(depth)) {
        throw std::invalid_argument("CellId: base out of range (24 at even depths, 48 at odd ones)");
    }
    if ((path >> quad_bits(depth)) != 0) {
        throw std::invalid_argument("CellId: path uses more bits than the depth");
    }
    if (shell >= kMaxShells) {
        throw std::invalid_argument("CellId: shell out of range [0, 4095]");
    }
    return CellId((static_cast<std::uint64_t>(base) << kBaseShift) |
                  (static_cast<std::uint64_t>(depth) << kDepthShift) |
                  (static_cast<std::uint64_t>(shell) << kShellShift) | (path << kPathShift));
}

CellId CellId::parent() const {
    if (!is_valid() || depth() < 2) {
        throw std::logic_error("CellId::parent: cell has no parent");
    }
    return make(base(), depth() - 2, path() >> 2, shell());
}

CellId CellId::child(int which) const {
    if (which < 0 || which > 3) {
        throw std::invalid_argument("CellId::child: child must be 0 to 3");
    }
    if (!is_valid() || depth() > kMaxDepth - 2) {
        throw std::logic_error("CellId::child: maximum depth reached");
    }
    return make(base(), depth() + 2, (path() << 2) | static_cast<std::uint64_t>(which), shell());
}

CellId CellId::with_shell(std::uint32_t new_shell) const {
    if (!is_valid()) {
        throw std::logic_error("CellId::with_shell: invalid ID");
    }
    return make(base(), depth(), path(), new_shell);
}

std::string CellId::to_string() const {
    if (!is_valid()) {
        return "CellId(invalid)";
    }
    std::string s = "B" + std::to_string(base()) + ".D" + std::to_string(depth());
    if (quad_bits(depth()) > 0) {
        s += ':';
        for (int shift = quad_bits(depth()) - 2; shift >= 0; shift -= 2) {
            s += static_cast<char>('0' + ((path() >> shift) & 3u));
        }
    }
    s += ".S" + std::to_string(shell());
    return s;
}

}  // namespace sphorex
