// Sphorex Viewer — the meshes of a deep planet's clouds on the GPU, and how
// each sky fades into the next.
#pragma once

#include "render/gpu_mesh.hpp"

#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sphorex::viewer {

class SkyMeshes {
public:
    using Mesh = std::shared_ptr<const ChunkMesh>;

    SkyMeshes() = default;
    ~SkyMeshes();
    SkyMeshes(const SkyMeshes&) = delete;
    SkyMeshes& operator=(const SkyMeshes&) = delete;

    /// The faces of the clouds to draw (DeepClouds' meshes): those it does
    /// not have are sent to the GPU, some each frame; until all are, and
    /// the last sky has faded in, the last whole sky is drawn. Then the new
    /// one fades in over the time the last took to come (kFadeLeast …
    /// kFadeMost s), so that the clouds, made in steps, move on smoothly:
    /// its chunks that the last did not have come in, the last's that it
    /// has not go, and those of both stay.
    void set(std::vector<Mesh> meshes);
    static constexpr double kFadeLeast = 0.25;
    static constexpr double kFadeMost = 8.0;
    /// Before each frame is drawn: sends meshes that the GPU lacks, if any,
    /// and draws the new sky from when all are there.
    void sync();

    /// Meshes to send yet.
    [[nodiscard]] std::size_t waiting() const noexcept;
    /// Is a sky fading in?
    [[nodiscard]] bool fading() const noexcept { return !going_.empty() || !coming_.empty(); }
    /// Is one, or one waiting to?
    [[nodiscard]] bool changing() const noexcept { return pending_ || fading(); }
    /// How far the fade into the sky drawn is (0 … 1).
    [[nodiscard]] double fade() const;
    /// Of the sky drawn, one more each time it changes (0: none yet).
    [[nodiscard]] std::uint64_t number() const noexcept { return number_; }

    /// The sky drawn, and while it fades in, what the last had and it has not.
    [[nodiscard]] const std::vector<Mesh>& drawn() const noexcept { return drawn_; }
    [[nodiscard]] const std::vector<Mesh>& going() const noexcept { return going_; }
    /// Whether a mesh stays, comes in with fade(), or goes with what is left of it.
    enum class Fade { None, In, Out };
    /// Calls f(const GpuMesh&, Fade) for each mesh with faces of drawn(),
    /// then of going().
    template <class F>
    void for_each(F&& f) const {
        const auto call = [&](const Mesh& mesh, Fade fade) {
            const GpuMesh& gpu = meshes_.at(mesh.get()).gpu;
            if (gpu.array != 0 && gpu.translucent != 0) f(gpu, fade);
        };
        for (const Mesh& mesh : drawn_) call(mesh, coming_.contains(mesh.get()) ? Fade::In : Fade::None);
        for (const Mesh& mesh : going_) call(mesh, Fade::Out);
    }

private:
    /// Drops from the GPU the meshes neither drawn nor going.
    void drop_unused();

    struct Sent {
        Mesh mesh;
        GpuMesh gpu;
    };
    std::unordered_map<const ChunkMesh*, Sent> meshes_;  ///< on the GPU, by what they were sent from
    std::vector<Mesh> drawn_;
    std::vector<Mesh> next_;  ///< to draw once all are sent and the fade is over
    std::vector<Mesh> going_;
    std::unordered_set<const ChunkMesh*> coming_;  ///< of drawn_, those that the last had not
    double fade_from_ = 0.0;     ///< GetTime() as it began
    double fade_seconds_ = 0.0;  ///< it takes
    double came_ = -1.0;         ///< GetTime() of the last set()
    double interval_ = 0.0;      ///< between the last two
    bool pending_ = false;       ///< next_ waits
    std::uint64_t number_ = 0;
};

}  // namespace sphorex::viewer
