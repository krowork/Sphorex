// The palette of a deep planet's window: see deep_palette.hpp.
#include "ui/deep_palette.hpp"

#include "ui/material_colors.hpp"
#include "ui/ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace sphorex::viewer {

namespace {

constexpr float kPad = 12.0f;
constexpr float kGap = 6.0f;
constexpr float kTitle = 27.0f;  ///< a grid's title, with the gap under it
constexpr std::size_t kShapeColumns = 7;
constexpr std::size_t kMaterialColumns = 10;
constexpr float kShapeSize = 64.0f;
constexpr float kInner = kShapeColumns * (kShapeSize + kGap) - kGap;
constexpr float kMaterialSize = (kInner + kGap) / kMaterialColumns - kGap;

constexpr std::size_t rows_of(std::size_t items, std::size_t columns) { return (items + columns - 1) / columns; }
constexpr float kShapesHeight =
    static_cast<float>(rows_of(CellPalette::kShapeItems, kShapeColumns)) * (kShapeSize + kGap);

constexpr Color kFrame{70, 78, 98, 255};
constexpr Color kErase{230, 95, 85, 255};

Rectangle item_rect(std::size_t item, std::size_t columns, float size, float x, float y) {
    return {x + static_cast<float>(item % columns) * (size + kGap), y + static_cast<float>(item / columns) * (size + kGap),
            size, size};
}

/// A colour, lit by `light`.
Color lit(const Vector3& c, float light = 1.0f) {
    const auto byte = [&](float v) {
        return static_cast<unsigned char>(std::lround(255.0f * std::clamp(v * light, 0.0f, 1.0f)));
    };
    return {byte(c.x), byte(c.y), byte(c.z), 255};
}

/// A cell of a shape as the eye sees it, from a little over it, its corner a
/// nearest: its faces in a colour, within the edges of the
/// whole cell.
void draw_shape(const Rectangle& in, CellShape shape, const Vector3& color) {
    constexpr std::array<Vector2, 3> kCorners{{{0.0f, -1.0f}, {0.87f, 0.5f}, {-0.87f, 0.5f}}};  // right, away
    const float scale = 0.42f * in.width;
    const Vector2 middle{in.x + 0.5f * in.width, in.y + 0.5f * in.height};
    const auto at = [&](std::size_t corner, float height) {
        const Vector2 c = kCorners[corner];
        return Vector2{middle.x + scale * c.x, middle.y - scale * (0.5f * c.y + 1.05f * (height - 0.5f) - 0.12f)};
    };
    const CellHeights h = cell_heights(shape);
    const auto top = [&](std::size_t k) { return at(k, h.top[k]); };
    const auto bottom = [&](std::size_t k) { return at(k, h.bottom[k]); };
    // A cell is convex: its faces turned to the eye (anticlockwise on the
    // screen, as DrawTriangle() takes them) hide the others.
    const auto face = [](Vector2 p, Vector2 q, Vector2 r, Color of) {
        const float turn = (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
        if (turn >= -0.5f) return;
        DrawTriangle(p, q, r, of);
    };
    for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t next = (k + 1) % 3;
        DrawLineV(at(k, 0.0f), at(next, 0.0f), kFrame);
        DrawLineV(at(k, 0.0f), at(k, 1.0f), kFrame);
    }
    face(bottom(2), bottom(1), bottom(0), lit(color, 0.55f));
    constexpr std::array<float, 3> kSideLight{0.75f, 0.6f, 0.9f};
    for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t next = (k + 1) % 3;
        const Color side = lit(color, kSideLight[k]);
        face(bottom(k), bottom(next), top(next), side);
        face(bottom(k), top(next), top(k), side);
    }
    face(top(0), top(1), top(2), lit(color, 1.2f));
    for (std::size_t k = 0; k < 3; ++k) DrawLineV(at(k, 1.0f), at((k + 1) % 3, 1.0f), kFrame);
}

/// The eraser: a cross.
void draw_eraser(const Rectangle& in) {
    const float m = 0.28f * in.width;
    const float x1 = in.x + in.width - m, y1 = in.y + in.height - m;
    DrawLineEx({in.x + m, in.y + m}, {x1, y1}, 0.08f * in.width, kErase);
    DrawLineEx({x1, in.y + m}, {in.x + m, y1}, 0.08f * in.width, kErase);
}

/// What the eraser takes away: a cell, or a ball, drawn the larger the wider
/// it is, over its width; the cell, of rock.
void draw_size(const Rectangle& in, double size_m, const Vector3& rock) {
    if (size_m <= 0.0) {
        draw_shape(in, CellShape::Normal, rock);
        return;
    }
    char text[16];
    std::snprintf(text, sizeof text, "%g m", size_m);
    const float radius = in.width * static_cast<float>(0.06 + 0.2 * size_m / CellPalette::kEraseSizes.back());
    DrawCircleV({in.x + 0.5f * in.width, in.y + 0.36f * in.height}, radius, kErase);
    DrawText(text, static_cast<int>(in.x + 0.5f * (in.width - static_cast<float>(MeasureText(text, kFontSize)))),
             static_cast<int>(in.y + in.height) - kFontSize - 2, kFontSize, kText);
}

std::string size_label(double size_m) {
    if (size_m <= 0.0) return "one cell";
    char text[32];
    std::snprintf(text, sizeof text, "ball %g m wide", size_m);
    return text;
}

/// Are they the same but for how they are turned?
bool same_turned(CellShape a, CellShape b) {
    return a == b || turned_by(a, 1) == b || turned_by(a, -1) == b;
}

void draw_border(const Rectangle& rect, bool chosen, bool hot) {
    DrawRectangleLinesEx(rect, chosen ? 3.0f : 1.0f, chosen ? kAccent : hot ? kText : kFrame);
}

/// A grid's title, and the name of the item under the mouse or chosen.
void draw_title(const char* title, const std::string& name, const Rectangle& first) {
    const int x = static_cast<int>(first.x), y = static_cast<int>(first.y - kTitle);
    DrawText(title, x, y, kFontSize, kAccent);
    DrawText(name.c_str(), x + MeasureText(title, kFontSize) + 14, y, kFontSize, kText);
}

}  // namespace

const char* shape_label(CellShape shape) {
    switch (dry_shape(shape)) {
        case CellShape::Normal: return "whole cell";
        case CellShape::TopA: return "top down, near corner";
        case CellShape::TopB: return "top down, right corner";
        case CellShape::TopC: return "top down, left corner";
        case CellShape::TopAB: return "top down, near and right corners";
        case CellShape::TopBC: return "top down, right and left corners";
        case CellShape::TopCA: return "top down, near and left corners";
        case CellShape::BottomA: return "bottom up, near corner";
        case CellShape::BottomB: return "bottom up, right corner";
        case CellShape::BottomC: return "bottom up, left corner";
        case CellShape::BottomAB: return "bottom up, near and right corners";
        case CellShape::BottomBC: return "bottom up, right and left corners";
        case CellShape::BottomCA: return "bottom up, near and left corners";
        default: return "unknown";  // dry_shape() gives no wet one
    }
}

CellShape turned_by(CellShape shape, int thirds) {
    const unsigned corners = collapsed_corners(shape);
    const unsigned by = static_cast<unsigned>((thirds % 3 + 3) % 3);
    // Of a, b and c, the near one, the one to the right and the one to the left.
    const unsigned turned = ((corners << by) | (corners >> (3u - by))) & 7u;
    return *shape_collapsing(turned, is_top_shape(shape));
}

std::string tool_label(const CellTool& tool, const OwnLooks& own) {
    if (tool.erase) return "erase, " + size_label(tool.erase_m);
    const std::string material = material_name(tool.material, own);
    // Water has no shapes (DeepEdits).
    if (tool.material == terrain::DeepMaterial::Water) return material;
    return material + ", " + shape_label(tool.shape);
}

std::optional<CellShape> CellPalette::shape_at(std::size_t item) {
    return item < kShapes.size() ? std::optional(kShapes[item]) : std::nullopt;
}

std::optional<CellShape> CellPalette::shown_at(std::size_t item) const {
    const std::optional<CellShape> shape = shape_at(item);
    return shape && same_turned(*shape, tool_.shape) ? tool_.shape : shape;
}

void CellPalette::turn(int thirds) {
    if (!tool_.erase) tool_.shape = turned_by(tool_.shape, thirds);
}

terrain::DeepMaterial CellPalette::material_at(std::size_t item) {
    return item < kLibraryItems ? static_cast<terrain::DeepMaterial>(item + 1)
                                : terrain::own_material(item - kLibraryItems);
}

Rectangle CellPalette::box_rect(int screen_width, int screen_height) const {
    const float w = kInner + 2.0f * kPad;
    const float materials = static_cast<float>(rows_of(material_items(), kMaterialColumns)) * (kMaterialSize + kGap);
    const float h = 2.0f * kPad + 2.0f * kTitle + kShapesHeight + kGap + materials - kGap;
    return {std::floor(std::max(0.0f, 0.5f * (static_cast<float>(screen_width) - w))),
            std::floor(std::max(0.0f, 0.5f * (static_cast<float>(screen_height) - h))), w, h};
}

Rectangle CellPalette::shape_rect(std::size_t item, int screen_width, int screen_height) const {
    const Rectangle box = box_rect(screen_width, screen_height);
    return item_rect(item, kShapeColumns, kShapeSize, box.x + kPad, box.y + kPad + kTitle);
}

Rectangle CellPalette::material_rect(std::size_t item, int screen_width, int screen_height) const {
    const Rectangle box = box_rect(screen_width, screen_height);
    return item_rect(item, kMaterialColumns, kMaterialSize, box.x + kPad,
                     box.y + kPad + 2.0f * kTitle + kShapesHeight + kGap);
}

Rectangle CellPalette::size_rect(std::size_t item, int screen_width, int screen_height) const {
    const Rectangle first = material_rect(0, screen_width, screen_height);
    return item_rect(item, kShapeColumns, kShapeSize, first.x, first.y);
}

void CellPalette::handle(const PanelMouse& mouse, int screen_width, int screen_height) {
    if (!open_ || !mouse.pressed) return;
    if (!CheckCollisionPointRec(mouse.position, box_rect(screen_width, screen_height))) {
        open_ = false;
        return;
    }
    for (std::size_t i = 0; i < kShapeItems; ++i) {
        if (!CheckCollisionPointRec(mouse.position, shape_rect(i, screen_width, screen_height))) continue;
        const std::optional<CellShape> shape = shown_at(i);
        tool_.erase = !shape;
        if (shape) tool_.shape = *shape;
        return;
    }
    if (tool_.erase) {
        for (std::size_t i = 0; i < kEraseSizes.size(); ++i) {
            if (CheckCollisionPointRec(mouse.position, size_rect(i, screen_width, screen_height))) {
                tool_.erase_m = kEraseSizes[i];
            }
        }
        return;
    }
    for (std::size_t i = 0; i < material_items(); ++i) {
        if (!CheckCollisionPointRec(mouse.position, material_rect(i, screen_width, screen_height))) continue;
        tool_.material = material_at(i);
    }
}

void CellPalette::draw(Vector2 mouse, int screen_width, int screen_height) const {
    if (!open_) return;
    const Rectangle box = box_rect(screen_width, screen_height);
    draw_panel_box(static_cast<int>(box.x), static_cast<int>(box.y), static_cast<int>(box.width),
                   static_cast<int>(box.height));

    std::string name = tool_.erase ? "erase" : shape_label(tool_.shape);
    for (std::size_t i = 0; i < kShapeItems; ++i) {
        const Rectangle rect = shape_rect(i, screen_width, screen_height);
        const std::optional<CellShape> shape = shown_at(i);
        const bool hot = CheckCollisionPointRec(mouse, rect);
        if (hot) name = shape ? shape_label(*shape) : "erase";
        if (shape) {
            draw_shape(rect, *shape, colors_[color_index(tool_.material)]);
        } else {
            draw_eraser(rect);
        }
        draw_border(rect, shape ? !tool_.erase && *shape == tool_.shape : tool_.erase, hot);
    }
    draw_title("CELL", name, shape_rect(0, screen_width, screen_height));

    if (tool_.erase) {
        name = size_label(tool_.erase_m);
        for (std::size_t i = 0; i < kEraseSizes.size(); ++i) {
            const Rectangle rect = size_rect(i, screen_width, screen_height);
            const bool hot = CheckCollisionPointRec(mouse, rect);
            if (hot) name = size_label(kEraseSizes[i]);
            draw_size(rect, kEraseSizes[i], colors_[color_index(terrain::DeepMaterial::Rock)]);
            draw_border(rect, kEraseSizes[i] == tool_.erase_m, hot);
        }
        draw_title("SIZE", name, size_rect(0, screen_width, screen_height));
        return;
    }
    name = material_name(tool_.material, own_);
    for (std::size_t i = 0; i < material_items(); ++i) {
        const Rectangle rect = material_rect(i, screen_width, screen_height);
        const terrain::DeepMaterial material = material_at(i);
        const bool hot = CheckCollisionPointRec(mouse, rect);
        if (hot) name = material_name(material, own_);
        DrawRectangleRec(rect, lit(colors_[color_index(material)]));
        draw_border(rect, material == tool_.material, hot);
    }
    draw_title("MATERIAL", name, material_rect(0, screen_width, screen_height));
}

void CellPalette::draw_tool(int screen_width, int bottom) const {
    constexpr int kIcon = 44;
    constexpr int kSide = 8;
    const std::string label = tool_label(tool_, own_);
    const int w = kIcon + 3 * kSide + MeasureText(label.c_str(), kFontSize);
    const int h = kIcon + kSide;
    const int x = (screen_width - w) / 2;
    const int y = bottom - h;
    draw_panel_box(x, y, w, h);
    const Rectangle icon{static_cast<float>(x + kSide), static_cast<float>(y + kSide / 2), kIcon, kIcon};
    if (tool_.erase) {
        draw_eraser(icon);
    } else {
        const bool water = tool_.material == terrain::DeepMaterial::Water;
        draw_shape(icon, water ? CellShape::Normal : tool_.shape, colors_[color_index(tool_.material)]);
    }
    DrawText(label.c_str(), x + 2 * kSide + kIcon, y + (h - kFontSize) / 2, kFontSize, kText);
}

}  // namespace sphorex::viewer
