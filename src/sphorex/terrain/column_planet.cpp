#include "sphorex/terrain/column_planet.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex::terrain {

namespace {

/// Where the sea stands over the highest column when it floods them all (km).
constexpr double kOverAllKm = 0.001;

/// The elevation of a column, and which one it is.
using Height = std::pair<double, std::size_t>;

/// The columns by elevation (and by index where it is the same).
std::vector<Height> sorted_heights(const std::vector<Column>& columns) {
    // Runs sorted on several threads, then merged two by two.
    constexpr std::size_t kRuns = 16;
    const std::size_t n = columns.size();
    auto bound = [n](std::size_t run) { return static_cast<std::ptrdiff_t>(n * run / kRuns); };
    std::vector<Height> sorted(n);
    std::vector<Height> merged(n);
    detail::in_parallel(n, [&](const detail::Part& part) {
        const auto [first, last] = part.items(kRuns);
        for (std::size_t run = first; run < last; ++run) {
            for (auto i = static_cast<std::size_t>(bound(run)); i < static_cast<std::size_t>(bound(run + 1)); ++i) {
                sorted[i] = {columns[i].terrain.elevation_km, i};
            }
            std::sort(sorted.begin() + bound(run), sorted.begin() + bound(run + 1));
        }
    });
    for (std::size_t width = 1; width < kRuns; width *= 2) {
        detail::in_parallel(n, [&](const detail::Part& part) {
            const auto [first, last] = part.items(kRuns / (2 * width));
            for (std::size_t pair = first; pair < last; ++pair) {
                const std::size_t run = 2 * width * pair;
                const auto middle = sorted.begin() + bound(run + width);
                std::merge(sorted.begin() + bound(run), middle, middle, sorted.begin() + bound(run + 2 * width),
                           merged.begin() + bound(run));
            }
        });
        sorted.swap(merged);
    }
    return sorted;
}

}  // namespace

ColumnTerrain::ColumnTerrain(const TectonicPlanet& tectonics, const ColumnTerrainParams& params)
    : params_(params), planet_radius_km_(tectonics.params().planet_radius_km) {
    if (!params.fit_elevation_range && !(params.max_elevation_km > params.min_elevation_km)) {
        throw std::invalid_argument("max_elevation_km must be greater than min_elevation_km");
    }

    // Sample every column.
    const SurfaceTiling mesh(params.depth);
    columns_.resize(mesh.size());
    detail::in_parallel(mesh.size(), [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            Column& c = columns_[i];
            c.surface = mesh.cells()[i];
            c.neighbors = mesh.neighbors(i);
            c.terrain = tectonics.sample(mesh.centroid(i));
            if (!params.fit_elevation_range) {
                c.terrain.elevation_km =
                    std::clamp(c.terrain.elevation_km, params.min_elevation_km, params.max_elevation_km);
            }
        }
    });
    double total_area = 0.0;
    for (std::size_t i = 0; i < mesh.size(); ++i) {
        total_area += mesh.area(i);
        if (columns_[i].terrain.crust == CrustType::Continental) continental_fraction_ += mesh.area(i);
    }
    continental_fraction_ /= total_area;

    // The area under each elevation, summed up from the lowest column.
    sorted_elevations_.reserve(columns_.size());
    flooded_.reserve(columns_.size() + 1);
    flooded_.push_back(0.0);
    double area = 0.0;
    for (const auto& [elevation_km, i] : sorted_heights(columns_)) {
        sorted_elevations_.push_back(elevation_km);
        area += mesh.area(i);
        flooded_.push_back(area / total_area);
    }
    flooded_.back() = 1.0;
}

std::size_t ColumnTerrain::column_at(const Vec3& dir) const { return surface_index(locate_surface(dir, depth())); }

double ColumnTerrain::flooded_fraction(double elevation_km) const {
    const auto& e = sorted_elevations_;
    return flooded_[static_cast<std::size_t>(std::lower_bound(e.begin(), e.end(), elevation_km) - e.begin())];
}

double ColumnTerrain::level_flooding(double fraction) const {
    const auto& e = sorted_elevations_;
    const std::size_t n = e.size();
    const auto found = static_cast<std::size_t>(std::lower_bound(flooded_.begin(), flooded_.end(), fraction) -
                                                flooded_.begin());
    // Of the numbers of columns that a level can flood (columns as high as
    // one another flood together), the nearest under and over it.
    std::size_t under = std::min(found, n);
    std::size_t over = under;
    if (under > 0 && flooded_[under] > fraction) --under;
    if (under > 0 && under < n) {
        under = static_cast<std::size_t>(std::lower_bound(e.begin(), e.end(), e[under]) - e.begin());
    }
    if (over > 0 && over < n) {
        over = static_cast<std::size_t>(std::upper_bound(e.begin(), e.end(), e[over - 1]) - e.begin());
    }
    const std::size_t count = fraction - flooded_[under] <= flooded_[over] - fraction ? under : over;
    if (count == 0) return e.front();
    if (count == n) return e.back() + kOverAllKm;
    // Rounding may leave the middle of two close ones on the lower, which would then stay dry.
    const double middle = 0.5 * (e[count - 1] + e[count]);
    return middle > e[count - 1] ? middle : e[count];
}

namespace {

void check_sea(const SeaLevel& sea) {
    if (sea.mode == SeaLevel::Mode::OceanFraction && !(sea.value >= 0.0 && sea.value <= 1.0)) {
        throw std::invalid_argument("ocean fraction must be in [0, 1]");
    }
    if (!std::isfinite(sea.value)) throw std::invalid_argument("the sea level must be finite");
}

}  // namespace

ColumnPlanet::ColumnPlanet(std::shared_ptr<const ColumnTerrain> terrain, const SeaLevel& sea)
    : terrain_(std::move(terrain)), sea_(sea) {
    if (!terrain_) throw std::invalid_argument("ColumnPlanet: a terrain is required");
    check_sea(sea);
    sea_level_km_ = sea.mode == SeaLevel::Mode::Elevation ? sea.value : terrain_->level_flooding(sea.value);
    ocean_fraction_ = terrain_->flooded_fraction(sea_level_km_);
}

ColumnPlanet::ColumnPlanet(const TectonicPlanet& tectonics, const ColumnTerrainParams& params, const SeaLevel& sea)
    : ColumnPlanet((check_sea(sea), std::make_shared<const ColumnTerrain>(tectonics, params)), sea) {}

ColumnPlanet ColumnPlanet::with_sea_level(const SeaLevel& sea) const { return ColumnPlanet(terrain_, sea); }

}  // namespace sphorex::terrain
