// The renderer's refined patches: detail patches near the eye drawn with
// cells finer than the planet's (refine.hpp), built on threads of their own
// and sent to the GPU, each in a buffer of its own, as they are ready.
#include "renderer.hpp"

#include "renderer_internal.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <future>
#include <utility>
#include <vector>

namespace sphorex::viewer::rendering {

namespace {

using FaceVertex = PreparedScene::FaceVertex;
constexpr int kPackedNormal = 0x8D9F;  // GL_INT_2_10_10_10_REV, which rlgl does not name

/// Patches built at once, on as many threads.
constexpr std::size_t kBuiltAtOnce = 8;
/// The vertices of the refined patches kept while not wanted.
constexpr std::size_t kKeptVertices = std::size_t{4} << 20;
/// The most cells of one refined patch: 2^15.
constexpr int kMostPatchDepth = 15;

FacePass::Refined build(const RefineSource& source, std::size_t patch, int extra) {
    const RefinedFaces faces = refine_patch(source, patch, extra);
    FacePass::Refined out;
    out.extra = extra;
    out.first_water = static_cast<int>(faces.first_water);
    out.count = static_cast<int>(faces.vertices());
    out.vertices.reserve(faces.vertices());
    for (std::size_t v = 0; v < faces.vertices(); ++v) {
        const float* p = &faces.positions[3 * v];
        out.vertices.push_back({p[0], p[1], p[2], pack_normal(&faces.normals[3 * v]),
                                static_cast<float>(faces.colors[v]), faces.water_shells[v]});
    }
    const std::span<const float> positions(faces.positions);
    if (faces.first_water > 0) out.opaque = point_patch(positions.first(3 * faces.first_water));
    if (faces.vertices() > faces.first_water) out.water = point_patch(positions.subspan(3 * faces.first_water));
    return out;
}

/// Sends its vertices to the GPU, and lets them go.
void send(FacePass::Refined& refined) {
    if (refined.vertices.empty()) return;
    refined.faces.array = rlLoadVertexArray();
    rlEnableVertexArray(refined.faces.array);
    constexpr int stride = sizeof(FaceVertex);
    refined.faces.buffer =
        rlLoadVertexBuffer(refined.vertices.data(), static_cast<int>(refined.vertices.size()) * stride, false);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, offsetof(FaceVertex, x));
    rlSetVertexAttribute(1, 4, kPackedNormal, true, stride, offsetof(FaceVertex, normal));
    rlSetVertexAttribute(2, 2, RL_FLOAT, false, stride, offsetof(FaceVertex, cell));
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    rlDisableVertexArray();
    refined.vertices = {};
}

}  // namespace

void PatchLevels::find_uneven(std::span<const std::array<std::uint32_t, 3>> neighbors) {
    const std::size_t count = std::max(level.size(), refined.size());
    auto at = [](const std::vector<int>& v, std::size_t p) { return p < v.size() ? v[p] : 0; };
    uneven.assign(count, 0);
    for (std::size_t p = 0; p < count && p < neighbors.size(); ++p) {
        for (const std::uint32_t n : neighbors[p]) {
            uneven[p] |= at(level, n) != at(level, p) || at(refined, n) != at(refined, p);
        }
    }
}

int FacePass::refine_most() const {
    if (!refine_source_) return 0;
    const int depth = refine_source_->planet->grid().depth();
    return std::clamp(kMostPatchDepth + kDetailPatchDepth - depth, 0, kMaxRefineDepths);
}

double FacePass::shell() const {
    if (!refine_source_) return 0.0;
    const RadialLayers& layers = refine_source_->planet->grid().layers();
    return (layers.r_max() - layers.r_min()) / layers.num_shells();
}

std::size_t FacePass::patch_cells() const {
    return refine_source_ ? refine_source_->planet->columns().size() / kDetailPatches : 0;
}

std::vector<int> FacePass::refine(std::span<const int> wanted) {
    ++frame_;
    refining_ = false;
    shown_.assign(wanted.size(), 0);
    if (!refine_source_ || wanted.empty()) return shown_;
    // Those built since, for this scene.
    if (building_.valid() && building_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto built = building_.get();
        if (building_revision_ == revision_) {
            for (auto& [patch, refined] : built) {
                send(refined);
                if (const auto at = refined_.find(patch); at != refined_.end()) at->second.faces.release();
                refined.used = frame_;
                refined_[patch] = std::move(refined);
            }
        }
    }
    // Those wanted at other depths than they were built with, nearest
    // (the most depths) first; and those no more wanted, when too many are kept.
    std::vector<std::pair<int, std::size_t>> missing;
    for (std::size_t p = 0; p < wanted.size(); ++p) {
        if (wanted[p] <= 0) continue;
        const auto at = refined_.find(p);
        if (at != refined_.end()) at->second.used = frame_;
        if (at == refined_.end() || at->second.extra != wanted[p]) missing.emplace_back(wanted[p], p);
    }
    forget_refined();
    refining_ = !missing.empty();
    if (!building_.valid() && !missing.empty()) {
        std::ranges::sort(missing, std::greater<>{});
        missing.resize(std::min(missing.size(), kBuiltAtOnce));
        building_revision_ = revision_;
        building_ = std::async(std::launch::async, [source = refine_source_, missing] {
            std::vector<std::future<Refined>> parts;
            for (const auto& [extra, patch] : missing) {
                parts.push_back(std::async(std::launch::async, [&source, extra, patch] { return build(*source, patch, extra); }));
            }
            std::vector<std::pair<std::size_t, Refined>> out;
            for (std::size_t i = 0; i < parts.size(); ++i) out.emplace_back(missing[i].second, parts[i].get());
            return out;
        });
    }
    // Each wanted one as it was built, even at other depths: better than none.
    for (std::size_t p = 0; p < wanted.size(); ++p) {
        if (wanted[p] <= 0) continue;
        if (const auto at = refined_.find(p); at != refined_.end()) shown_[p] = at->second.extra;
    }
    return shown_;
}

void FacePass::forget_refined(bool all) {
    std::size_t kept = 0;
    for (const auto& [patch, refined] : refined_) kept += static_cast<std::size_t>(refined.count);
    if (!all && kept <= kKeptVertices) return;
    // The longest unwanted first.
    std::vector<std::pair<unsigned long long, std::size_t>> unwanted;
    for (const auto& [patch, refined] : refined_) {
        if (all || refined.used < frame_) unwanted.emplace_back(refined.used, patch);
    }
    std::ranges::sort(unwanted);
    for (const auto& [used, patch] : unwanted) {
        if (!all && kept <= kKeptVertices) break;
        Refined& refined = refined_.at(patch);
        kept -= static_cast<std::size_t>(refined.count);
        refined.faces.release();
        refined_.erase(patch);
    }
}

void FacePass::draw_refined(std::span<const int> refined, bool water,
                            const std::function<bool(const Patch&)>& keep) const {
    bool any = false;
    for (const auto& [patch, fine] : refined_) {
        if (patch >= refined.size() || refined[patch] != fine.extra || fine.faces.array == 0) continue;
        const int first = water ? fine.first_water : 0;
        const int count = water ? fine.count - fine.first_water : fine.first_water;
        if (count <= 0 || !keep(water ? fine.water : fine.opaque)) continue;
        rlEnableVertexArray(fine.faces.array);
        rlDrawVertexArray(first, count);
        any = true;
    }
    if (any) rlEnableVertexArray(faces_.array);
}

}  // namespace sphorex::viewer::rendering
