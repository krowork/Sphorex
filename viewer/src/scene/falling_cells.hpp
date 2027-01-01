// Sphorex Viewer — the cells that fall once nothing holds them up
// (terrain/cell_fall.hpp), as they are seen: each piece a few meshes of its
// own, drawn where it is by now in one of two ways:
//   * on the grid: always in cells of the ball, those where it was fading out
//     as those where it goes fade in (Look::next and share), as the clouds
//     move on;
//   * smooth: anywhere on its way (Look::down), and turned as it is by then.
// A tree turning over is, on the grid, in the cells it fills by now
// (terrain::turned_cells()), made again each time it fades into others.
// So is what a blast threw, in a whole cell for each of its own
// (terrain::flown_cells()), changing faster, as it flies.
// Smooth, none of those cells are worked out (FallingCells::show_on_grid()).
// Free of any windowing dependency.
#pragma once

#include <sphorex/sphorex.hpp>
#include <sphorex/terrain.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::viewer {

/// The faces of a piece where it was before it fell, in a mesh for each chunk
/// it has cells in.
[[nodiscard]] std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(const DeepBall& ball,
                                                                           const terrain::FallingPiece& piece);
/// Those of some cells where they are.
[[nodiscard]] std::vector<std::shared_ptr<const ChunkMesh>> falling_meshes(
    const DeepBall& ball, std::span<const terrain::FallingPiece::Part> parts);

class FallingCells {
public:
    /// A piece as it is drawn: how far down from where its meshes are.
    struct Look {
        std::uint64_t number = 0;
        std::vector<std::shared_ptr<const ChunkMesh>> meshes;
        double down = 0.0;       ///< smooth (m)
        std::optional<terrain::Turn> turn;  ///< smooth, once down there
        std::optional<Vec3> flown;  ///< thrown by a blast, so far (m), after its turn: smooth
        double whole = 1.0;      ///< smooth, how much of it is still drawn, stopped after a turn or a flight
        /// On the grid: those fading out and those coming in (`meshes`, or
        /// those of a tree turned), and how far down (m).
        std::vector<std::shared_ptr<const ChunkMesh>> from_meshes, next_meshes;
        double from = 0.0;
        double next = 0.0;
        double share = 1.0;      ///< how much of it has come in there (0 … 1)
        bool stopped = false;    ///< it is in the world's cells again
        /// Of very many cells (kManyCells): `meshes` go down and turn smooth, as
        /// those on the grid would take seconds to be made each time.
        bool carried = false;
        /// Drawn on the grid: by from_meshes and next_meshes; else smooth, by `meshes`.
        bool on_grid = false;
    };
    /// On the grid, a piece takes this long at least and at most to fade from
    /// some cells into others (s): falling fast, it goes several down at once.
    static constexpr double kFadeLeast = 0.1;
    static constexpr double kFadeMost = 0.5;
    /// And a tree turning over, this long.
    static constexpr double kFadeTurn = 0.12;
    /// And what flies, by when it is about in the next.
    static constexpr double kFadeFlown = 0.05;
    /// Stopped, it is drawn this much longer (s), until the meshes of the
    /// ground with it in are made.
    static constexpr double kLingerS = 0.35;
    /// Broken as it turned, until its pieces come in.
    static constexpr double kBrokenS = 0.1;
    /// One of more cells than this is Look::carried.
    static constexpr std::size_t kManyCells = 20'000;

    /// How they are drawn from the next advance() on: on the grid, as at the
    /// start, or smooth. One that turns or flies goes over to the grid once
    /// its cells there are made.
    void show_on_grid(bool on) noexcept { on_grid_ = on; }

    /// Some seconds more: those falling now, as CellFall::falling() has them,
    /// and those that stopped meanwhile.
    void advance(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling,
                 const std::vector<terrain::FallingPiece>& stopped, double seconds);
    /// Only those that fly go on, and all else waits.
    void fly(const DeepBall& ball, const std::vector<terrain::FallingPiece>& falling, double seconds);
    /// Those stopped go on fading in, and all else waits.
    void fade_stopped(const DeepBall& ball, double seconds);
    /// Are the meshes of one just let loose still being made, on another
    /// thread? It is not to go on until they are.
    [[nodiscard]] bool making() const;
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
        double turned = 0.0;          ///< by how much those coming in are, or are made for (radians)
        /// A tree as it began to turn, and its meshes as it is by now, being
        /// made on another thread: they take some 20 ms for the largest.
        std::shared_ptr<const terrain::FallingPiece> tree;
        std::future<std::vector<std::shared_ptr<const ChunkMesh>>> made;
        std::vector<DeepCellId> in;   ///< of what flies, those coming in, or being made
        double linger = 0.0;          ///< stopped, how much longer (s)
        bool returns = false;         ///< to the grid, once it has meshes there
    };
    void move(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds) const;
    /// Smooth until now, it is to be on the grid. False while what was being
    /// made for it before is not over.
    static bool return_to_grid(Drawn& drawn, const terrain::FallingPiece& piece);
    static void turn(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds);
    /// Others fade in, in place of those it has.
    static void come_in(Drawn& drawn, std::vector<std::shared_ptr<const ChunkMesh>> meshes, double lasts);
    static void fly(Drawn& drawn, const DeepBall& ball, const terrain::FallingPiece& piece, double seconds);
    static void fade(Drawn& drawn, double cell_m, double seconds);

    std::vector<Drawn> looks_;
    bool on_grid_ = true;
};

/// What falls as it is seen, when it is worked out on another thread, whose
/// steps may take longer than a frame: a little behind it, between two of its
/// steps, so that it moves as evenly as the frames go by.
class FallingSeen {
public:
    /// So far behind (s): a step of up to so long is not seen to be waited for.
    static constexpr double kBehindS = 0.05;

    /// As it is so many seconds after the last ones added.
    void add(std::vector<FallingCells::Look> looks, double seconds);
    /// As it is, at once.
    void show(std::vector<FallingCells::Look> looks);
    /// A frame more (s), with so many seconds (`coming`) being worked out, or
    /// waiting to be, after the last ones added; none if nothing goes on, and then it is
    /// seen to its end.
    void advance(double seconds, std::optional<double> coming);
    [[nodiscard]] std::vector<FallingCells::Look> looks() const;

private:
    struct State {
        double at = 0.0;  ///< s
        std::vector<FallingCells::Look> looks;
    };
    std::deque<State> states_;  ///< the first is the last one at or before now_
    double now_ = 0.0;
};

}  // namespace sphorex::viewer
