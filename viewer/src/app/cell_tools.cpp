// Digging and building: see cell_tools.hpp.
#include "app/cell_tools.hpp"

#include "app/deep_hud.hpp"
#include "scene/cell_outline.hpp"

#include <raylib.h>

#include <cstdint>

namespace sphorex::viewer {

namespace {

/// The balls of water that the middle button puts (radius, m).
constexpr double kWaterRadius = 1.2;
/// The charges of X, and with Shift (kg of TNT).
constexpr double kChargeKg = 50.0;
constexpr double kLargeChargeKg = 500.0;
/// The outlines of the cell the left button would take away, of the one it
/// would put, and of that where the body is in its way.
constexpr Color kEraseColor{255, 255, 255, 235};
constexpr Color kPutColor{130, 255, 150, 235};
constexpr Color kBlockedColor{255, 90, 80, 235};

constexpr auto kAir = static_cast<std::uint8_t>(terrain::DeepMaterial::Air);
constexpr auto kWater = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);

/// What the left button would do: the cell it takes away or puts.
struct Aim {
    DeepWorld::Hit hit;
    DeepCellId cell;
    bool allowed = true;  ///< false where the body is, for something solid
};

/// What a tool would act on, where the eye looks within reach: the cell hit,
/// or the one against it where a new one goes. None if there is none.
std::optional<Aim> aim_at(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                          const CellTool& tool) {
    const Vec3 ahead = camera.frame().ahead;
    const auto hit = tool.erase ? world.cast_to_dig(camera.eye, ahead, kEditReachM)
                                : world.cast(camera.eye, ahead, kEditReachM);
    if (!hit) return std::nullopt;
    if (tool.erase) return Aim{*hit, hit->cell};
    const bool water = tool.material == terrain::DeepMaterial::Water;
    const std::optional<DeepCellId> room = world.room_at(*hit);
    if (!room) return std::nullopt;
    return Aim{*hit, *room, water || !walker.occupies(world, camera, *room)};
}

/// Puts the cell chosen in the palette against what was hit, or takes away
/// the cell hit, or a ball around there. Nothing solid goes where the body is.
/// How it sounds, if it did.
std::optional<CellSound> use_tool(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                                  const CellTool& tool) {
    const std::optional<Aim> aim = aim_at(world, camera, walker, tool);
    if (!aim || !aim->allowed) return std::nullopt;
    if (!tool.erase) {
        const auto material = static_cast<std::uint8_t>(tool.material);
        if (!world.changes().put_meanwhile(aim->cell, material)) return std::nullopt;
        return CellSound{.put = true};
    }
    const bool many = tool.erase_m > 0.0;
    const bool done = many ? world.changes().fill_meanwhile(aim->hit.point, 0.5 * tool.erase_m, kAir)
                           : world.changes().put_meanwhile(aim->cell, kAir);
    return done ? std::optional(CellSound{.many = many}) : std::nullopt;
}

}  // namespace

void draw_target(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool) {
    const std::optional<Aim> aim = aim_at(world, camera, walker, tool);
    if (!aim) return;
    if (!tool.erase) {
        draw_grid(camera, grid_around(world.ball(), aim->cell),
                  world.ball().quad(aim->cell).middle() * world.ball().boundary(aim->cell.shell));
        const Color color = aim->allowed ? kPutColor : kBlockedColor;
        draw_faces(camera, faces_seen(world.ball(), aim->cell, camera.eye), color);
        draw_outline(camera, cell_outline(world.ball(), aim->cell, camera.eye), color);
        return;
    }
    const auto open = [&](const Vec3& p) {
        const std::uint8_t holds = world.contents(p);
        return holds == kAir || holds == kWater;
    };
    draw_outline(camera, cell_outline(world.ball(), aim->cell, camera.eye, open), kEraseColor);
    if (tool.erase_m > 0.0) {
        draw_outline(camera, ball_outline(aim->hit.point, 0.5 * tool.erase_m, camera.eye), kEraseColor);
    }
}

bool edit(DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker, const CellTool& tool,
          std::optional<CellSound>& sound) {
    const Vec3 ahead = camera.frame().ahead;
    bool changed = false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        sound = use_tool(world, camera, walker, tool);
        changed = sound.has_value();
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
        const auto hit = world.cast(camera.eye, ahead, kEditReachM);
        if (hit && world.changes().fill_meanwhile(hit->before, kWaterRadius, kWater)) {
            sound = CellSound{.put = true, .many = true};
            changed = true;
        }
    }
    return changed;
}

std::optional<Blast> blow_up(DeepWorld& world, const DeepCamera& camera) {
    if (!IsKeyPressed(KEY_X)) return std::nullopt;
    const auto hit = world.cast_to_dig(camera.eye, camera.frame().ahead, kBlastReachM);
    if (!hit) return std::nullopt;
    const bool large = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    const Blast blast{hit->before, large ? kLargeChargeKg : kChargeKg};
    world.changes().explode_meanwhile(blast.place, blast.kg);
    return blast;
}

}  // namespace sphorex::viewer
