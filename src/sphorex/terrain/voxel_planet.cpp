#include "sphorex/terrain/voxel_planet.hpp"
#include "../parallel.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex::terrain {

const char* to_string(Material material) {
    switch (material) {
        case Material::Air: return "air";
        case Material::Water: return "water";
        case Material::Rock: return "rock";
    }
    return "?";
}

namespace {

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

VoxelTerrain::VoxelTerrain(const TectonicPlanet& tectonics, const VoxelTerrainParams& params)
    : params_(params),
      tectonics_(std::make_shared<const TectonicPlanet>(tectonics)),
      grid_(params.grid),
      planet_radius_km_(tectonics.params().planet_radius_km) {
    if (!params.fit_elevation_range && !(params.max_elevation_km > params.min_elevation_km)) {
        throw std::invalid_argument("max_elevation_km must be greater than min_elevation_km");
    }
    if (!(params.sky_km >= 0.0)) throw std::invalid_argument("sky_km must not be negative");
    if (!(params.equalization >= 0.0 && params.equalization <= 1.0)) {
        throw std::invalid_argument("equalization must be in [0, 1]");
    }

    // 1) Sample every column.
    const SurfaceTiling mesh(grid_.depth());
    columns_.resize(mesh.size());
    area_.resize(mesh.size());
    double total_area = 0.0;
    detail::in_parallel(mesh.size(), [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            Column& c = columns_[i];
            c.surface = mesh.cells()[i];
            c.neighbors = mesh.neighbors(i);
            c.terrain = tectonics.sample(mesh.centroid(i));
            area_[i] = mesh.area(i);
        }
    });
    for (std::size_t i = 0; i < mesh.size(); ++i) {
        total_area += area_[i];
        if (columns_[i].terrain.crust == CrustType::Continental) continental_fraction_ += area_[i];
    }
    continental_fraction_ /= total_area;
    for (double& a : area_) a /= total_area;
    total_area = 1.0;

    // 2) Elevation range, then the rock in every column.
    if (params.fit_elevation_range) {
        const auto [lo, hi] = std::minmax_element(columns_.begin(), columns_.end(), [](const Column& a, const Column& b) {
            return a.terrain.elevation_km < b.terrain.elevation_km;
        });
        min_elevation_ = lo->terrain.elevation_km;
        max_elevation_ = hi->terrain.elevation_km;
        if (!(max_elevation_ > min_elevation_)) max_elevation_ = min_elevation_ + 1.0;  // perfectly flat
    } else {
        min_elevation_ = params.min_elevation_km;
        max_elevation_ = params.max_elevation_km;
    }
    // Area-weighted distribution of the elevations (for equalization).
    {
        const std::vector<Height> order = sorted_heights(columns_);
        sorted_elevations_.reserve(order.size());
        cumulative_area_.reserve(order.size());
        double before = 0.0;
        for (const auto& [elevation_km, i] : order) {
            sorted_elevations_.push_back(elevation_km);
            cumulative_area_.push_back((before + 0.5 * area_[i]) / total_area);
            before += area_[i];
        }
    }
    // The elevations of the shells, now that the map is known.
    const RadialLayers& layers = grid_.layers();
    for (std::uint32_t k = 0; k <= layers.num_shells(); ++k) {
        boundary_elevation_.push_back(elevation_of(layers.boundary(k)));
    }
    for (std::uint32_t s = 0; s < layers.num_shells(); ++s) {
        const auto [ri, ro] = layers.shell_interval(s);
        shell_elevation_.push_back(elevation_of(0.5 * (ri + ro)));
    }
    detail::in_parallel(columns_.size(), [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            Column& c = columns_[i];
            c.rock_shells = rock_shells_of(c.terrain.elevation_km);
        }
    });
    // The area of the rock of each height, summed up: the sea's slider asks
    // for it at every frame, and a fine grid has millions of columns.
    flooded_.assign(layers.num_shells() + 2, 0.0);
    for (std::size_t i = 0; i < columns_.size(); ++i) flooded_[columns_[i].rock_shells + 1] += area_[i];
    for (std::size_t k = 1; k < flooded_.size(); ++k) flooded_[k] += flooded_[k - 1];
}

std::uint32_t VoxelTerrain::shells_below_radius(double r) const {
    const RadialLayers& layers = grid_.layers();
    // By bisection: every column looks up its ground.
    std::uint32_t first = 0;
    std::uint32_t end = layers.num_shells();
    while (first < end) {
        const std::uint32_t middle = first + (end - first) / 2;
        const auto [ri, ro] = layers.shell_interval(middle);
        if (0.5 * (ri + ro) >= r) end = middle;
        else first = middle + 1;
    }
    return first;
}

std::uint32_t VoxelTerrain::rock_shells_of(double elevation_km) const {
    return std::max<std::uint32_t>(1, shells_below_radius(radius_of(elevation_km)));
}

std::uint32_t VoxelTerrain::rock_shells_at(const Vec3& dir) const {
    return rock_shells_of(tectonics_->sample(dir).elevation_km);
}

std::uint32_t VoxelTerrain::shells_below(double elevation_km) const {
    return shells_below_radius(radius_of(elevation_km));
}

double VoxelTerrain::area_below(double elevation_km) const {
    const auto& e = sorted_elevations_;
    if (e.empty() || elevation_km <= e.front()) return 0.0;
    if (elevation_km >= e.back()) return 1.0;
    const auto hi = static_cast<std::size_t>(std::upper_bound(e.begin(), e.end(), elevation_km) - e.begin());
    const std::size_t lo = hi - 1;
    const double span = e[hi] - e[lo];
    const double f = span > 0.0 ? (elevation_km - e[lo]) / span : 1.0;
    // Interpolate between the midpoints, reaching 0 and 1 at the extremes.
    const double c_lo = lo == 0 ? 0.0 : cumulative_area_[lo];
    const double c_hi = hi + 1 == e.size() ? 1.0 : cumulative_area_[hi];
    return c_lo + f * (c_hi - c_lo);
}

double VoxelTerrain::radius_of(double elevation_km) const {
    // The relief takes the share of the span its heights take of the grid's.
    const double span = top_elevation_km() - min_elevation_;
    const double ground = (max_elevation_ - min_elevation_) / span;
    double t = 0.0;
    if (elevation_km >= max_elevation_) {
        t = std::min(1.0, ground + (elevation_km - max_elevation_) / span);  // the sky, linear
    } else {
        const double linear =
            std::clamp((elevation_km - min_elevation_) / (max_elevation_ - min_elevation_), 0.0, 1.0);
        const double a = params_.equalization;
        t = ground * (a > 0.0 ? (1.0 - a) * linear + a * area_below(elevation_km) : linear);
    }
    return grid_.config().r_min + t * (grid_.config().radius - grid_.config().r_min);
}

double VoxelTerrain::elevation_of(double radius) const {
    const double span = top_elevation_km() - min_elevation_;
    const double ground = (max_elevation_ - min_elevation_) / span;
    const double t = (radius - grid_.config().r_min) / (grid_.config().radius - grid_.config().r_min);
    if (t >= ground) return max_elevation_ + (t - ground) * span;  // the sky (and beyond)
    if (params_.equalization <= 0.0 || t <= 0.0) return min_elevation_ + t * span;
    // radius_of is monotonic: invert it by bisection.
    double lo = min_elevation_;
    double hi = max_elevation_;
    for (int i = 0; i < 64; ++i) {
        const double mid = 0.5 * (lo + hi);
        (radius_of(mid) < radius ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

double VoxelTerrain::flooded_fraction(std::uint32_t count) const {
    return flooded_[std::min<std::size_t>(count, flooded_.size() - 1)];
}

std::optional<std::size_t> VoxelTerrain::column_index(CellId id) const {
    if (!id.is_valid() || id.depth() != grid_.depth()) return std::nullopt;
    return surface_index(id);  // the columns follow surface_cells(depth)
}

std::size_t VoxelTerrain::column_at(const Vec3& dir) const {
    return surface_index(locate_surface(dir, grid_.depth()));
}

double VoxelTerrain::km_per_shell() const {
    return (top_elevation_km() - min_elevation_km()) / static_cast<double>(grid_.layers().num_shells());
}

namespace {

void check_sea(const SeaLevel& sea) {
    if (sea.mode == SeaLevel::Mode::OceanFraction && !(sea.value >= 0.0 && sea.value <= 1.0)) {
        throw std::invalid_argument("ocean fraction must be in [0, 1]");
    }
}

}  // namespace

VoxelPlanet::VoxelPlanet(std::shared_ptr<const VoxelTerrain> terrain, const SeaLevel& sea)
    : terrain_(std::move(terrain)), sea_(sea) {
    if (!terrain_) throw std::invalid_argument("VoxelPlanet: a terrain is required");
    check_sea(sea);
    // Always on a shell boundary, so it matches the voxels.
    flood(sea_shells_of(sea));
}

VoxelPlanet::VoxelPlanet(const TectonicPlanet& tectonics, const VoxelTerrainParams& params, const SeaLevel& sea)
    : VoxelPlanet((check_sea(sea), std::make_shared<const VoxelTerrain>(tectonics, params)), sea) {}

VoxelPlanet VoxelPlanet::with_sea_level(const SeaLevel& sea) const {
    check_sea(sea);
    VoxelPlanet out = *this;
    out.sea_ = sea;
    out.flood(sea_shells_of(sea));
    return out;
}

VoxelPlanet VoxelPlanet::with_sea_shells(std::uint32_t count) const {
    VoxelPlanet out = *this;
    out.flood(count);
    out.sea_ = SeaLevel::at_elevation(out.sea_level_km());
    return out;
}

void VoxelPlanet::flood(std::uint32_t count) {
    sea_shells_ = std::min(count, grid().layers().num_shells());
    ocean_fraction_ = terrain_->flooded_fraction(sea_shells_);
}

std::uint32_t VoxelPlanet::sea_shells_of(const SeaLevel& sea) const {
    if (sea.mode == SeaLevel::Mode::Elevation) return terrain_->shells_below(sea.value);
    // The flooded fraction grows with the sea level: keep the closest one.
    std::uint32_t chosen = 0;
    double best = 2.0;
    for (std::uint32_t count = 0; count <= grid().layers().num_shells(); ++count) {
        const double err = std::abs(terrain_->flooded_fraction(count) - sea.value);
        if (err < best) {
            best = err;
            chosen = count;
        }
    }
    return chosen;
}

double VoxelPlanet::sea_radius() const { return grid().layers().boundary(sea_shells_); }

Material VoxelPlanet::material(CellId id) const {
    const auto index = column_index(id);
    if (!index || id.shell() >= grid().layers().num_shells()) {
        throw std::out_of_range("VoxelPlanet::material: cell outside the grid");
    }
    return material(columns()[*index], id.shell());
}

}  // namespace sphorex::terrain
