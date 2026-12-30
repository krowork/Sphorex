// ClimateMap: its mesh, its columns and what it answers. The climate is solved
// in climate_map_solver.cpp.
#include "sphorex/climate/climate_map.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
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
    require(p.anomaly_diffusion >= 0.0 && p.anomaly_diffusion <= 1.0, "anomaly_diffusion must be in [0, 1]");
    require(p.sea_ice_conductivity_wmk > 0.0, "sea_ice_conductivity_wmk must be positive");
    require(p.sea_ice_albedo_thickness_m > 0.0, "sea_ice_albedo_thickness_m must be positive");
    require(p.thin_ice_m > 0.0, "thin_ice_m must be positive");
    require(p.sea_ice_max_m > p.thin_ice_m, "sea_ice_max_m must exceed thin_ice_m");
    require(p.ocean_ice_flux_wm2 >= 0.0, "ocean_ice_flux_wm2 must not be negative");
    require(p.ocean_currents >= 0.0, "ocean_currents must not be negative");
    require(p.upwelling >= 0.0, "upwelling must not be negative");
    require(p.albedo_land >= 0.0 && p.albedo_land <= 1.0, "albedo_land must be in [0, 1]");
    require(p.grid_depth >= 0 && p.grid_depth <= 11, "grid_depth must be in [0, 11]");
    require(p.cloud_reference_cover >= 0.0 && p.cloud_reference_cover <= 1.0, "cloud_reference_cover must be in [0, 1]");
    require(p.cloud_albedo >= 0.0 && p.cloud_albedo < 1.0, "cloud_albedo must be in [0, 1)");
    require(p.cloud_greenhouse_wm2 >= 0.0, "cloud_greenhouse_wm2 must not be negative");
}

/// What spreads from a cell to those around it, for each unit of the
/// diffusivity and of the difference: across its edges, and over its corners.
struct Spread {
    std::array<double, 4> across{}, over_corner{};
    std::array<std::uint32_t, 4> corner{};  ///< the cell over each corner (itself: nothing spreads there)
};

/// The Laplacian of linear elements on the cells' centroids. The four around
/// a vertex make two triangles, parted by the shorter diagonal, and along each
/// side of one goes half the cotangent of the angle opposite. In squares
/// nothing goes over the corners. Across the edges alone it would spread
/// faster along the longer diagonals of cells that are not square, however
/// fine the mesh: those of odd depths lie from the poles to the equator.
std::vector<Spread> spread_of(const SurfaceMesh& mesh) {
    std::vector<Spread> out(mesh.size());
    for (std::size_t i = 0; i < out.size(); ++i) out[i].corner.fill(static_cast<std::uint32_t>(i));
    const auto beside = [&](std::uint32_t a, std::uint32_t b) { return std::ranges::find(mesh.neighbors(a), b) != mesh.neighbors(a).end(); };
    const auto place = [](const std::array<std::uint32_t, 4>& in, std::uint32_t x) {
        return static_cast<std::size_t>(std::ranges::find(in, x) - in.begin());
    };
    for (std::size_t v = 0; v < mesh.vertices().size(); ++v) {
        const auto add = [&](std::uint32_t a, std::uint32_t b, double spread) {
            const std::size_t e = place(mesh.neighbors(a), b);
            if (e < 4) {
                out[a].across[e] += spread;
                return;
            }
            const std::size_t k = place(mesh.cell_vertices(a), static_cast<std::uint32_t>(v));
            out[a].corner[k] = b;
            out[a].over_corner[k] += spread;
        };
        const auto triangle = [&](const std::array<std::uint32_t, 3>& t) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = t[(k + 1) % 3], b = t[(k + 2) % 3];
                const Vec3 to_a = mesh.centroid(a) - mesh.centroid(t[k]), to_b = mesh.centroid(b) - mesh.centroid(t[k]);
                const double spread = 0.5 * dot(to_a, to_b) / cross(to_a, to_b).length();
                add(a, b, spread);
                add(b, a, spread);
            }
        };
        const std::span<const std::uint32_t> around = mesh.vertex_cells(v);
        if (around.size() == 3) {
            triangle({around[0], around[1], around[2]});
            continue;
        }
        // In a ring: the one not beside the first is over the corner from it.
        std::array<std::uint32_t, 4> ring{around[0], around[1], around[2], around[3]};
        for (std::size_t k = 1; k < 4; ++k) {
            if (!beside(ring[0], ring[k])) {
                std::swap(ring[2], ring[k]);
                break;
            }
        }
        const auto apart = [&](std::size_t a, std::size_t b) {
            return (mesh.centroid(ring[a]) - mesh.centroid(ring[b])).length_squared();
        };
        if (apart(0, 2) > apart(1, 3)) ring = {ring[1], ring[2], ring[3], ring[0]};
        triangle({ring[0], ring[1], ring[2]});
        triangle({ring[0], ring[2], ring[3]});
    }
    return out;
}

}  // namespace

ClimateMap::ClimateMap(const terrain::ColumnPlanet& planet, const star::StarSystem& star, const ClimateParams& params,
                       const ClimateInputs& inputs)
    : params_(params), star_(star), year_days_(star.year_days()), planet_radius_km_(planet.planet_radius_km()) {
    check_params(params_);
    per_ice_transition_ = 1.0 / params_.ice_transition_k;
    per_ice_thickness_ = 1.0 / params_.sea_ice_albedo_thickness_m;
    build_mesh(planet, inputs);
    link_columns(planet, inputs.warm_start);
    build_ocean(inputs.wind);
    upwelling_returns_.assign(cells_.size(), 0.0);
    if (inputs.warm_start && inputs.warm_start->upwelling_returns_.size() == cells_.size()) {
        upwelling_return_ = inputs.warm_start->upwelling_return_;
        upwelling_returns_ = inputs.warm_start->upwelling_returns_;
    }
    solve(star, inputs.warm_start);
    year_statistics();
    fill_vertices();
}

void ClimateMap::build_mesh(const terrain::ColumnPlanet& planet, const ClimateInputs& inputs) {
    const auto& [warm_start, land_ice_m, cloud_cover, cloud_shade, cloud_greenhouse, wind] = inputs;
    // The surface cells at the climate depth, with their neighbours and the
    // transport coupling K_e / A_i.
    const ClimateParams& p = params_;
    mesh_depth_ = std::min(p.grid_depth, planet.depth());
    mesh_ = warm_start && warm_start->mesh_depth_ == mesh_depth_ ? warm_start->mesh_
                                                                 : std::make_shared<const SurfaceMesh>(mesh_depth_);
    const SurfaceMesh& mesh = *mesh_;
    const std::size_t n = mesh.size();
    require(land_ice_m.empty() || land_ice_m.size() == n, "land_ice_m must hold one value per mesh cell");
    // The clouds: each a snapshot of every mesh cell, kept clamped to their range.
    auto fits = [&](const YearlyField<double>* f) {
        return f->samples_per_year() == p.steps_per_year && f->cell_count() == n;
    };
    auto clamped = [&](const YearlyField<double>* f, double low, double high) {
        YearlyField<double> out(p.steps_per_year, n, year_days_, SampleKind::Mean);
        for (int k = 0; k < p.steps_per_year; ++k) {
            for (std::size_t i = 0; i < n; ++i) out.sample(k, i) = std::clamp(f->sample(k, i), low, high);
        }
        return out;
    };
    require(!cloud_cover || fits(cloud_cover), "cloud_cover must hold one value per snapshot and mesh cell");
    require((!cloud_shade && !cloud_greenhouse) ||
                (cloud_shade && cloud_greenhouse && cloud_cover && fits(cloud_shade) && fits(cloud_greenhouse)),
            "cloud_shade and cloud_greenhouse must come with a cloud cover, one value per snapshot and mesh cell");
    require(!wind || (wind->samples_per_year() == p.steps_per_year && wind->cell_count() == n),
            "wind must hold one value per snapshot and mesh cell");
    if (cloud_cover) clouds_ = clamped(cloud_cover, 0.0, 1.0);
    if (cloud_shade) {
        // The clouds never send back more than 90 % of the starlight.
        const double most_shade = p.cloud_albedo > 0.0 ? 0.9 / p.cloud_albedo : 0.0;
        kind_shade_ = clamped(cloud_shade, 0.0, std::max(1.0, most_shade));
        kind_held_ = clamped(cloud_greenhouse, 0.0, std::numeric_limits<double>::infinity());
    }
    cells_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        cells_[i].latitude = latitude(mesh.centroid(i));
        cells_[i].area = mesh.area(i) / (4.0 * kPi);
        cells_[i].land_ice_m = land_ice_m.empty() ? 0.0 : std::max(0.0, land_ice_m[i]);
    }
    const std::vector<Spread> spread = spread_of(mesh);
    for (std::size_t i = 0; i < n; ++i) {
        cells_[i].corner = spread[i].corner;
        for (std::size_t e = 0; e < 4; ++e) {
            cells_[i].coupling[e] = p.diffusion_wm2k * spread[i].across[e] / mesh.area(i);
            cells_[i].corner_coupling[e] = p.diffusion_wm2k * spread[i].over_corner[e] / mesh.area(i);
        }
    }
}

void ClimateMap::link_columns(const terrain::ColumnPlanet& planet, const ClimateMap* warm_start) {
    // Each column's cell and its interpolation weights, then whether it is
    // land or sea, and the cells' land share and height.
    const std::size_t n = cells_.size();
    const std::vector<terrain::Column>& cols = planet.columns();
    if (warm_start && warm_start->mesh_ == mesh_ && warm_start->column_count() == cols.size()) {
        columns_ = warm_start->columns_;  // as many columns: the same quads
    } else {
        std::vector<ColumnLink> links(cols.size());
        detail::in_parallel(cols.size(), [&](const detail::Part& part) {
            for (std::size_t c = part.first(); c < part.last(); ++c) {
                const SurfaceCell& surface = cols[c].surface;
                // Its halves are each within one cell, though the column may lie
                // across two (quads_over()); its middle is in both or on
                // the edge between them.
                const auto over = quads_over(surface.id.quad(), surface.id.depth(), mesh_depth_);
                const auto halves = surface.quad.halves();
                ColumnLink& link = links[c];
                for (std::size_t half = 0; half < 2; ++half) {
                    link.halves[half] = static_cast<std::uint32_t>(
                        surface_index(CellId::make(over[half].base, mesh_depth_, over[half].path)));
                    link.half_area[half] = halves[half].area();
                }
                link.cell = link.halves[0];
                link.vertex = mesh_->cell_vertices(link.cell);
                link.weight = mesh_->vertex_weights(link.cell, surface.quad.centroid());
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
        const bool land = !planet.is_sea(cols[c]);
        const double height = land ? std::max(0.0, cols[c].terrain.elevation_km - planet.sea_level_km()) : -1.0;
        column_height_km_[c] = height;
        for (std::size_t half = 0; half < 2; ++half) {
            const std::size_t i = link.halves[half];
            const double area = link.half_area[half];
            col_area[i] += area;
            if (land) {
                land_area[i] += area;
                land_height[i] += area * height;
            }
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
        for (MeshCellIndex i{part.first()}; i < part.last(); ++i) {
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
                warmest_land = std::max(warmest_land, land_.sample(k, i));
                thinnest = std::min(thinnest, sea_ice_.sample(k, i));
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
    for (YearlyField<double>* f : {&vertex_land_, &vertex_sea_, &vertex_sea_ice_}) {
        *f = {params_.steps_per_year, vertices, year_days_, SampleKind::State};
    }
    detail::in_parallel(steps * n, [&](const detail::Part& part) {
        std::vector<double> field(n);
        const auto [first, last] = part.items(steps);
        auto fill = [&](const YearlyField<double>& samples, const std::vector<double>& share,
                        YearlyField<double>& out) {
            for (std::size_t k = first; k < last; ++k) {
                const auto snapshot = static_cast<int>(k);
                for (std::size_t i = 0; i < n; ++i) field[i] = share[i] * samples.sample(snapshot, i);
                const VertexField<double> at = mesh_->at_vertices(field);
                for (std::size_t v = 0; v < vertices; ++v) out.sample(snapshot, v) = at[v];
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

double ClimateMap::land_surface_sample(int k, MeshCellIndex i) const {
    const Cell& c = cells_[i];
    return land_.sample(k, i) - height_cooling(c.land_height_km, c.land_ice_m);
}

double ClimateMap::sample(int k, MeshCellIndex i) const {
    const double f = cells_[i].land;
    return f * land_.sample(k, i) + (1.0 - f) * sea_.sample(k, i);
}

detail::Moment ClimateMap::moment(double t_days) const {
    return detail::Moment::between_states(t_days, year_days_, params_.steps_per_year);
}

double ClimateMap::cell_temperature(double t_days, MeshCellIndex i) const {
    return moment(t_days)([&](int k) { return sample(k, i); });
}

double ClimateMap::column_mean(int k, const ColumnLink& link, const YearlyField<double>& field,
                               const VertexField<double>& share) const {
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t v = 0; v < 4; ++v) {
        sum += link.weight[v] * field.sample(k, link.vertex[v]);
        weight += link.weight[v] * share[link.vertex[v]];
    }
    // The column is land (or sea) itself, so its cell has some and so do the
    // cell's vertices.
    return sum / weight;
}

double ClimateMap::column_sample(int k, ColumnIndex column) const {
    // Land columns read the land of the nearby cells, sea columns their sea.
    const ColumnLink& link = (*columns_)[column];
    return column_height_km_[column] >= 0.0 ? column_mean(k, link, vertex_land_, vertex_land_share_)
                                 : column_mean(k, link, vertex_sea_, vertex_sea_share_);
}

double ClimateMap::column_field(ColumnIndex column, std::span<const double> per_cell) const {
    if (per_cell.size() != cells_.size()) throw std::invalid_argument("climate map: per_cell must hold one value per mesh cell");
    const ColumnLink& link = (*columns_)[column];
    double sum = 0.0;
    for (std::size_t v = 0; v < 4; ++v) sum += link.weight[v] * mesh_->vertex_mean(per_cell, link.vertex[v]);
    return sum;
}

double ClimateMap::column_sea_ice_sample(int k, ColumnIndex column) const {
    const ColumnLink& link = (*columns_)[column];
    return column_height_km_[column] >= 0.0 ? 0.0 : column_mean(k, link, vertex_sea_ice_, vertex_sea_share_);
}

double ClimateMap::column_ice_m(ColumnIndex column) const {
    const ColumnLink& link = (*columns_)[column];
    return (link.half_area[0] * cells_[link.halves[0]].land_ice_m + link.half_area[1] * cells_[link.halves[1]].land_ice_m) /
           (link.half_area[0] + link.half_area[1]);
}

double ClimateMap::column_surface_sample(int k, ColumnIndex column) const {
    const double t = column_sample(k, column);
    if (column_height_km_[column] < 0.0) return t;
    return t - height_cooling(column_height_km_[column], column_ice_m(column));
}

double ClimateMap::column_ice_sample(int k, ColumnIndex column) const {
    if (column_height_km_[column] < 0.0) return sea_ice_cover(column_sea_ice_sample(k, column));
    return std::max(ice_cover(column_surface_sample(k, column)), ice_sheet_cover(column_ice_m(column)));
}

double ClimateMap::temperature(double t_days, ColumnIndex column) const {
    return moment(t_days)([&](int k) { return column_sample(k, column); });
}

double ClimateMap::surface_temperature(double t_days, ColumnIndex column) const {
    return moment(t_days)([&](int k) { return column_surface_sample(k, column); });
}

double ClimateMap::sea_ice_thickness(double t_days, ColumnIndex column) const {
    return moment(t_days)([&](int k) { return column_sea_ice_sample(k, column); });
}

double ClimateMap::ice(double t_days, ColumnIndex column) const {
    return moment(t_days)([&](int k) { return column_ice_sample(k, column); });
}

ClimateMap::ColumnYear ClimateMap::column_year(ColumnIndex column) const {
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
    for (MeshCellIndex i{0}; i < cells_.size(); ++i) sum += cells_[i].area * cell_temperature(t_days, i);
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
        const double land = now([&](int k) { return land_ice_cover(c, land_.sample(k, i)); });
        const double sea = sea_ice_cover(now([&](int k) { return sea_ice_.sample(k, i); }));
        sum += c.area * (c.land * land + (1.0 - c.land) * sea);
    }
    return sum;
}

double ClimateMap::sea_ice_area(double t_days) const {
    const detail::Moment now = moment(t_days);
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = cells_[i];
        sum += c.area * (1.0 - c.land) * sea_ice_cover(now([&](int k) { return sea_ice_.sample(k, i); }));
    }
    return sum;
}

double ClimateMap::permanent_ice_area() const {
    double sum = 0.0;
    for (const Cell& c : cells_) sum += c.area * c.permanent_ice;
    return sum;
}

}  // namespace sphorex::climate
