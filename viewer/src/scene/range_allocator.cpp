#include "scene/range_allocator.hpp"

#include <iterator>
#include <stdexcept>

namespace sphorex::viewer {

RangeAllocator::RangeAllocator(std::size_t capacity) { grow(capacity); }

std::optional<std::size_t> RangeAllocator::allocate(std::size_t size) {
    if (size == 0) throw std::invalid_argument("RangeAllocator::allocate: no units");
    const auto fit = by_size_.lower_bound({size, 0});
    if (fit == by_size_.end()) return std::nullopt;
    const auto [found, first] = *fit;
    erase(by_first_.find(first));
    if (found > size) insert(first + size, found - size);
    return first;
}

void RangeAllocator::free(std::size_t first, std::size_t size) {
    if (size == 0) return;
    if (first + size > capacity_) throw std::invalid_argument("RangeAllocator::free: past the end");
    // Joined with the free ranges just before and after it.
    auto next = by_first_.lower_bound(first);
    if (next != by_first_.end()) {
        if (next->first < first + size) throw std::invalid_argument("RangeAllocator::free: not taken");
        if (next->first == first + size) {
            size += next->second;
            const auto after = std::next(next);
            erase(next);
            next = after;
        }
    }
    if (next != by_first_.begin()) {
        const auto before = std::prev(next);
        if (before->first + before->second > first) throw std::invalid_argument("RangeAllocator::free: not taken");
        if (before->first + before->second == first) {
            first = before->first;
            size += before->second;
            erase(before);
        }
    }
    insert(first, size);
}

void RangeAllocator::grow(std::size_t capacity) {
    if (capacity <= capacity_) return;
    const std::size_t old = capacity_;
    capacity_ = capacity;
    free(old, capacity - old);
}

std::size_t RangeAllocator::largest_free() const noexcept {
    return by_size_.empty() ? 0 : by_size_.rbegin()->first;
}

void RangeAllocator::insert(std::size_t first, std::size_t size) {
    by_first_.emplace(first, size);
    by_size_.emplace(size, first);
    free_ += size;
}

void RangeAllocator::erase(std::map<std::size_t, std::size_t>::iterator it) {
    by_size_.erase({it->second, it->first});
    free_ -= it->second;
    by_first_.erase(it);
}

}  // namespace sphorex::viewer
