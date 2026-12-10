// Planets and helpers shared by the tests of the terrain, the star, the climate and procgen.
#pragma once

#include <sphorex/procgen.hpp>

#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>

namespace sphorex_test {

inline sphorex::star::StarSystemParams fixed_star_system() {
    sphorex::star::StarSystemParams p;
    p.random = false;
    return p;
}

/// (With less sea the default planet's continents stand ~3 km above it:
/// high, snowy plateaus.)
inline sphorex::terrain::VoxelPlanet climate_test_planet(double ocean) {
    using namespace sphorex::terrain;
    const TectonicPlanet tectonics(TectonicParams{});
    VoxelPlanetParams vp;
    vp.grid.depth = 6;
    vp.grid.num_shells = 24;
    vp.sea = SeaLevel::ocean_fraction(ocean);
    return VoxelPlanet(tectonics, vp);
}

/// climate_test_planet(0.7) under fixed_star_system(), with its climate and
/// its precipitation, all of them with the default parameters.
struct TestWorld {
    std::shared_ptr<const sphorex::terrain::VoxelPlanet> planet;
    sphorex::star::StarSystem star;
    std::shared_ptr<const sphorex::climate::ClimateMap> climate;
    std::shared_ptr<const sphorex::climate::Precipitation> precipitation;
};

/// Solved by the first test that asks for it, and shared by the others.
inline const TestWorld& test_world() {
    using namespace sphorex::terrain;
    using namespace sphorex::climate;
    static const TestWorld world = [] {
        const auto planet = std::make_shared<const VoxelPlanet>(climate_test_planet(0.7));
        const sphorex::star::StarSystem star(fixed_star_system());
        const auto climate = std::make_shared<const ClimateMap>(*planet, star, ClimateParams{});
        const auto precipitation = std::make_shared<const Precipitation>(*climate, star, PrecipitationParams{});
        // The tests index one with the other's cells.
        if (precipitation->cell_count() != climate->cell_count()) {
            throw std::runtime_error("precipitation: wrong mesh");
        }
        return TestWorld{planet, star, climate, precipitation};
    }();
    return world;
}

/// The clouds of test_world(), from the seed 42.
inline const std::shared_ptr<const sphorex::climate::CloudField>& test_clouds() {
    using namespace sphorex::climate;
    static const std::shared_ptr<const CloudField> clouds =
        std::make_shared<const CloudField>(test_world().climate, test_world().precipitation, CloudParams{}, 42);
    return clouds;
}

/// A sample of the clouds with these values and the rest by default.
inline sphorex::climate::CloudField::Sample cloud_sample(double cover, double cell_cover, double water_mm,
                                                         double humidity) {
    sphorex::climate::CloudField::Sample out;
    out.cover = cover;
    out.cell_cover = cell_cover;
    out.cloud_water_mm = water_mm;
    out.humidity = humidity;
    return out;
}

/// Area-weighted mean of a cell value over a latitude range (degrees, |lat|).
template <typename F>
double band_mean(const sphorex::climate::ClimateMap& m, double from_deg, double to_deg, F value) {
    double sum = 0.0;
    double area = 0.0;
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        const double lat = std::abs(m.cell_latitude(i)) * 180.0 / sphorex::kPi;
        if (lat < from_deg || lat >= to_deg) continue;
        sum += m.cell_area(i) * value(i);
        area += m.cell_area(i);
    }
    return area > 0.0 ? sum / area : 0.0;
}

}  // namespace sphorex_test
