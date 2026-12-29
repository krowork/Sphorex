// Sphorex Viewer — the cells that fall once nothing holds them up
// (terrain/cell_fall.hpp), as they are seen: each piece a few meshes of its
// own, drawn where it is by now in one of two ways:
//   * on the grid: always in cells of the ball, those where it was fading out
//     as those where it goes fade in (Look::next and share), as the clouds
//     move on;
//   * smooth: anywhere on its way (Look::down).
// Free of any windowing dependency.
#pragma once

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace sphorex::viewer {

/// The faces of a piece where it was before it fell, in a mesh for each chunk
/// it has cells in.
[[nodiscard]] std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(const DeepBall& ball,
                                                                           const terrain::FallingPiece& piece);

class FallingCells {
public:
    /// A piece as it is drawn: how far down from where its meshes are.
    struct Look {
        std::uint64_t number = 0;
        std::vector<std::shared_ptr<const ChunkMesh>> meshes;
        double down = 0.0;       ///< smooth (m)
        double from = 0.0;       ///< on the grid, where it fades out (m)
        double next = 0.0;       ///< and where it comes in (m)
        double share = 1.0;      ///< how much of it has come in there (0 … 1)
        bool stopped = false;    ///< it is in the world's cells again
    };
    /// On the grid, a piece takes this long at least and at most to fade from
    /// some cells into others (s): falling fast, it goes several down at once.
    static constexpr double kFadeLeast = 0.1;
    static constexpr double kFadeMost = 0.5;
    /// Stopped, it is drawn this much longer (s), until the meshes of the
    /// ground with it in are made.
    static constexpr double kLingerS = 0.35;

    /// Some seconds more: those falling now, as CellFall::falling() has them,
    /// and those that stopped meanwhile.
    void advance(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling,
                 const std::vector<terrain::FallingPiece>& stopped, double seconds);
    /// Those stopped go on fading in, and all else waits.
    void fade_stopped(const DeepBall& ball, double seconds);
    /// Nothing is drawn any more.
    void clear() { looks_.clear(); }
    [[nodiscard]] std::vector<Look> looks() const;
    [[nodiscard]] bool empty() const noexcept { return looks_.empty(); }

private:
    struct Drawn {
        Look look;
        // On the grid, in cells down.
        std::uint32_t from = 0, next = 0;
        double t = 0.0, lasts = 0.0;  ///< of the fade (s)
        double linger = 0.0;          ///< stopped, how much longer (s)
    };
    void move(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds) const;
    static void fade(Drawn& drawn, double cell_m, double seconds);

    std::vector<Drawn> looks_;
};

}  // namespace sphorex::viewer
