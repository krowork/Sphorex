#include "sphorex/procgen/deep_climate.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace sphorex::procgen {

double sinusoid_warmth(double mean_c, double half_range_c) {
    if (!(half_range_c > 0.0)) return std::max(0.0, mean_c);
    const double x = mean_c / half_range_c;
    if (x >= 1.0) return mean_c;
    if (x <= -1.0) return 0.0;
    // Over the part of the turn where it is above 0: m + a·sin θ for
    // sin θ > −x, a share (π/2 + asin x)/π of it.
    return (mean_c * (0.5 * std::numbers::pi + std::asin(x)) + half_range_c * std::sqrt(1.0 - x * x)) /
           std::numbers::pi;
}

struct DeepClimate::Built {
    SphereField mean, half, rain, ice;
    double lapse = 0.0;
    double pet = 0.0;

    static Built of(const PlanetModels& models) {
        if (!models.climate_planet || !models.climate || !models.biomes) {
            throw std::invalid_argument("DeepClimate: the models need a planet, a climate and biomes");
        }
        const climate::ClimateMap& map = models.climate.map();
        const terrain::VoxelPlanet& planet = *models.climate_planet;
        const auto& columns = planet.columns();
        const double lapse = map.params().lapse_rate_k_per_km;
        const double to_mm_day = 1000.0 / map.year_days();
        const VertexField<double> rain =
            map.mesh().at_vertices(models.climate.precipitation().annual_precipitation_m());
        std::vector<double> mean(columns.size()), half(columns.size()), wet(columns.size()), ice(columns.size());
        for (ColumnIndex c{0}; c < columns.size(); ++c) {
            const climate::ClimateMap::ColumnYear year = map.column_year(c);
            double cooling = 0.0;
            if (map.column_is_land(c)) {
                ice[c] = map.land_ice_m(map.column_cell(c));
                const double height_km = std::max(0.0, columns[c].terrain.elevation_km - planet.sea_level_km());
                cooling = lapse * (height_km + ice[c] / 1000.0);  // as ClimateMap::height_cooling()
            }
            mean[c] = year.mean + cooling;
            half[c] = 0.5 * (year.max - year.min);
            wet[c] = to_mm_day * map.column_vertex_field(c, rain);
        }
        // Column c is cell c of the mesh of the planet's depth (both in
        // surface_cells() order).
        const auto mesh = std::make_shared<const SurfaceMesh>(planet.grid().depth());
        return {SphereField::of_cells(mesh, mean), SphereField::of_cells(mesh, half), SphereField::of_cells(mesh, wet),
                SphereField::of_cells(mesh, ice), lapse, models.config.rivers.pet_mm_per_day_per_k};
    }
};

DeepClimate::DeepClimate(const PlanetModels& models) : DeepClimate(Built::of(models)) {}

DeepClimate::DeepClimate(Built built)
    : mean_c_(std::move(built.mean)),
      half_range_c_(std::move(built.half)),
      precipitation_(std::move(built.rain)),
      ice_m_(std::move(built.ice)),
      lapse_(built.lapse),
      pet_(built.pet) {}

surface::BiomeClimate DeepClimate::climate_at(const Vec3& dir, double elevation_m) const {
    const SphereField::Point p = mean_c_.locate(dir);  // the fields share their mesh
    const double ice = std::max(0.0, ice_m_.at(p));
    const double mean = mean_c_.at(p) - lapse_ * (std::max(0.0, elevation_m) + ice) / 1000.0;
    const double half = std::max(0.0, half_range_c_.at(p));
    const double warmth = sinusoid_warmth(mean, half);
    return {mean, mean + half, warmth, std::max(0.0, precipitation_.at(p)), pet_ * warmth, ice >= kIceSheetM};
}

}  // namespace sphorex::procgen
