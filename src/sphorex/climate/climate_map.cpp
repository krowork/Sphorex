// ClimateMap: its mesh, its columns and what it answers. The climate is solved
// in climate_map_solver.cpp.
#include "sphorex/climate/climate_map.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sphorex::climate {

namespace {

constexpr detail::Require require{"climate map"};

void check_params(const ClimateParams& p) {
    detail::check_climate_params(require, p);
    require(p.land_heat_capacity_m > 0.0, "land_heat_capacity_m must be positive");
    require(p.coast_exchange_wm2k >= 0.0, "coast_exchange_wm2k must not be negative");
    require(p.sea_ice_conductivity_wmk > 0.0, "sea_ice_conductivity_wmk must be positive");
    require(p.sea_ice_albedo_thickness_m > 0.0, "sea_ice_albedo_thickness_m must be positive");
    require(p.thin_ice_m > 0.0, "thin_ice_m must be positive");
    require(p.sea_ice_max_m > p.thin_ice_m, "sea_ice_max_m must exceed thin_ice_m");
    require(p.albedo_land >= 0.0 && p.albedo_land <= 1.0, "albedo_land must be in [0, 1]");
    require(p.grid_depth >= 0 && p.grid_depth <= 10, "grid_depth must be in [0, 10]");
    require(p.cloud_reference_cover >= 0.0 && p.cloud_reference_cover <= 1.0, "cloud_reference_cover must be in [0, 1]");
    require(p.cloud_albedo >= 0.0 && p.cloud_albedo < 1.0, "cloud_albedo must be in [0, 1)");
    require(p.cloud_greenhouse_wm2 >= 0.0, "cloud_greenhouse_wm2 must not be negative");
}

}  // namespace

ClimateMap::ClimateMap(const terrain::VoxelPlanet& planet, const star::StarSystem& star, const ClimateParams& params,
                       const ClimateInputs& inputs)
    : params_(params), star_(star), year_days_(star.year_days()), planet_radius_km_(planet.planet_radius_km()) {
    check_params(params_);
    per_ice_transition_ = 1.0 / params_.ice_transition_k;
    per_ice_thickness_ = 1.0 / params_.sea_ice_albedo_thickness_m;
    build_mesh(planet, inputs);
    link_columns(planet, inputs.warm_start);
    solve(star, inputs.warm_start);
    year_statistics();
    fill_vertices();
}

void ClimateMap::build_mesh(const terrain::VoxelPlanet& planet, const ClimateInputs& inputs) {
    const auto& [warm_start, land_ice_m, cloud_cover, cloud_shade, cloud_greenhouse] = inputs;
    // The surface cells at the climate depth, with their neighbours and the
    // transport coupling K_e / A_i.
    const ClimateParams& p = params_;
    mesh_depth_ = std::min(p.grid_depth, planet.grid().depth());
    mesh_ = warm_start && warm_start->mesh_depth_ == mesh_depth_ ? warm_start->mesh_
                                                                 : std::make_shared<const SurfaceMesh>(mesh_depth_);
    const SurfaceMesh& mesh = *mesh_;
    const std::size_t n = mesh.size();
    require(land_ice_m.empty() || land_ice_m.size() == n, "land_ice_m must hold one value per mesh cell");
    require(cloud_cover.empty() || cloud_cover.size() == static_cast<std::size_t>(p.steps_per_year) * n,
            "cloud_cover must hold one value per snapshot and mesh cell");
    clouds_.assign(cloud_cover.begin(), cloud_cover.end());
    for (double& c : clouds_) c = std::clamp(c, 0.0, 1.0);
    require((cloud_shade.empty() && cloud_greenhouse.empty()) ||
                (cloud_shade.size() == clouds_.size() && cloud_greenhouse.size() == clouds_.size() && !clouds_.empty()),
            "cloud_shade and cloud_greenhouse must come with a cloud cover, one value per snapshot and mesh cell");
    // The clouds never send back more than 90 % of the starlight.
    const double most_shade = p.cloud_albedo > 0.0 ? 0.9 / p.cloud_albedo : 0.0;
    kind_shade_.assign(cloud_shade.begin(), cloud_shade.end());
    for (double& c : kind_shade_) c = std::clamp(c, 0.0, std::max(1.0, most_shade));
    kind_held_.assign(cloud_greenhouse.begin(), cloud_greenhouse.end());
    for (double& c : kind_held_) c = std::max(0.0, c);
    cells_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        cells_[i].latitude = latitude(mesh.centroid(i));
        cells_[i].area = mesh.area(i) / (4.0 * kPi);
        cells_[i].land_ice_m = land_ice_m.empty() ? 0.0 : std::max(0.0, land_ice_m[i]);
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            const SurfaceMesh::Edge& ed = mesh.edges()[mesh.cell_edges(i)[e]];
            cells_[i].coupling[e] = p.diffusion_wm2k * ed.length / ed.distance / mesh.area(i);
        }
    }
}

void ClimateMap::link_columns(const terrain::VoxelPlanet& planet, const ClimateMap* warm_start) {
    // Each column's cell and its interpolation weights, then whether it is
    // land or sea, and the cells' land share and height.
    const std::size_t n = cells_.size();
    const std::vector<terrain::Column>& cols = planet.columns();
    if (warm_start && warm_start->mesh_ == mesh_ && warm_start->column_count() == cols.size()) {
        columns_ = warm_start->columns_;  // as many columns: the same triangles
    } else {
        std::vector<ColumnLink> links(cols.size());
        detail::in_parallel(cols.size(), [&](const detail::Part& part) {
            for (std::size_t c = part.first(); c < part.last(); ++c) {
                const SurfaceCell& surface = cols[c].surface;
                CellId id = surface.id;
                while (id.depth() > mesh_depth_) id = id.parent();
                const std::size_t i = surface_index(id);
                links[c] = {i, mesh_->cell_vertices(i), mesh_->vertex_weights(i, surface.tri.centroid()),
                            surface.tri.area()};
            }
        });
        columns_ = std::make_shared<const std::vector<ColumnLink>>(std::move(links));
    }
    column_height_km_.resize(cols.size());
    std::vector<double> land_area(n, 0.0);
    std::vector<double> land_height(n, 0.0);
    std::vector<double> col_area(n, 0.0);
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const ColumnLink& link = (*columns_)[c];
        const bool land = planet.water_shells(cols[c]) == 0;
        const double height = land ? std::max(0.0, cols[c].terrain.elevation_km - planet.sea_level_km()) : -1.0;
        column_height_km_[c] = height;
        col_area[link.cell] += link.area;
        if (land) {
            land_area[link.cell] += link.area;
            land_height[link.cell] += link.area * height;
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        Cell& c = cells_[i];
        c.land = col_area[i] > 0.0 ? land_area[i] / col_area[i] : 0.0;
        c.land_height_km = land_area[i] > 0.0 ? land_height[i] / land_area[i] : 0.0;
        if (c.land == 0.0) c.land_ice_m = 0.0;
        land_area_ += c.area * c.land;
    }
}

void ClimateMap::year_statistics() {
    // Mean, range and permanent ice of the last year.
    const int steps = params_.steps_per_year;
    detail::in_parallel(cells_.size(), [&](const detail::Part& part) {
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            Cell& c = cells_[i];
            c.mean = 0.0;
            c.min = 1e300;
            c.max = -1e300;
            // The ice covers grow with the cold and the thickness: the least
            // of the year are those of the warmest land and the thinnest ice.
            double warmest_land = -1e300;
            double thinnest = 1e300;
            for (int k = 0; k < steps; ++k) {
                const double t = sample(k, i);
                c.mean += t / steps;
                c.min = std::min(c.min, t);
                c.max = std::max(c.max, t);
                warmest_land = std::max(warmest_land, land_sample(k, i));
                thinnest = std::min(thinnest, sea_ice_sample(k, i));
            }
            c.permanent_ice = c.land * land_ice_cover(c, warmest_land) + (1.0 - c.land) * sea_ice_cover(thinnest);
        }
    });
}

void ClimateMap::fill_vertices() {
    const std::size_t n = cells_.size();
    const auto steps = static_cast<std::size_t>(params_.steps_per_year);
    std::vector<double> land(n);
    std::vector<double> sea(n);
    for (std::size_t i = 0; i < n; ++i) {
        land[i] = cells_[i].land;
        sea[i] = 1.0 - cells_[i].land;
    }
    vertex_land_share_ = mesh_->at_vertices(land);
    vertex_sea_share_ = mesh_->at_vertices(sea);
    const std::size_t vertices = mesh_->vertices().size();
    vertex_land_.resize(steps * vertices);
    vertex_sea_.resize(steps * vertices);
    vertex_sea_ice_.resize(steps * vertices);
    detail::in_parallel(steps * n, [&](const detail::Part& part) {
        std::vector<double> field(n);
        const auto [first, last] = part.items(steps);
        auto fill = [&](const std::vector<double>& samples, const std::vector<double>& share,
                        std::vector<double>& out) {
            for (std::size_t k = first; k < last; ++k) {
                for (std::size_t i = 0; i < n; ++i) field[i] = share[i] * samples[k * n + i];
                const std::vector<double> at = mesh_->at_vertices(field);
                std::copy(at.begin(), at.end(), out.begin() + static_cast<std::ptrdiff_t>(k * vertices));
            }
        };
        fill(land_, land, vertex_land_);
        fill(sea_, sea, vertex_sea_);
        fill(sea_ice_, sea, vertex_sea_ice_);
    });
}

double ClimateMap::height_cooling(double height_km, double ice_m) const {
    return params_.lapse_rate_k_per_km * (height_km + ice_m / 1000.0);
}

double ClimateMap::land_ice_cover(const Cell& c, double land_temperature_c) const {
    const double surface = land_temperature_c - height_cooling(c.land_height_km, c.land_ice_m);
    return std::max(ice_cover(surface), ice_sheet_cover(c.land_ice_m));
}

double ClimateMap::land_surface_sample(int k, std::size_t i) const {
    const Cell& c = cells_[i];
    return land_sample(k, i) - height_cooling(c.land_height_km, c.land_ice_m);
}

double ClimateMap::sample(int k, std::size_t i) const {
    const double f = cells_[i].land;
    return f * land_sample(k, i) + (1.0 - f) * sea_sample(k, i);
}

detail::Moment ClimateMap::moment(double t_days) const {
    return detail::Moment::between_states(t_days, year_days_, params_.steps_per_year);
}

double ClimateMap::cell_temperature(double t_days, std::size_t i) const {
    return moment(t_days)([&](int k) { return sample(k, i); });
}

double ClimateMap::column_mean(int k, const ColumnLink& link, const std::vector<double>& field,
                               const std::vector<double>& share) const {
    const std::size_t first = static_cast<std::size_t>(k) * share.size();
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t v = 0; v < 3; ++v) {
        sum += link.weight[v] * field[first + link.vertex[v]];
        weight += link.weight[v] * share[link.vertex[v]];
    }
    // The column is land (or sea) itself, so its cell has some and so do the
    // cell's vertices.
    return sum / weight;
}

double ClimateMap::column_sample(int k, std::size_t column) const {
    // Land columns read the land of the nearby cells, sea columns their sea.
    const ColumnLink& link = (*columns_)[column];
    return column_height_km_[column] >= 0.0 ? column_mean(k, link, vertex_land_, vertex_land_share_)
                                 : column_mean(k, link, vertex_sea_, vertex_sea_share_);
}

double ClimateMap::column_field(std::size_t column, std::span<const double> per_cell) const {
    if (per_cell.size() != cells_.size()) throw std::invalid_argument("climate map: per_cell must hold one value per mesh cell");
    const ColumnLink& link = (*columns_)[column];
    double sum = 0.0;
    for (std::size_t v = 0; v < 3; ++v) sum += link.weight[v] * mesh_->vertex_mean(per_cell, link.vertex[v]);
    return sum;
}

double ClimateMap::column_sea_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = (*columns_)[column];
    return column_height_km_[column] >= 0.0 ? 0.0 : column_mean(k, link, vertex_sea_ice_, vertex_sea_share_);
}

double ClimateMap::column_surface_sample(int k, std::size_t column) const {
    const ColumnLink& link = (*columns_)[column];
    const double t = column_sample(k, column);
    if (column_height_km_[column] < 0.0) return t;
    return t - height_cooling(column_height_km_[column], cells_[link.cell].land_ice_m);
}

double ClimateMap::column_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = (*columns_)[column];
    if (column_height_km_[column] < 0.0) return sea_ice_cover(column_sea_ice_sample(k, column));
    return std::max(ice_cover(column_surface_sample(k, column)), ice_sheet_cover(cells_[link.cell].land_ice_m));
}

double ClimateMap::temperature(double t_days, std::size_t column) const {
    return moment(t_days)([&](int k) { return column_sample(k, column); });
}

double ClimateMap::surface_temperature(double t_days, std::size_t column) const {
    return moment(t_days)([&](int k) { return column_surface_sample(k, column); });
}

double ClimateMap::sea_ice_thickness(double t_days, std::size_t column) const {
    return moment(t_days)([&](int k) { return column_sea_ice_sample(k, column); });
}

double ClimateMap::ice(double t_days, std::size_t column) const {
    return moment(t_days)([&](int k) { return column_ice_sample(k, column); });
}

ClimateMap::ColumnYear ClimateMap::column_year(std::size_t column) const {
    const int steps = params_.steps_per_year;
    ColumnYear y{.mean = 0.0, .min = 1e300, .max = -1e300};
    for (int k = 0; k < steps; ++k) {
        const double t = column_surface_sample(k, column);
        y.mean += t / steps;
        y.min = std::min(y.min, t);
        y.max = std::max(y.max, t);
        y.warmth += std::max(0.0, t) / steps;
        y.ice_season += column_ice_sample(k, column) / steps;
    }
    return y;
}

double ClimateMap::global_mean_temperature(double t_days) const {
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) sum += cells_[i].area * cell_temperature(t_days, i);
    return sum;
}

double ClimateMap::global_annual_mean_temperature() const {
    double sum = 0.0;
    for (const Cell& c : cells_) sum += c.area * c.mean;
    return sum;
}

double ClimateMap::ice_area(double t_days) const {
    const detail::Moment now = moment(t_days);
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = cells_[i];
        const double land = now([&](int k) { return land_ice_cover(c, land_sample(k, i)); });
        const double sea = sea_ice_cover(now([&](int k) { return sea_ice_sample(k, i); }));
        sum += c.area * (c.land * land + (1.0 - c.land) * sea);
    }
    return sum;
}

double ClimateMap::sea_ice_area(double t_days) const {
    const detail::Moment now = moment(t_days);
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = cells_[i];
        sum += c.area * (1.0 - c.land) * sea_ice_cover(now([&](int k) { return sea_ice_sample(k, i); }));
    }
    return sum;
}

double ClimateMap::permanent_ice_area() const {
    double sum = 0.0;
    for (const Cell& c : cells_) sum += c.area * c.permanent_ice;
    return sum;
}

}  // namespace sphorex::climate
