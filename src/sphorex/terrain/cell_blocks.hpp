// Values and marks by cell, in dense blocks: what is asked of cells is asked
// of those around them too, and those are most often in the same block, where
// each is found by a few bits of its path and its shell. Only from one block to
// another is anything looked up.
#pragma once

#include "sphorex/deep_ball.hpp"
#include "sphorex/quad_grid.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace sphorex::terrain::fall {

/// A value for each of some cells. For one thread, even only to be read: it
/// keeps the block it was last asked for.
template <typename T>
class CellMap {
    static_assert(std::is_trivially_copyable_v<T>);

public:
    CellMap() = default;
    CellMap(CellMap&& other) noexcept { swap(other); }
    CellMap& operator=(CellMap&& other) noexcept {
        CellMap taken(std::move(other));
        swap(taken);
        return *this;
    }

    /// Its value, or null.
    [[nodiscard]] const T* find(const DeepCellId& cell) const noexcept {
        const Block* block = held(cell);
        if (block == nullptr) return nullptr;
        const std::size_t at = place_in(cell);
        return block->has(at) ? &block->values[at] : nullptr;
    }
    [[nodiscard]] bool contains(const DeepCellId& cell) const noexcept { return find(cell) != nullptr; }
    /// Gives it a value if it has none. Returns the one it has, and whether it is this.
    std::pair<T*, bool> try_emplace(const DeepCellId& cell, const T& value) {
        Block& block = made(cell);
        const std::size_t at = place_in(cell);
        const bool first = !block.has(at);
        if (first) {
            block.used[at / 64] |= std::uint64_t{1} << (at % 64);
            block.values[at] = value;
            ++size_;
        }
        return {&block.values[at], first};
    }
    void set(const DeepCellId& cell, const T& value) { *try_emplace(cell, value).first = value; }
    void erase(const DeepCellId& cell) noexcept {
        Block* block = held(cell);
        const std::size_t at = place_in(cell);
        if (block == nullptr || !block->has(at)) return;
        block->used[at / 64] &= ~(std::uint64_t{1} << (at % 64));
        --size_;
    }
    /// Lets go of the memory too.
    void clear() noexcept {
        CellMap none;
        swap(none);
    }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    /// Each with its value: block by block, in the order those were begun.
    template <typename Take>
    void each(const Take& take) const {
        for (const std::unique_ptr<Block>& block : blocks_) {
            for (std::size_t word = 0; word < kWords; ++word) {
                for (std::uint64_t left = block->used[word]; left != 0; left &= left - 1) {
                    const std::size_t at = 64 * word + static_cast<std::size_t>(std::countr_zero(left));
                    DeepCellId cell = block->key;
                    cell.path = cell.path << kPathBits | (at & kPathMask);
                    cell.shell = cell.shell << kShellBits | static_cast<std::uint32_t>(at >> kPathBits);
                    take(cell, block->values[at]);
                }
            }
        }
    }

private:
    static constexpr int kPathBits = 6;   ///< 8 × 8 columns
    static constexpr int kShellBits = 3;  ///< of 8 cells
    static constexpr std::size_t kPathMask = (std::size_t{1} << kPathBits) - 1;
    static constexpr std::size_t kCells = std::size_t{1} << (kPathBits + kShellBits);
    static constexpr std::size_t kWords = kCells / 64;
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    struct Block {
        DeepCellId key;  ///< of its cells, but for the bits that tell them apart
        std::array<std::uint64_t, kWords> used;
        std::array<T, kCells> values;  ///< only of those used
        [[nodiscard]] bool has(std::size_t at) const noexcept { return (used[at / 64] >> (at % 64) & 1u) != 0; }
    };

    [[nodiscard]] static DeepCellId key_of(DeepCellId cell) noexcept {
        cell.path >>= kPathBits;
        cell.shell >>= kShellBits;
        return cell;
    }
    [[nodiscard]] static std::size_t place_in(const DeepCellId& cell) noexcept {
        return (cell.path & kPathMask) | std::size_t{cell.shell & ((1u << kShellBits) - 1)} << kPathBits;
    }
    /// Where in table_ a block is, or would go.
    [[nodiscard]] std::size_t slot_of(const DeepCellId& key) const noexcept {
        std::uint64_t h = std::hash<DeepCellId>{}(key) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 32;
        std::size_t at = h & (table_.size() - 1);
        while (table_[at] != kNone && blocks_[table_[at]]->key != key) at = (at + 1) & (table_.size() - 1);
        return at;
    }
    [[nodiscard]] Block* held(const DeepCellId& cell) const noexcept {
        const DeepCellId key = key_of(cell);
        if (last_ != nullptr && last_->key == key) return last_;
        if (blocks_.empty()) return nullptr;
        const std::uint32_t found = table_[slot_of(key)];
        if (found == kNone) return nullptr;
        return last_ = blocks_[found].get();
    }
    Block& made(const DeepCellId& cell) {
        if (Block* block = held(cell)) return *block;
        if (2 * (blocks_.size() + 1) > table_.size()) {
            table_.assign(std::max<std::size_t>(16, 2 * table_.size()), kNone);
            for (std::uint32_t i = 0; i < blocks_.size(); ++i) table_[slot_of(blocks_[i]->key)] = i;
        }
        auto block = std::make_unique_for_overwrite<Block>();
        block->key = key_of(cell);
        block->used.fill(0);
        const std::size_t slot = slot_of(block->key);
        blocks_.push_back(std::move(block));
        table_[slot] = static_cast<std::uint32_t>(blocks_.size() - 1);
        return *(last_ = blocks_.back().get());
    }
    void swap(CellMap& other) noexcept {
        blocks_.swap(other.blocks_);
        table_.swap(other.table_);
        std::swap(size_, other.size_);
        std::swap(last_, other.last_);
    }

    std::vector<std::unique_ptr<Block>> blocks_;
    std::vector<std::uint32_t> table_;  ///< a power of two of them: places in blocks_
    std::size_t size_ = 0;
    mutable Block* last_ = nullptr;
};

/// Some cells.
class CellSet {
public:
    CellSet() = default;
    template <typename It>
    CellSet(It first, It last) {
        insert(first, last);
    }
    /// True if it was not there.
    bool insert(const DeepCellId& cell) { return cells_.try_emplace(cell, {}).second; }
    template <typename It>
    void insert(It first, It last) {
        for (; first != last; ++first) insert(*first);
    }
    /// Those of another too.
    void insert_all(const CellSet& other) {
        other.each([&](const DeepCellId& cell) { insert(cell); });
    }
    [[nodiscard]] bool contains(const DeepCellId& cell) const noexcept { return cells_.contains(cell); }
    void clear() noexcept { cells_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return cells_.size(); }
    [[nodiscard]] bool empty() const noexcept { return cells_.empty(); }
    template <typename Take>
    void each(const Take& take) const {
        cells_.each([&](const DeepCellId& cell, const Nothing&) { take(cell); });
    }
    [[nodiscard]] std::vector<DeepCellId> all() const {
        std::vector<DeepCellId> out;
        out.reserve(size());
        each([&](const DeepCellId& cell) { out.push_back(cell); });
        return out;
    }

private:
    struct Nothing {};
    CellMap<Nothing> cells_;
};

/// Up to six of something, one for each side of a cell.
template <typename T>
struct BySide {
    std::array<T, 6> at;
    std::size_t count = 0;
    void push_back(const T& one) { at[count++] = one; }
    [[nodiscard]] const T* begin() const noexcept { return at.data(); }
    [[nodiscard]] const T* end() const noexcept { return at.data() + count; }
};

/// The cells that share a side with one, as neighbour_cells() has them and in
/// its order: across its four edges, then over and under it, if its band goes on.
/// But for the edges of a base quad, they are found by the bits of its path
/// alone: those of x are the even ones, those of y the odd ones.
[[nodiscard]] inline BySide<DeepCellId> cells_beside(const DeepBall& ball, const DeepCellId& cell) {
    const std::uint64_t all = (std::uint64_t{1} << quad_bits(cell.depth)) - 1;
    const std::uint64_t xs = 0x5555555555555555ull & all, ys = 0xAAAAAAAAAAAAAAAAull & all;
    const std::uint64_t x = cell.path & xs, y = cell.path & ys;
    BySide<DeepCellId> out;
    const auto go = [&](int edge, bool within, std::uint64_t path) {
        DeepCellId next = cell;
        if (within) {
            next.path = path;
        } else {
            const QuadPath there = quad_across({cell.base, cell.path}, cell.depth, edge).quad;
            next.base = there.base;
            next.path = there.path;
        }
        out.push_back(next);
    };
    go(0, y != 0, x | ((y - 1) & ys));
    go(1, x != xs, (((x | ~xs) + 1) & xs) | y);
    go(2, y != ys, x | (((y | ~ys) + 1) & ys));
    go(3, x != 0, ((x - 1) & xs) | y);
    const auto [first, end] = ball.band(cell.depth);
    DeepCellId next = cell;
    if (cell.shell + 1 < end) {
        next.shell = cell.shell + 1;
        out.push_back(next);
    }
    if (cell.shell > first) {
        next.shell = cell.shell - 1;
        out.push_back(next);
    }
    return out;
}

/// A cell and the eight of its level that share a corner with it, by the same
/// bits. None on the edges of a base quad.
[[nodiscard]] inline std::optional<std::array<DeepCellId, 9>> cells_around_within(const DeepCellId& cell) {
    const std::uint64_t all = (std::uint64_t{1} << quad_bits(cell.depth)) - 1;
    const std::uint64_t xs = 0x5555555555555555ull & all, ys = 0xAAAAAAAAAAAAAAAAull & all;
    const std::uint64_t x = cell.path & xs, y = cell.path & ys;
    if (x == 0 || x == xs || y == 0 || y == ys) return std::nullopt;
    std::array<DeepCellId, 9> out;
    std::size_t n = 0;
    for (const std::uint64_t across : {x, (x - 1) & xs, ((x | ~xs) + 1) & xs}) {
        for (const std::uint64_t along : {y, (y - 1) & ys, ((y | ~ys) + 1) & ys}) {
            out[n] = cell;
            out[n++].path = across | along;
        }
    }
    return out;
}

}  // namespace sphorex::terrain::fall
