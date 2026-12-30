// Sphorex Viewer — the palette of a deep planet's window (deep_app.hpp): what
// the left button does on the surface. The right button opens it, with two
// grids: one of the shapes a cell may have (cell_shape.hpp), one of each three that are
// the same turned (Q and E turn the one chosen), and an eraser,
// the other of the materials or, with the eraser chosen, of how much it
// takes away: a cell, or balls of several sizes. What is chosen is shown at the bottom of the
// window. It knows nothing of the window: the app gives it the mouse and
// reads tool().
#pragma once

#include "scene/extension.hpp"
#include "ui/deep_panel.hpp"
#include "ui/material_colors.hpp"

#include <sphorex/cell_shape.hpp>
#include <sphorex/terrain.hpp>

#include <raylib.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>

namespace sphorex::viewer {

/// What the left button does: puts a cell, or takes one away.
struct CellTool {
    bool erase = true;
    /// How wide a ball the eraser takes away (m); 0 for a single cell.
    double erase_m = 0.0;
    /// As the eye sees it: a is the corner nearest to it, b that to the right
    /// and c that to the left (turned_shape()).
    CellShape shape = CellShape::Normal;
    terrain::DeepMaterial material = terrain::DeepMaterial::Rock;

    friend bool operator==(const CellTool&, const CellTool&) = default;
};

/// A shape in words, its corners as the eye sees them.
[[nodiscard]] const char* shape_label(CellShape shape);
/// A shape turned a third of the way round so many times, its near corner going
/// to the right, or to the left for less than 0.
[[nodiscard]] CellShape turned_by(CellShape shape, int thirds);
/// The tool in words: what the line at the bottom says, with the names of the
/// materials of one's own.
[[nodiscard]] std::string tool_label(const CellTool& tool, const OwnLooks& own = {});

class CellPalette {
public:
    /// The first grid: the whole cell, the slopes with one corner of the top
    /// down and with two, those with one of the bottom up and with two, and the
    /// eraser. The others are these, turned (turn()).
    static constexpr std::array<CellShape, 5> kShapes{CellShape::Normal, CellShape::TopA, CellShape::TopBC,
                                                      CellShape::BottomA, CellShape::BottomBC};
    static constexpr std::size_t kShapeItems = kShapes.size() + 1;
    /// The second: every material but air, the library's and then those of
    /// one's own that have a look.
    static constexpr std::size_t kLibraryItems = terrain::kDeepMaterialCount - 1;

    /// Instead of the second, with the eraser: CellTool::erase_m of each.
    static constexpr std::array<double, 7> kEraseSizes{0.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0};

    explicit CellPalette(const OwnLooks& own = {}) : own_(own), colors_(shader_colors(default_theme(own))) {}
    /// Shows the materials in the colours of a theme.
    void set_theme(const Theme& theme) { colors_ = shader_colors(theme); }

    [[nodiscard]] std::size_t material_items() const noexcept { return kLibraryItems + own_.size(); }
    /// The shape at a place of the first grid, not turned; none for the eraser.
    [[nodiscard]] static std::optional<CellShape> shape_at(std::size_t item);
    [[nodiscard]] static terrain::DeepMaterial material_at(std::size_t item);

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    void set_open(bool open) noexcept { open_ = open; }
    [[nodiscard]] const CellTool& tool() const noexcept { return tool_; }

    /// Turns the shape chosen (turned_by()); nothing with the eraser.
    void turn(int thirds);
    /// The shape shown at a place of the first grid: shape_at(), but the one
    /// chosen as it is turned.
    [[nodiscard]] std::optional<CellShape> shown_at(std::size_t item) const;

    /// While open, acts on the mouse in a window of this size: a click on an
    /// item chooses it (of the second grid, a size with the eraser and a
    /// material without it), and one out of the palette closes it.
    void handle(const PanelMouse& mouse, int screen_width, int screen_height);
    /// The palette, while it is open.
    void draw(Vector2 mouse, int screen_width, int screen_height) const;
    /// The tool, in the middle of the window's width, its box ending at
    /// `bottom`.
    void draw_tool(int screen_width, int bottom) const;

    // Where things are, in a window of this size: in its middle.
    [[nodiscard]] Rectangle box_rect(int screen_width, int screen_height) const;
    [[nodiscard]] Rectangle shape_rect(std::size_t item, int screen_width, int screen_height) const;
    [[nodiscard]] Rectangle material_rect(std::size_t item, int screen_width, int screen_height) const;
    [[nodiscard]] Rectangle size_rect(std::size_t item, int screen_width, int screen_height) const;

private:
    OwnLooks own_;
    std::array<Vector3, kShaderColors> colors_;
    CellTool tool_;
    bool open_ = false;
};

}  // namespace sphorex::viewer
