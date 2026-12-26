// Sphorex Viewer — a hash map of chunk keys in one flat array (open
// addressing, linear probing, deletion by backward shift): no allocation per
// entry, and a lookup is a probe or two in memory that is already near. The
// frames look thousands of chunks up in a few such maps each.
// References and iterators into it are good only until the next insertion or
// erasure; no erasure while iterating.
#pragma once

#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <type_traits>
#include <utility>
#include <vector>

namespace sphorex::viewer {

template <class V>
class FlatKeyMap {
public:
    using value_type = std::pair<ChunkKey, V>;

    template <bool Const>
    class Iter {
    public:
        using Map = std::conditional_t<Const, const FlatKeyMap, FlatKeyMap>;
        using Ref = std::conditional_t<Const, const value_type&, value_type&>;
        using Ptr = std::conditional_t<Const, const value_type*, value_type*>;
        Iter(Map* map, std::size_t i) : map_(map), i_(i) { skip(); }
        Ref operator*() const { return map_->slots_[i_]; }
        Ptr operator->() const { return &map_->slots_[i_]; }
        Iter& operator++() {
            ++i_;
            skip();
            return *this;
        }
        bool operator==(const Iter& o) const { return i_ == o.i_; }
        [[nodiscard]] std::size_t index() const { return i_; }

    private:
        void skip() {
            while (i_ < map_->used_.size() && !map_->used_[i_]) ++i_;
        }
        Map* map_;
        std::size_t i_;
    };
    using iterator = Iter<false>;
    using const_iterator = Iter<true>;

    FlatKeyMap() { rehash(16); }

    iterator begin() { return {this, 0}; }
    iterator end() { return {this, used_.size()}; }
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, used_.size()}; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    void clear() {
        std::ranges::fill(used_, std::uint8_t{0});
        for (value_type& slot : slots_) slot.second = V{};
        size_ = 0;
    }
    void reserve(std::size_t n) {
        std::size_t cap = used_.size();
        while (n * 4 > cap * 3) cap *= 2;
        if (cap != used_.size()) rehash(cap);
    }

    iterator find(const ChunkKey& key) { return {this, slot_of(key)}; }
    const_iterator find(const ChunkKey& key) const { return {this, slot_of(key)}; }
    [[nodiscard]] bool contains(const ChunkKey& key) const { return slot_of(key) != used_.size(); }

    std::pair<iterator, bool> try_emplace(const ChunkKey& key, V value = V{}) {
        if ((size_ + 1) * 4 > used_.size() * 3) rehash(used_.size() * 2);
        std::size_t i = home(key);
        while (used_[i]) {
            if (slots_[i].first == key) return {iterator(this, i), false};
            i = (i + 1) & mask_;
        }
        used_[i] = 1;
        slots_[i] = {key, std::move(value)};
        ++size_;
        return {iterator(this, i), true};
    }
    std::pair<iterator, bool> emplace(const ChunkKey& key, V value) { return try_emplace(key, std::move(value)); }
    std::pair<iterator, bool> insert(const ChunkKey& key) { return try_emplace(key); }
    V& operator[](const ChunkKey& key) { return try_emplace(key).first->second; }

    void erase(iterator it) { erase_slot(it.index()); }
    std::size_t erase(const ChunkKey& key) {
        const std::size_t i = slot_of(key);
        if (i == used_.size()) return 0;
        erase_slot(i);
        return 1;
    }

private:
    static std::uint64_t hash(const ChunkKey& k) noexcept {
        std::uint64_t h = k.path ^ (std::uint64_t{k.group} << 32 | std::uint64_t{k.base} << 16 |
                                    std::uint64_t{k.depth} << 8 | k.level) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 31;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
        h *= 0x94D049BB133111EBull;
        return h ^ (h >> 32);
    }
    [[nodiscard]] std::size_t home(const ChunkKey& k) const noexcept { return hash(k) & mask_; }
    [[nodiscard]] std::size_t slot_of(const ChunkKey& key) const {
        std::size_t i = home(key);
        while (used_[i]) {
            if (slots_[i].first == key) return i;
            i = (i + 1) & mask_;
        }
        return used_.size();
    }
    void erase_slot(std::size_t i) {
        used_[i] = 0;
        --size_;
        slots_[i].second = V{};  // what it holds goes now, not when the slot is next taken
        // Backward shift: pull later entries of the run into the hole.
        std::size_t j = i;
        for (;;) {
            j = (j + 1) & mask_;
            if (!used_[j]) return;
            const std::size_t h = home(slots_[j].first);
            // Can the entry at j move to the hole at i (is i between h and j, cyclically)?
            if (((j - h) & mask_) >= ((j - i) & mask_)) {
                slots_[i] = std::move(slots_[j]);
                slots_[j].second = V{};
                used_[i] = 1;
                used_[j] = 0;
                i = j;
            }
        }
    }
    void rehash(std::size_t cap) {
        std::vector<value_type> old_slots = std::move(slots_);
        std::vector<std::uint8_t> old_used = std::move(used_);
        slots_.assign(cap, value_type{});
        used_.assign(cap, 0);
        mask_ = cap - 1;
        size_ = 0;
        for (std::size_t i = 0; i < old_used.size(); ++i) {
            if (old_used[i]) try_emplace(old_slots[i].first, std::move(old_slots[i].second));
        }
    }

    std::vector<value_type> slots_;
    std::vector<std::uint8_t> used_;
    std::size_t mask_ = 0;
    std::size_t size_ = 0;
};

}  // namespace sphorex::viewer
