#include "sphorex/procgen/climate_map.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

constexpr double kSecondsPerDay = 86400.0;
/// Volumetric heat capacity of water, J/(m³·K).
constexpr double kWaterHeatCapacity = 4.0e6;

void require(bool ok, const char* what) {
    if (!ok) throw std::invalid_argument(std::string("climate map: ") + what);
}

double fraction(double x) {
    const double f = x - std::floor(x);
    return f < 1.0 ? f : 0.0;
}

double arc(const Vec3& a, const Vec3& b) { return std::acos(std::clamp(dot(a, b), -1.0, 1.0)); }

}  // namespace

ClimateMap::ClimateMap(const VoxelPlanet& planet, const StarSystem& star, const ClimateParams& params,
                       const ClimateMap* warm_start)
    : params_(params), year_days_(star.year_days()) {
    const ClimateParams& p = params_;
    require(p.steps_per_year >= 8 && p.steps_per_year <= 100'000, "steps_per_year must be in [8, 100000]");
    require(p.olr_b_wm2k > 0.0, "olr_b_wm2k must be positive");
    require(p.diffusion_wm2k >= 0.0, "diffusion_wm2k must not be negative");
    require(p.mixed_layer_depth_m > 0.0, "mixed_layer_depth_m must be positive");
    require(p.land_heat_capacity_m > 0.0, "land_heat_capacity_m must be positive");
    require(p.albedo_ocean >= 0.0 && p.albedo_ocean <= 1.0, "albedo_ocean must be in [0, 1]");
    require(p.albedo_land >= 0.0 && p.albedo_land <= 1.0, "albedo_land must be in [0, 1]");
    require(p.albedo_ice >= 0.0 && p.albedo_ice <= 1.0, "albedo_ice must be in [0, 1]");
    require(p.ice_transition_k > 0.0, "ice_transition_k must be positive");
    require(p.lapse_rate_k_per_km >= 0.0, "lapse_rate_k_per_km must not be negative");
    require(p.max_spinup_years >= 1, "max_spinup_years must be at least 1");
    require(p.tolerance_k > 0.0, "tolerance_k must be positive");
    require(p.grid_depth >= 0 && p.grid_depth <= 10, "grid_depth must be in [0, 10]");

    // 1) Mesh: the surface cells at the climate depth, with their neighbours
    //    and the transport coupling K_e / A_i.
    mesh_depth_ = std::min(p.grid_depth, planet.grid().depth());
    const std::vector<SurfaceCell> surface = surface_cells(mesh_depth_);
    const std::size_t n = surface.size();
    std::vector<Vec3> centre(n);
    cells_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        centre[i] = surface[i].tri.centroid();
        cells_[i].id = surface[i].id;
        cells_[i].latitude = std::asin(std::clamp(centre[i].z, -1.0, 1.0));
        cells_[i].area = surface[i].tri.area() / (4.0 * kPi);
    }
    auto index_of = [&](CellId id) {
        const auto it = std::lower_bound(surface.begin(), surface.end(), id,
                                         [](const SurfaceCell& c, CellId v) { return c.id < v; });
        return static_cast<std::size_t>(it - surface.begin());
    };
    for (std::size_t i = 0; i < n; ++i) {
        const std::array<CellId, 3> nb = edge_neighbors(cells_[i].id);
        const std::array<double, 3> length = surface[i].tri.edge_lengths();
        const double area_sr = cells_[i].area * 4.0 * kPi;
        for (std::size_t e = 0; e < 3; ++e) {
            const std::size_t j = index_of(nb[e]);
            cells_[i].neighbors[e] = static_cast<std::uint32_t>(j);
            cells_[i].coupling[e] = p.diffusion_wm2k * length[e] / arc(centre[i], centre[j]) / area_sr;
        }
    }

    // 2) Columns: their cell, land or sea, and interpolation weights.
    const std::vector<Column>& cols = planet.columns();
    columns_.resize(cols.size());
    std::vector<double> land_area(n, 0.0);
    std::vector<double> col_area(n, 0.0);
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const Column& col = cols[c];
        CellId id = col.surface.id;
        while (id.depth() > mesh_depth_) id = id.parent();
        const std::size_t i = index_of(id);
        const double a = col.surface.tri.area();
        const bool land = col.water_shells == 0;
        col_area[i] += a;
        if (land) land_area[i] += a;

        ColumnLink& link = columns_[c];
        link.height_km = land ? std::max(0.0, col.terrain.elevation_km - planet.sea_level_km()) : -1.0;
        link.cell = {i, cells_[i].neighbors[0], cells_[i].neighbors[1], cells_[i].neighbors[2]};
        // Inverse squared distance, softened by a fraction of the cell spacing.
        const Vec3 at = col.surface.tri.centroid();
        double spacing = 0.0;
        for (std::size_t e = 1; e < 4; ++e) spacing += arc(centre[i], centre[link.cell[e]]) / 3.0;
        const double soft = 0.3 * spacing;
        double sum = 0.0;
        for (std::size_t e = 0; e < 4; ++e) {
            const double d = arc(at, centre[link.cell[e]]);
            link.weight[e] = 1.0 / (d * d + soft * soft);
            sum += link.weight[e];
        }
        for (double& w : link.weight) w /= sum;
    }
    for (std::size_t i = 0; i < n; ++i) {
        cells_[i].land = col_area[i] > 0.0 ? land_area[i] / col_area[i] : 0.0;
        land_area_ += cells_[i].area * cells_[i].land;
    }

    // 3) Irradiance table at the middle of each step.
    const int steps = p.steps_per_year;
    const double dt_days = year_days_ / steps;
    // Same formula as daily_mean_insolation_factor, with the latitudes'
    // sines and cosines computed once.
    std::vector<double> insolation(static_cast<std::size_t>(steps) * n);
    std::vector<double> sin_lat(n);
    std::vector<double> cos_lat(n);
    for (std::size_t i = 0; i < n; ++i) {
        sin_lat[i] = std::sin(cells_[i].latitude);
        cos_lat[i] = std::cos(cells_[i].latitude);
    }
    for (int k = 0; k < steps; ++k) {
        const double t = (k + 0.5) * dt_days;
        const double flux = star.flux(t);
        const double declination = star.subsolar_latitude(t);
        const double sin_d = std::sin(declination);
        const double cos_d = std::cos(declination);
        for (std::size_t i = 0; i < n; ++i) {
            const double x = -sin_lat[i] * sin_d;
            const double y = cos_lat[i] * cos_d;
            double h0 = 0.0;
            if (x <= -y) h0 = kPi;
            else if (x < y) h0 = std::acos(x / y);
            insolation[static_cast<std::size_t>(k) * n + i] =
                flux * std::max(0.0, (h0 * sin_lat[i] * sin_d + y * std::sin(h0)) / kPi);
        }
    }

    // 4) Explicit transport is monotone for a sub-step h ≤ C_i / Σ K_e/A_i.
    const double dt = dt_days * kSecondsPerDay;
    double h_max = dt;
    for (const Cell& c : cells_) {
        const double k_sum = c.coupling[0] + c.coupling[1] + c.coupling[2];
        if (k_sum > 0.0) h_max = std::min(h_max, 0.95 * heat_capacity(c) / k_sum);
    }
    substeps_ = std::max(1, static_cast<int>(std::ceil(dt / h_max)));
    const double h = dt / substeps_;

    // 5) Initial state: the warm start, or the zonal model (which picks the
    //    branch from initial_temperature_c) at t = 0.
    std::vector<double> temp(n);
    if (warm_start && warm_start->mesh_depth_ == mesh_depth_ && warm_start->cells_.size() == n) {
        for (std::size_t i = 0; i < n; ++i) temp[i] = warm_start->sample(0, i);
    } else {
        ClimateParams zonal = p;
        zonal.max_spinup_years = std::min(p.max_spinup_years, 50);
        zonal.bands = 4 * std::max(9, static_cast<int>(std::sqrt(static_cast<double>(n)) / 2.0));
        const ZonalClimate z(star, zonal);
        for (std::size_t i = 0; i < n; ++i) temp[i] = z.temperature(0.0, cells_[i].latitude);
    }

    // 6) Whole years until one repeats the previous one (see ZonalClimate).
    //    The sea relaxes geometrically from one year to the next, so the
    //    remaining drift is extrapolated (Aitken) whenever two consecutive
    //    years shrink it by a steady ratio.
    double c_max = 0.0;
    for (const Cell& c : cells_) c_max = std::max(c_max, heat_capacity(c));
    const double relax_years = c_max / p.olr_b_wm2k / (year_days_ * kSecondsPerDay);
    const double max_drift = p.tolerance_k / std::max(1.0, relax_years);
    // Flat arrays for the inner loop.
    std::vector<std::uint32_t> nb(3 * n);
    std::vector<double> kc(3 * n);
    std::vector<double> k_sum(n);
    std::vector<double> area(n);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            nb[3 * i + e] = cells_[i].neighbors[e];
            kc[3 * i + e] = cells_[i].coupling[e];
        }
        k_sum[i] = kc[3 * i] + kc[3 * i + 1] + kc[3 * i + 2];
        area[i] = cells_[i].area;
    }
    samples_.assign(static_cast<std::size_t>(steps) * n, 0.0);
    std::vector<double> next(n);
    std::vector<double> keep(n);   // C/h − ΣK: weight of the cell's own temperature
    std::vector<double> source(n);
    std::vector<double> inverse(n);  // 1 / (C/h + B)
    std::vector<double> drift(n);
    std::vector<double> last_drift;
    for (int year = 1; year <= p.max_spinup_years; ++year) {
        double absorbed = 0.0;
        double emitted_t = 0.0;  // area-weighted sum of T over the sub-steps
        for (int k = 0; k < steps; ++k) {
            const std::size_t row = static_cast<std::size_t>(k) * n;
            std::copy(temp.begin(), temp.end(), samples_.begin() + static_cast<std::ptrdiff_t>(row));
            // The albedo is held over the step.
            for (std::size_t i = 0; i < n; ++i) {
                const double q = insolation[row + i] * (1.0 - albedo(cells_[i], temp[i]));
                const double capacity = heat_capacity(cells_[i]) / h;
                keep[i] = capacity - k_sum[i];
                source[i] = q - p.olr_a_wm2;
                inverse[i] = 1.0 / (capacity + p.olr_b_wm2k);
                absorbed += area[i] * q;
            }
            for (int s = 0; s < substeps_; ++s) {
                for (std::size_t i = 0; i < n; ++i) {
                    const std::size_t j = 3 * i;
                    const double inflow = kc[j] * temp[nb[j]] + kc[j + 1] * temp[nb[j + 1]] + kc[j + 2] * temp[nb[j + 2]];
                    next[i] = (keep[i] * temp[i] + inflow + source[i]) * inverse[i];
                    emitted_t += area[i] * next[i];
                }
                temp.swap(next);
            }
        }
        absorbed_ = absorbed / steps;
        emitted_ = p.olr_a_wm2 + p.olr_b_wm2k * emitted_t / (static_cast<double>(steps) * substeps_);
        double change = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            drift[i] = temp[i] - samples_[i];
            change = std::max(change, std::abs(drift[i]));
        }
        spinup_years_ = year;
        if (change < max_drift) {
            converged_ = true;
            break;
        }
        if (!last_drift.empty()) {
            double num = 0.0;
            double den = 0.0;
            for (std::size_t i = 0; i < n; ++i) {
                num += drift[i] * last_drift[i];
                den += last_drift[i] * last_drift[i];
            }
            const double ratio = den > 0.0 ? num / den : 0.0;
            if (ratio > 0.05 && ratio < 0.95) {
                for (std::size_t i = 0; i < n; ++i) temp[i] += drift[i] * ratio / (1.0 - ratio);
                last_drift.clear();  // the next pair must not straddle the jump
                continue;
            }
        }
        last_drift = drift;
    }

    // Statistics of the last year.
    for (std::size_t i = 0; i < n; ++i) {
        Cell& c = cells_[i];
        c.mean = 0.0;
        c.min = 1e300;
        c.max = -1e300;
        for (int k = 0; k < steps; ++k) {
            const double t = sample(k, i);
            c.mean += t / steps;
            c.min = std::min(c.min, t);
            c.max = std::max(c.max, t);
        }
    }
}

double ClimateMap::ice_cover(double temperature_c) const {
    return 0.5 * (1.0 - std::tanh((temperature_c - params_.ice_temperature_c) / params_.ice_transition_k));
}

double ClimateMap::albedo(const Cell& c, double temperature_c) const {
    const double free = c.land * params_.albedo_land + (1.0 - c.land) * params_.albedo_ocean;
    return free + (params_.albedo_ice - free) * ice_cover(temperature_c);
}

double ClimateMap::heat_capacity(const Cell& c) const {
    return kWaterHeatCapacity * (c.land * params_.land_heat_capacity_m + (1.0 - c.land) * params_.mixed_layer_depth_m);
}

void ClimateMap::locate(double t_days, int& k0, int& k1, double& w) const {
    const int steps = params_.steps_per_year;
    const double f = fraction(t_days / year_days_) * steps;
    k0 = std::min(static_cast<int>(f), steps - 1);
    k1 = (k0 + 1) % steps;
    w = f - k0;
}

double ClimateMap::cell_temperature(double t_days, std::size_t i) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * sample(k0, i) + w * sample(k1, i);
}

double ClimateMap::column_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    double t = 0.0;
    for (std::size_t e = 0; e < 4; ++e) t += link.weight[e] * sample(k, link.cell[e]);
    return t;
}

double ClimateMap::temperature(double t_days, std::size_t column) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * column_sample(k0, column) + w * column_sample(k1, column);
}

double ClimateMap::surface_temperature(double t_days, std::size_t column) const {
    return temperature(t_days, column) -
           params_.lapse_rate_k_per_km * std::max(0.0, columns_[column].height_km);
}

ClimateMap::ColumnYear ClimateMap::column_year(std::size_t column) const {
    const double lapse = params_.lapse_rate_k_per_km * std::max(0.0, columns_[column].height_km);
    const int steps = params_.steps_per_year;
    ColumnYear y{0.0, 1e300, -1e300, 0.0};
    for (int k = 0; k < steps; ++k) {
        const double t = column_sample(k, column) - lapse;
        y.mean += t / steps;
        y.min = std::min(y.min, t);
        y.max = std::max(y.max, t);
        y.ice_season += ice_cover(t) / steps;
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
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) sum += cells_[i].area * ice_cover(cell_temperature(t_days, i));
    return sum;
}

double ClimateMap::permanent_ice_area() const {
    double sum = 0.0;
    for (const Cell& c : cells_) sum += c.area * ice_cover(c.max);
    return sum;
}

}  // namespace sphorex::procgen
