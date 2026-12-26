// Sphorex Viewer — ranges of a buffer handed out and taken back: the best
// fitting free range for each, free ranges side by side joined again. The
// meshes of the chunks share two large buffers on the GPU this way
// (mesh_arena.hpp). Free of any GPU dependency.
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace sphorex::viewer {

class RangeAllocator {
public:
    explicit RangeAllocator(std::size_t capacity = 0);

    /// The first of `size` units (more than 0) free until taken back; none
    /// if no free range is as large.
    [[nodiscard]] std::optional<std::size_t> allocate(std::size_t size);
    /// Takes back a range allocate() gave.
    void free(std::size_t first, std::size_t size);
    /// Makes it larger, the new units free.
    void grow(std::size_t capacity);

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::size_t free_units() const noexcept { return free_; }
    /// The largest free range.
    [[nodiscard]] std::size_t largest_free() const noexcept;

private:
    void insert(std::size_t first, std::size_t size);
    void erase(std::map<std::size_t, std::size_t>::iterator it);

    std::size_t capacity_ = 0;
    std::size_t free_ = 0;
    std::map<std::size_t, std::size_t> by_first_;          ///< free ranges: first → size
    std::set<std::pair<std::size_t, std::size_t>> by_size_;  ///< (size, first) of each
};

}  // namespace sphorex::viewer
