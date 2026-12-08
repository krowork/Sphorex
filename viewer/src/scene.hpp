// Sphorex Viewer — scene model.
//
// Converts Sphorex cells into render-ready data (triangle soup, edge segments,
// per-cell bounds) according to the current view settings, and performs ray
// picking against it. This file is deliberately free of any windowing or
// graphics dependency so it can be unit tested on its own; the raylib layer
// (renderer / app) only consumes the flat arrays produced here.
#pragma once

#include <sphorex/sphorex.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sphorex::viewer {

/// How cells are coloured.
enum class ColorMode : std::uint8_t {
    Octant,        ///< 8 colours, one per octant
    BaseTriangle,  ///< 48 colours, one per base triangle
    Kite,          ///< pairs of base triangles sharing the hypotenuse C–V (24 kites)
    Pair,          ///< pairs of base triangles sharing the leg C–M (24 halves of octant faces)
    Shell,         ///< gradient by radial shell
    Bisection,     ///< octant hue, shade by the last bisection bit
    Random,        ///< stable pseudo-random colour per cell
};
inline constexpr int kColorModeCount = 7;

/// Hides the half of the ball whose cell centroids have a positive coordinate
/// along the chosen axis, exposing the inner shells.
enum class HemisphereCut : std::uint8_t { None, PositiveX, PositiveY, PositiveZ };
inline constexpr int kHemisphereCutCount = 4;

[[nodiscard]] const char* to_string(ColorMode mode);
[[nodiscard]] const char* to_string(HemisphereCut cut);
[[nodiscard]] const char* to_string(RadialMode mode);

struct ViewSettings {
    // Grid (Sphorex) parameters.
    int depth = 2;
    std::uint32_t num_shells = 3;
    RadialMode radial_mode = RadialMode::ConstantVolume;
    double radius = 1.0;
    double r_min = 0.0;

    // Presentation.
    int tessellation = 3;         ///< requested segments per curved edge
    double explode = 0.0;         ///< 0 = none; radial displacement in units of R
    double shrink = 1.0;          ///< 1 = none; each cell scaled about its centroid
    std::uint8_t octant_mask = 0xFF;  ///< bit k set = octant k visible
    HemisphereCut cut = HemisphereCut::None;
    int shell_filter = -1;        ///< -1 = all shells, otherwise only this shell
    ColorMode color_mode = ColorMode::BaseTriangle;
};

/// Limits that keep the scene interactive.
inline constexpr int kMaxDepth = 12;
inline constexpr std::uint32_t kMaxShells = 64;
inline constexpr std::size_t kTriangleBudget = 3'000'000;
inline constexpr std::size_t kMaxVisibleCells = 400'000;

struct Rgba {
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
};

/// A cell as shown on screen. The displayed geometry is the Sphorex geometry
/// transformed by p' = pivot + offset + shrink · (p − pivot).
struct SceneCell {
    SphorexCell cell;
    Vec3 pivot;            ///< volumetric centroid (fixed point of the shrink)
    Vec3 offset;           ///< explosion displacement
    double shrink = 1.0;
    Rgba color;
    std::size_t first_triangle = 0;  ///< into Scene::positions (3 vertices per triangle)
    std::size_t triangle_count = 0;
    Vec3 bound_center;     ///< bounding sphere of the displayed geometry
    double bound_radius = 0.0;

    [[nodiscard]] Vec3 to_display(const Vec3& p) const { return pivot + offset + shrink * (p - pivot); }
    [[nodiscard]] Vec3 to_cell(const Vec3& p) const { return pivot + (p - pivot - offset) / shrink; }
};

struct Scene {
    ViewSettings settings;        ///< settings actually used (tessellation may be reduced)
    int tessellation_used = 1;
    std::size_t cells_per_shell = 0;  ///< 48·2^n
    std::size_t total_cells = 0;      ///< 48·2^n·M
    std::vector<SceneCell> cells;     ///< visible cells only

    // Non-indexed triangle soup: 3 consecutive vertices per triangle.
    std::vector<float> positions;     ///< xyz
    std::vector<float> normals;       ///< xyz
    std::vector<std::uint8_t> colors; ///< rgba

    [[nodiscard]] std::size_t triangle_count() const { return positions.size() / 9; }
};

/// Estimated triangle count of one closed cell mesh at tessellation k.
[[nodiscard]] std::size_t triangles_per_cell(int k, bool has_inner_cap);

/// Builds the scene. Throws std::invalid_argument for invalid grid
/// parameters and std::length_error if the visible cell count exceeds
/// kMaxVisibleCells.
[[nodiscard]] Scene build_scene(const ViewSettings& settings);

/// Colour of a cell for a colour mode.
[[nodiscard]] Rgba cell_color(CellId id, ColorMode mode, std::uint32_t num_shells);

/// Kite index (0..23): the two base triangles of an octant that share the
/// hypotenuse C–V_i, i.e. the same major axis.
[[nodiscard]] int kite_index(CellId id);
/// Pair index (0..23): the two base triangles of an octant that share the leg
/// C–M_ij, i.e. the same edge midpoint.
[[nodiscard]] int pair_index(CellId id);

struct PickResult {
    std::size_t cell_index = 0;  ///< into Scene::cells
    Vec3 point;                  ///< hit point in display space
    double distance = 0.0;       ///< along the ray
};

/// Closest cell hit by the ray origin + t·dir (t ≥ 0), if any.
[[nodiscard]] std::optional<PickResult> pick(const Scene& scene, const Vec3& origin, const Vec3& dir);

/// Debug check: maps a hit point back to Sphorex space, nudges it into the
/// cell and asks the core which cell contains it. Returns true if the core
/// agrees with the picked cell.
[[nodiscard]] bool verify_pick(const Scene& scene, const PickResult& hit);

/// Edge segments (pairs of display-space points) of one cell: the arcs of its
/// caps plus the three radial edges.
void append_cell_edges(const SceneCell& cell, int tessellation, std::vector<Vec3>& out);

/// Multi-line, human-readable description of a cell for the HUD.
[[nodiscard]] std::vector<std::string> describe_cell(const SceneCell& cell, const Scene& scene);

}  // namespace sphorex::viewer
