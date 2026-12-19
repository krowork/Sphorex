// Tests of which meshes of a deep planet's chunks are kept on the GPU (no
// window or GPU required: the uploads and releases are written down).
#include "mesh_residency.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

ChunkKey key(std::uint64_t n) { return ChunkKey{n, 0, 0, 40, 0}; }

std::vector<ChunkKey> keys(std::initializer_list<std::uint64_t> ns) {
    std::vector<ChunkKey> out;
    for (const std::uint64_t n : ns) out.push_back(key(n));
    return out;
}

/// A GPU that writes down what is sent and dropped, and a store that has
/// meshes of given sizes.
struct Fake {
    std::map<ChunkKey, std::size_t> sizes;  ///< the meshes made, by their bytes on the GPU
    std::vector<ChunkKey> sent;
    std::vector<ChunkKey> dropped;
    std::shared_ptr<const ChunkMesh> mesh = std::make_shared<const ChunkMesh>();

    MeshResidency residency(std::size_t per_frame, std::size_t kept, std::size_t entry = 0, std::size_t slack = 0) {
        return MeshResidency(
            {.uploads_per_frame = per_frame, .kept_bytes = kept, .entry_bytes = entry, .slack_bytes = slack},
            [this](const ChunkKey& k, const ChunkMesh&) {
                sent.push_back(k);
                return sizes.at(k);
            },
            [this](const ChunkKey& k) { dropped.push_back(k); });
    }
    MeshResidency::Find find() {
        return [this](std::span<const ChunkKey> keys) {
            std::vector<std::shared_ptr<const ChunkMesh>> out;
            for (const ChunkKey& k : keys) out.push_back(sizes.contains(k) ? mesh : nullptr);
            return out;
        };
    }
    void make(std::initializer_list<std::uint64_t> ns, std::size_t bytes) {
        for (const std::uint64_t n : ns) sizes[key(n)] = bytes;
    }
};

}  // namespace

TEST_CASE(mesh_residency_sends_the_nearest_first_up_to_a_limit) {
    Fake gpu;
    gpu.make({1, 2, 3, 4, 5, 6}, 100);
    MeshResidency r = gpu.residency(3, 1 << 20);
    // Picked 1..4 (5 not made yet), the backdrop 6.
    r.sync({}, keys({1, 2, 3, 4, 7}), keys({6}), {}, gpu.find());
    CHECK(gpu.sent == keys({1, 2, 3}));
    CHECK(r.waiting() == 1);  // 4; not the backdrop's
    CHECK(r.meshes() == 3 && r.bytes() == 300);
    CHECK(r.holds(key(1)) && !r.holds(key(4)));
    r.sync({}, keys({1, 2, 3, 4, 7}), keys({6}), {}, gpu.find());
    CHECK(gpu.sent == keys({1, 2, 3, 4, 6}));
    CHECK(r.waiting() == 0 && r.meshes() == 5);
}

TEST_CASE(mesh_residency_sends_the_meshes_made_again_first) {
    Fake gpu;
    gpu.make({1, 2, 3}, 100);
    MeshResidency r = gpu.residency(2, 1 << 20);
    r.sync({}, keys({1, 2}), {}, {}, gpu.find());
    gpu.sent.clear();
    // 2 made again (bigger) and 3 new: 2 again before 3, the rest waits.
    gpu.sizes[key(2)] = 150;
    r.sync(keys({2, 3}), keys({1, 3}), {}, {}, gpu.find());
    CHECK(gpu.sent == keys({2, 3}));
    CHECK(r.bytes() == 350);
    // A mesh made again that the GPU lacks is sent as it is picked, not before.
    gpu.make({4}, 10);
    gpu.sent.clear();
    r.sync(keys({4}), keys({1, 2, 3}), {}, {}, gpu.find());
    CHECK(gpu.sent.empty() && !r.holds(key(4)));
}

TEST_CASE(mesh_residency_drops_the_least_recently_used_past_its_bytes) {
    Fake gpu;
    gpu.make({1, 2, 3, 4}, 100);
    MeshResidency r = gpu.residency(10, 250);
    r.sync({}, keys({1}), {}, {}, gpu.find());
    r.sync({}, keys({2}), {}, {}, gpu.find());
    r.sync({}, keys({3}), {}, {}, gpu.find());
    // 1, then 2 (the oldest) go, to keep 250 bytes past 3.
    CHECK(gpu.dropped == keys({1}));
    CHECK(r.bytes() == 200);
    // What is drawn stays, even if not picked.
    r.sync({}, keys({4}), {}, keys({2}), gpu.find());
    CHECK(gpu.dropped == keys({1, 3}));
    CHECK(r.holds(key(2)) && r.holds(key(4)) && r.meshes() == 2);
    // All in use: kept whatever their bytes.
    gpu.make({5, 6}, 1000);
    r.sync({}, keys({2, 4, 5, 6}), {}, {}, gpu.find());
    CHECK(r.meshes() == 4 && gpu.dropped.size() == 2);
}

TEST_CASE(mesh_residency_drops_past_its_slack_down_to_its_bytes) {
    Fake gpu;
    gpu.make({1, 2, 3, 4, 5}, 100);
    MeshResidency r = gpu.residency(10, 250, 0, 200);
    // Up to 450 bytes, none dropped...
    for (std::uint64_t n = 1; n <= 4; ++n) r.sync({}, keys({n}), {}, {}, gpu.find());
    CHECK(gpu.dropped.empty() && r.bytes() == 400);
    // ...then past them the oldest, down to 250.
    r.sync({}, keys({5}), {}, {}, gpu.find());
    CHECK(gpu.dropped == keys({1, 2, 3}));
    CHECK(r.bytes() == 200);
}

TEST_CASE(mesh_residency_drops_empty_meshes_too) {
    Fake gpu;
    for (std::uint64_t n = 1; n <= 50; ++n) gpu.sizes[key(n)] = 0;  // no faces
    MeshResidency r = gpu.residency(100, 1000, 100);
    for (std::uint64_t n = 1; n <= 50; ++n) r.sync({}, keys({n}), {}, {}, gpu.find());
    // At 100 bytes each, 10 fit; the oldest go.
    CHECK(r.meshes() == 10 && r.bytes() == 0);
    CHECK(gpu.dropped.size() == 40 && gpu.dropped.front() == key(1));
    CHECK(r.holds(key(50)) && !r.holds(key(40)));
}

TEST_CASE(mesh_residency_keeps_when_a_mesh_sent_again_was_last_used) {
    Fake gpu;
    gpu.make({1, 2, 3}, 100);
    MeshResidency r = gpu.residency(10, 250);
    r.sync({}, keys({1}), {}, {}, gpu.find());
    r.sync({}, keys({2}), {}, {}, gpu.find());
    // 2 made again while 3 is picked: 2 was used after 1, so 1 goes.
    r.sync(keys({2}), keys({3}), {}, {}, gpu.find());
    CHECK(gpu.dropped == keys({1}));
    CHECK(r.holds(key(2)) && r.holds(key(3)));
}

TEST_CASE(mesh_residency_clear_drops_every_mesh) {
    Fake gpu;
    gpu.make({1, 2, 3}, 100);
    MeshResidency r = gpu.residency(3, 1 << 20);
    r.sync({}, keys({1, 2, 3}), {}, {}, gpu.find());
    CHECK(r.meshes() == 3);
    r.clear();
    CHECK(r.meshes() == 0 && r.bytes() == 0 && r.waiting() == 0);
    std::vector<ChunkKey> dropped = gpu.dropped;
    std::ranges::sort(dropped);
    CHECK(dropped == keys({1, 2, 3}));
    CHECK(!r.holds(key(1)));
    // Another world's meshes of the same keys are sent again.
    r.sync({}, keys({1}), {}, {}, gpu.find());
    CHECK(r.holds(key(1)) && gpu.sent.size() == 4);
}
