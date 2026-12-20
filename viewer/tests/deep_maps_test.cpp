// Tests of the maps of the climate shown from orbit (no window or GPU required).
#include "deep_camera.hpp"
#include "deep_maps.hpp"
#include "test_framework.hpp"

#include <sphorex/procgen.hpp>

#include <cmath>
#include <numbers>
#include <set>
#include <string>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

constexpr double kT = 100.25;  // days: some time of the year

/// A coarse planet with the default parameters, shared by the tests.
const procgen::PlanetModels& planet() {
    static const procgen::PlanetModels models = [] {
        procgen::PlanetConfig config;
        config.voxels.grid = {.radius = 1.0, .r_min = 0.7, .num_shells = 24, .radial_mode = RadialMode::Linear,
                              .depth = 5};
        config.climate.grid_depth = 3;  // a coarse climate keeps it quick
        return procgen::build_planet_models(config);
    }();
    return models;
}

}  // namespace

TEST_CASE(climate_layers_by_name) {
    for (int i = 0; i < kClimateLayerCount; ++i) {
        const auto layer = static_cast<ClimateLayer>(i);
        CHECK(layer_named(layer_name(layer)) == layer);
    }
    CHECK(!layer_named("pressure"));
    // M goes through them all and back to none.
    std::set<ClimateLayer> seen;
    ClimateLayer layer = ClimateLayer::None;
    for (int i = 0; i < kClimateLayerCount; ++i) {
        seen.insert(layer);
        layer = next_layer(layer);
    }
    CHECK(layer == ClimateLayer::None && seen.size() == kClimateLayerCount);
    CHECK(has_flow(ClimateLayer::Wind) && has_flow(ClimateLayer::Currents) && !has_flow(ClimateLayer::Rain));
}

TEST_CASE(climate_layer_scales_and_colours) {
    for (int i = 1; i < kClimateLayerCount; ++i) {
        const auto layer = static_cast<ClimateLayer>(i);
        const LayerScale s = layer_scale(layer);
        CHECK(s.most > s.least);
        for (const double p : {0.0, 0.3, 0.5, 1.0}) CHECK_NEAR(s.position(s.value_at(p)), p, 1e-12);
        // Out of the scale, the colours of its ends.
        CHECK(layer_colour(layer, s.least - 100.0) == layer_colour(layer, s.least));
        CHECK(layer_colour(layer, s.most + 100.0) == layer_colour(layer, s.most));
        CHECK(!(layer_colour(layer, s.least) == layer_colour(layer, s.most)));
    }
    // The rain's small values are spread wider: 4 of 16 mm a day is half way.
    CHECK_NEAR(layer_scale(ClimateLayer::Rain).position(4.0), 0.5, 1e-12);
    // Hot is red, cold is blue.
    const Rgb hot = layer_colour(ClimateLayer::Temperature, 38.0);
    const Rgb cold = layer_colour(ClimateLayer::Temperature, -30.0);
    CHECK(hot.r > hot.b && cold.b > cold.r);
}

TEST_CASE(project_matches_the_window) {
    DeepCamera camera;
    camera.eye = {0.0, 0.0, 10.0};
    camera.pitch = -0.5 * std::numbers::pi;  // straight down, at the origin
    const auto centre = project(camera, {0.0, 0.0, 0.0}, 1.5);
    CHECK(centre && std::abs(centre->x) < 1e-12 && std::abs(centre->y) < 1e-12);
    // A point at the top edge of the view: half the field of view up.
    const DeepCamera::Frame f = camera.frame();
    const double half = std::tan(0.5 * camera.fovy);
    const auto top = project(camera, camera.eye + (f.ahead + f.up * half) * 3.0, 1.5);
    CHECK(top && std::abs(top->x) < 1e-9 && std::abs(top->y - 1.0) < 1e-9);
    // Behind the eye: nowhere.
    CHECK(!project(camera, camera.eye - f.ahead, 1.5));
}

TEST_CASE(climate_maps_follow_the_model) {
    ClimateMaps maps(planet().climate, 7);
    CHECK(maps.points().size() == maps.cell_count() * ClimateMaps::kCellPoints);
    CHECK(ClimateMaps::cell_triangles().size() == ClimateMaps::kSplit * ClimateMaps::kSplit);
    for (const Vec3& p : maps.points()) CHECK_NEAR(p.length(), 1.0, 1e-9);

    maps.set_layer(ClimateLayer::Temperature);
    maps.update(kT);
    // At a cell's middle, near the model's temperature there (the vertices
    // average the cells around).
    const climate::ClimateMap& map = planet().climate.map();
    double off = 0.0;
    for (std::size_t i = 0; i < map.cell_count(); ++i) {
        const Vec3 c = map.mesh().centroid(i).normalized();
        off += std::abs(maps.value_at(c) - map.cell_temperature(kT, MeshCellIndex{i}));
    }
    CHECK(off / static_cast<double>(map.cell_count()) < 5.0);
    // The equator is warmer than the poles.
    CHECK(maps.value_at({1.0, 0.0, 0.0}) > maps.value_at({0.0, 0.0, 1.0}));
    CHECK(maps.tracers().empty());
}

TEST_CASE(climate_map_tracers_drift_with_the_wind) {
    ClimateMaps maps(planet().climate, 7);
    maps.set_layer(ClimateLayer::Wind);
    maps.update(kT);
    CHECK(maps.tracers().size() == ClimateMaps::kWindTracers);
    // Their trails are whole, but for those born meanwhile.
    std::size_t whole = 0;
    for (const Tracer& t : maps.tracers()) whole += t.length == Tracer::kTrail ? 1u : 0u;
    CHECK(whole > maps.tracers().size() / 4);
    // A tracer's last step goes along the flow where it was.
    const auto before = std::vector<Tracer>(maps.tracers().begin(), maps.tracers().end());
    maps.advance(ClimateMaps::kStepS);
    int along = 0, moved = 0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const Tracer& t = maps.tracers()[i];
        if (t.length < 2 || before[i].trail[0] != t.trail[1]) continue;  // born again
        const Vec3 flow = maps.flow_at(t.trail[1]);
        const Vec3 step = t.trail[0] - t.trail[1];
        if (flow.length() < 0.5 || step.length() == 0.0) continue;
        ++moved;
        along += dot(flow, step) > 0.0 ? 1 : 0;
    }
    CHECK(moved > 100 && along == moved);
}

TEST_CASE(climate_map_currents_stay_at_sea) {
    ClimateMaps maps(planet().climate, 7);
    maps.set_layer(ClimateLayer::Currents);
    maps.update(kT);
    for (int i = 0; i < 30; ++i) maps.advance(ClimateMaps::kStepS);
    int on_land = 0;
    for (const Tracer& t : maps.tracers()) on_land += maps.land_at(t.trail[0]) > 0.6 ? 1 : 0;
    CHECK(on_land == 0);
    // The map is clear over the land.
    float least = 1.0f;
    for (const float o : maps.opacity()) least = std::min(least, o);
    CHECK(least == 0.0f);
}
