// The meshes of the clouds on the GPU: see deep_sky_meshes.hpp.
#include "render/deep_sky_meshes.hpp"

#include <raylib.h>

#include <algorithm>
#include <utility>

namespace sphorex::viewer {

namespace {

/// Meshes sent to the GPU each frame at most.
constexpr std::size_t kUploadsPerFrame = 48;

}  // namespace

SkyMeshes::~SkyMeshes() {
    for (const auto& [key, sent] : meshes_) drop_mesh(sent.gpu);
}

void SkyMeshes::set(std::vector<Mesh> meshes) {
    next_ = std::move(meshes);
    pending_ = true;
    const double now = GetTime();
    if (came_ >= 0.0) interval_ = now - came_;
    came_ = now;
}

std::size_t SkyMeshes::waiting() const noexcept {
    if (!pending_) return 0;
    std::size_t n = 0;
    for (const Mesh& mesh : next_) n += meshes_.contains(mesh.get()) ? 0u : 1u;
    return n;
}

double SkyMeshes::fade() const {
    if (fade_seconds_ <= 0.0) return 1.0;
    return std::clamp((GetTime() - fade_from_) / fade_seconds_, 0.0, 1.0);
}

void SkyMeshes::drop_unused() {
    std::unordered_set<const ChunkMesh*> kept;
    for (const Mesh& mesh : drawn_) kept.insert(mesh.get());
    for (const Mesh& mesh : going_) kept.insert(mesh.get());
    for (auto it = meshes_.begin(); it != meshes_.end();) {
        if (kept.contains(it->first)) {
            ++it;
        } else {
            drop_mesh(it->second.gpu);
            it = meshes_.erase(it);
        }
    }
}

void SkyMeshes::sync() {
    if (fading() && fade() >= 1.0) {
        going_.clear();
        coming_.clear();
        drop_unused();
    }
    if (!pending_) return;
    std::size_t sent = 0;
    for (const Mesh& mesh : next_) {
        if (meshes_.contains(mesh.get())) continue;
        if (sent == kUploadsPerFrame) return;  // the rest in the next frames
        meshes_.emplace(mesh.get(), Sent{mesh, send_mesh(*mesh)});
        ++sent;
    }
    // All are there, and the last sky has faded in: this one is drawn from
    // now on, fading in (but the first, at once).
    if (fading()) return;
    const bool first = number_ == 0;
    std::unordered_set<const ChunkMesh*> next;
    for (const Mesh& mesh : next_) next.insert(mesh.get());
    std::unordered_set<const ChunkMesh*> last;
    for (const Mesh& mesh : drawn_) {
        last.insert(mesh.get());
        if (!first && !next.contains(mesh.get())) going_.push_back(mesh);
    }
    if (!first) {
        for (const Mesh& mesh : next_) {
            if (!last.contains(mesh.get())) coming_.insert(mesh.get());
        }
    }
    fade_from_ = GetTime();
    fade_seconds_ = std::clamp(interval_, kFadeLeast, kFadeMost);
    drawn_ = std::move(next_);
    next_.clear();
    pending_ = false;
    ++number_;
    drop_unused();
}

}  // namespace sphorex::viewer
