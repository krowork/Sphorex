#include "scene/mesh_residency.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace sphorex::viewer {

MeshResidency::MeshResidency(const Limits& limits, Upload upload, Release release)
    : limits_(limits), upload_(std::move(upload)), release_(std::move(release)) {}

void MeshResidency::send(const ChunkKey& key, const ChunkMesh& mesh) {
    const std::size_t bytes = upload_(key, mesh);
    made_.erase(key);
    Entry& entry = entries_[key];
    bytes_ = bytes_ - entry.bytes + bytes;
    entry.bytes = bytes;  // and its last use, if sent again
    ++sent_;
}

void MeshResidency::sync(std::span<const ChunkKey> changed, std::span<const ChunkKey> picked,
                         std::span<const ChunkKey> backdrop, std::span<const ChunkKey> drawn, const Find& find) {
    // `changed` tells of each mesh once: those not on the GPU are found
    // below, by what is picked, whenever they are.
    for (const ChunkKey& key : changed) {
        if (entries_.contains(key)) {
            changed_.insert(key);
        } else {
            made_.insert(key);
        }
    }
    // The meshes that may be sent, looked for at once: those made again,
    // and those picked or of the backdrop that the GPU lacks and are made.
    std::vector<ChunkKey> wanted(changed_.begin(), changed_.end());
    for (const auto keys : {picked, backdrop}) {
        for (const ChunkKey& key : keys) {
            if (!entries_.contains(key) && (find_all_ || made_.contains(key))) wanted.push_back(key);
        }
    }
    find_all_ = false;
    lost_.clear();
    FlatKeyMap<std::shared_ptr<const ChunkMesh>> made;
    made.reserve(wanted.size());
    if (!wanted.empty()) {
        const std::vector<std::shared_ptr<const ChunkMesh>> meshes = find(wanted);
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            if (meshes[i]) {
                made.emplace(wanted[i], meshes[i]);
                if (!entries_.contains(wanted[i])) made_.insert(wanted[i]);
            } else {
                // Dropped from the store meanwhile: told of again when made again.
                if (made_.contains(wanted[i]) || entries_.contains(wanted[i])) lost_.push_back(wanted[i]);
                made_.erase(wanted[i]);
            }
        }
    }
    const auto mesh_of = [&](const ChunkKey& key) -> const ChunkMesh* {
        const auto it = made.find(key);
        return it == made.end() ? nullptr : it->second.get();
    };
    sent_ = 0;
    // Those made again first...
    for (auto it = changed_.begin(); it != changed_.end() && sent_ < limits_.uploads_per_frame;) {
        if (const ChunkMesh* mesh = mesh_of(*it); mesh && entries_.contains(*it)) send(*it, *mesh);
        it = changed_.erase(it);
    }
    // ...then those picked that are not on the GPU, the nearest first, then
    // the backdrop (what stands in when turning).
    ++frame_;
    waiting_ = 0;
    const auto send_all = [&](std::span<const ChunkKey> keys, bool count) {
        for (const ChunkKey& key : keys) {
            if (const auto it = entries_.find(key); it != entries_.end()) {
                it->second.used = frame_;
                continue;
            }
            const ChunkMesh* mesh = mesh_of(key);
            if (!mesh) continue;
            if (sent_ < limits_.uploads_per_frame) {
                send(key, *mesh);
                entries_[key].used = frame_;
            } else if (count) {
                ++waiting_;
            }
        }
    };
    send_all(picked, true);
    send_all(backdrop, false);
    for (const ChunkKey& key : drawn) {
        if (const auto it = entries_.find(key); it != entries_.end()) it->second.used = frame_;
    }
    drop_unused();
    if (made_.size() >= check_made_at_) {
        std::vector<ChunkKey> all;
        all.reserve(made_.size());
        for (const auto& [key, unused] : made_) all.push_back(key);
        const std::vector<std::shared_ptr<const ChunkMesh>> meshes = find(all);
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (!meshes[i]) made_.erase(all[i]);
        }
        check_made_at_ = std::max(kCheckMade, 2 * made_.size());
    }
}

void MeshResidency::clear() {
    for (const auto& [key, entry] : entries_) release_(key);
    entries_.clear();
    changed_.clear();
    made_.clear();
    lost_.clear();
    find_all_ = true;
    check_made_at_ = kCheckMade;
    bytes_ = 0;
    waiting_ = 0;
}

void MeshResidency::drop_unused() {
    if (cost() <= limits_.kept_bytes + limits_.slack_bytes) return;
    std::vector<std::pair<std::uint64_t, ChunkKey>> old;
    for (const auto& [key, entry] : entries_) {
        if (entry.used != frame_) old.emplace_back(entry.used, key);
    }
    std::sort(old.begin(), old.end());
    for (const auto& [used, key] : old) {
        if (cost() <= limits_.kept_bytes) break;
        const auto it = entries_.find(key);
        bytes_ -= it->second.bytes;
        release_(key);
        changed_.erase(key);
        entries_.erase(it);
        made_.insert(key);  // still made, most likely
    }
}

}  // namespace sphorex::viewer
