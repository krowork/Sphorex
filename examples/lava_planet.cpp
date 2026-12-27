// Sphorex example — a deep planet with a ground of one's own: lava on the high
// mountains, a material that the library does not have, where nothing grows.
// See docs/extending.md.
#include <sphorex/procgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace sphorex;
using namespace sphorex::terrain;

namespace {

constexpr DeepMaterial kLava = own_material(0);
constexpr double kLavaM = 1'500.0;  // over the sea level

/// Another surface, with lava from kLavaM up.
class LavaSurface final : public DeepSurface {
public:
    explicit LavaSurface(std::shared_ptr<const DeepSurface> under) : under_(std::move(under)) {}

    GroundLayers layers(const Vec3& dir, double elevation_m, const Vec3& normal) const override {
        if (elevation_m >= kLavaM) return {.top = kLava, .under = kLava, .under_m = kDeepM};
        return under_->layers(dir, elevation_m, normal);
    }
    // At least as much as any layers() gives.
    double max_under_m() const override { return std::max(kDeepM, under_->max_under_m()); }
    // Edits made over other ground are refused by this name: change it with
    // what the surface does.
    std::string name() const override { return "lava 1 over " + under_->name(); }

private:
    static constexpr double kDeepM = 3.0;
    std::shared_ptr<const DeepSurface> under_;
};

/// Another cover, with nothing on the lava, at any distance.
class NothingOnLava final : public DeepCover {
public:
    explicit NothingOnLava(std::shared_ptr<const DeepCover> rest) : rest_(std::move(rest)) {}

    double max_over_m(double highest_m) const override { return rest_->max_over_m(highest_m); }
    double reach_m() const override { return rest_->reach_m(); }
    void places(const Vec3& centre, double angle, std::vector<CoverPlace>& out) const override {
        rest_->places(centre, angle, out);
    }
    std::vector<CoverCell> grow(const DeepBall& ball, double sea_radius, const CoverPlace& place, int level,
                                CoverProbe& probe) const override {
        if (probe.ground(place.foot, level).elevation_m >= kLavaM) return {};
        return rest_->grow(ball, sea_radius, place, level, probe);
    }
    std::optional<CoverCanopy> canopy(const Vec3& corner, double elevation_m, double damp) const override {
        if (elevation_m >= kLavaM) return std::nullopt;
        return rest_->canopy(corner, elevation_m, damp);
    }
    DeepMaterial far_top(const Vec3& dir, double elevation_m, double damp, DeepMaterial top) const override {
        return top == kLava ? kLava : rest_->far_top(dir, elevation_m, damp, top);
    }
    std::string name() const override { return "none on lava 1, " + rest_->name(); }

private:
    std::shared_ptr<const DeepCover> rest_;
};

}  // namespace

int main() {
    // Coarse models and no running water, to be quick.
    procgen::PlanetConfig config;
    config.columns.depth = 5;
    config.climate.grid_depth = 3;
    procgen::DeepPlanetConfig deep;
    deep.carved = false;
    deep.rivers.min_discharge_m3s = -1.0;

    const procgen::DeepPlanetParts parts{
        .surface = [](const procgen::DeepPlanet&, std::shared_ptr<const DeepSurface> standard) {
            return std::make_shared<const LavaSurface>(std::move(standard));
        },
        .cover = [](const procgen::DeepPlanet&, std::shared_ptr<const DeepCover> standard)
            -> std::shared_ptr<const DeepCover> {
            if (!standard) return nullptr;  // DeepPlanetConfig::cover is 0
            return std::make_shared<const NothingOnLava>(std::move(standard));
        }};
    const procgen::DeepPlanet planet = procgen::build_deep_planet(config, deep, {}, nullptr, {}, parts);
    const DeepTerrain& terrain = *planet.terrain;

    // The highest of some places all over the planet, on a spiral.
    constexpr int kPlaces = 4'000;
    Vec3 highest{0.0, 0.0, 1.0};
    int lava = 0;
    for (int i = 0; i < kPlaces; ++i) {
        const double z = 1.0 - (2.0 * i + 1.0) / kPlaces;
        const double turn = std::numbers::pi * (3.0 - std::sqrt(5.0)) * i;
        const double r = std::sqrt(1.0 - z * z);
        const Vec3 dir{r * std::cos(turn), r * std::sin(turn), z};
        const double elevation = terrain.elevation(dir, 0);
        if (terrain.layers(dir, elevation).top == kLava) ++lava;
        if (elevation > terrain.elevation(highest, 0)) highest = dir;
    }
    std::printf("lava on %.1f%% of the planet\n", 100.0 * lava / kPlaces);

    // The chunk of cells of a metre there, as an engine would ask for it.
    const double top_m = terrain.elevation(highest, 0);
    const std::optional<DeepCellId> cell = terrain.ball().locate(highest * (terrain.sea_radius() + top_m - 1.0));
    if (!cell) return 1;
    const ChunkCells cells = terrain.generate(terrain.ball().geometry(terrain.ball().chunk_of(*cell, 0)));
    const auto of_lava = std::ranges::count(cells.cells, static_cast<std::uint8_t>(kLava));
    std::printf("%td cells of lava in the chunk on its top, at %.0f m\n", of_lava, top_m);
    return lava > 0 && of_lava > 0 ? 0 : 1;
}
