// Tests of the palette of a deep planet's window (no window or GPU required).
#include "test_framework.hpp"
#include "ui/deep_palette.hpp"

#include <set>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr int kWide = 1360;
constexpr int kHigh = 860;

void click(CellPalette& palette, const Rectangle& r) {
    palette.handle({.position = {r.x + r.width * 0.5f, r.y + r.height * 0.5f}, .pressed = true}, kWide, kHigh);
}

}  // namespace

TEST_CASE(deep_palette_has_every_shape_turned_the_eraser_and_every_material) {
    std::set<CellShape> shapes;
    int erasers = 0;
    const CellPalette palette;
    const Rectangle box = palette.box_rect(kWide, kHigh);
    const auto inside = [&](const Rectangle& r) {
        return r.x >= box.x && r.y >= box.y && r.x + r.width <= box.x + box.width && r.y + r.height <= box.y + box.height;
    };
    for (std::size_t i = 0; i < CellPalette::kShapeItems; ++i) {
        const auto shape = CellPalette::shape_at(i);
        if (shape) {
            for (int thirds = 0; thirds < 3; ++thirds) {
                CHECK(shapes.insert(turned_by(*shape, thirds)).second == (thirds == 0 || shape != CellShape::Normal));
            }
        } else {
            ++erasers;
        }
        const Rectangle rect = palette.shape_rect(i, kWide, kHigh);
        CHECK(inside(rect));
        CHECK(!CheckCollisionRecs(rect, palette.material_rect(0, kWide, kHigh)));
    }
    CHECK(shapes.size() == static_cast<std::size_t>(kCellShapes) && erasers == 1);
    std::set<terrain::DeepMaterial> materials;
    for (std::size_t i = 0; i < palette.material_items(); ++i) {
        materials.insert(palette.material_at(i));
        CHECK(inside(palette.material_rect(i, kWide, kHigh)));
    }
    CHECK(CellPalette::kEraseSizes.front() == 0.0);
    for (std::size_t i = 0; i < CellPalette::kEraseSizes.size(); ++i) {
        CHECK(inside(palette.size_rect(i, kWide, kHigh)));
        CHECK(i == 0 || CellPalette::kEraseSizes[i] > CellPalette::kEraseSizes[i - 1]);
    }
    CHECK(materials.size() == terrain::kDeepMaterialCount - 1 && !materials.contains(terrain::DeepMaterial::Air));
}

TEST_CASE(deep_palette_chooses_what_is_clicked) {
    CellPalette palette;
    CHECK(palette.tool().erase && !palette.is_open());
    // Closed, it takes no clicks.
    click(palette, palette.shape_rect(1, kWide, kHigh));
    CHECK(palette.tool() == CellTool{});

    palette.set_open(true);
    click(palette, palette.shape_rect(1, kWide, kHigh));
    CHECK(!palette.tool().erase && palette.tool().shape == CellShape::TopA && palette.is_open());
    click(palette, palette.shape_rect(5, kWide, kHigh));
    CHECK(palette.tool().erase);
    // With the eraser, sizes instead of materials, from a single cell.
    CHECK(palette.tool().erase_m == 0.0 && tool_label(palette.tool()) == "erase, one cell");
    click(palette, palette.size_rect(2, kWide, kHigh));
    CHECK(palette.tool().erase && palette.tool().erase_m == 3.0);
    CHECK(palette.tool().material == terrain::DeepMaterial::Rock);
    CHECK(tool_label(palette.tool()) == "erase, ball 3 m wide");
    // Back to a shape, the materials are back.
    click(palette, palette.shape_rect(1, kWide, kHigh));
    click(palette, palette.material_rect(4, kWide, kHigh));
    CHECK(!palette.tool().erase && palette.tool().shape == CellShape::TopA);
    CHECK(palette.tool().material == terrain::DeepMaterial::Grass);
    // The eraser keeps its size.
    CHECK(palette.tool().erase_m == 3.0);
    CHECK(tool_label(palette.tool()) == "grass, top down, near corner");

    // Out of it: closed, with the same tool.
    palette.handle({.position = {2.0f, 2.0f}, .pressed = true}, kWide, kHigh);
    CHECK(!palette.is_open() && palette.tool().material == terrain::DeepMaterial::Grass);
}

TEST_CASE(deep_palette_turns_the_shape_chosen) {
    // The near corner goes to the right, and the other way to the left.
    CHECK(turned_by(CellShape::TopA, 1) == CellShape::TopB && turned_by(CellShape::TopA, -1) == CellShape::TopC);
    CHECK(turned_by(CellShape::BottomBC, 1) == CellShape::BottomCA);
    CHECK(turned_by(CellShape::BottomBC, -1) == CellShape::BottomAB);
    for (int s = 0; s < kCellShapes; ++s) {
        const auto shape = static_cast<CellShape>(s);
        CHECK(turned_by(shape, 3) == shape && turned_by(turned_by(shape, 1), -1) == shape);
        CHECK(turned_by(shape, 2) == turned_by(shape, -1));
    }
    CellPalette palette;
    palette.turn(1);
    CHECK(palette.tool() == CellTool{});  // the eraser
    palette.set_open(true);
    click(palette, palette.shape_rect(1, kWide, kHigh));
    palette.turn(1);
    CHECK(palette.tool().shape == CellShape::TopB && palette.shown_at(1) == CellShape::TopB);
    CHECK(palette.shown_at(2) == CellShape::TopBC && !palette.shown_at(5));
    // Clicked again it stays as it is, and another is not turned.
    click(palette, palette.shape_rect(1, kWide, kHigh));
    CHECK(palette.tool().shape == CellShape::TopB);
    click(palette, palette.shape_rect(4, kWide, kHigh));
    CHECK(palette.tool().shape == CellShape::BottomBC);
}

TEST_CASE(deep_palette_has_the_materials_of_ones_own) {
    const OwnLooks own{{.name = "lava", .color = {0.9f, 0.2f, 0.1f}}, {.name = "basalt", .color = {0.1f, 0.1f, 0.1f}}};
    CellPalette palette(own);
    CHECK(palette.material_items() == CellPalette::kLibraryItems + 2);
    palette.set_open(true);
    click(palette, palette.shape_rect(0, kWide, kHigh));
    click(palette, palette.material_rect(palette.material_items() - 1, kWide, kHigh));
    CHECK(palette.tool().material == terrain::own_material(1) && palette.is_open());
    CHECK(tool_label(palette.tool(), own) == "basalt, whole cell");
    CHECK(tool_label(palette.tool()) == "own, whole cell");
    // With as many as there may be, it is still within the window.
    const CellPalette full(OwnLooks(kMostOwnLooks, own[0]));
    const Rectangle box = full.box_rect(kWide, kHigh), last = full.material_rect(full.material_items() - 1, kWide, kHigh);
    CHECK(box.y > 0.0f && box.y + box.height < static_cast<float>(kHigh));
    CHECK(last.y + last.height <= box.y + box.height && last.x + last.width <= box.x + box.width);
}
