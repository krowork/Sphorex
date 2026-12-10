#include "sphorex/procgen/climate_map.hpp"
#include "detail.hpp"
#include "parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

using detail::kSecondsPerDay;
using detail::kWaterHeatCapacity;
/// Latent heat of fusion of a cubic metre of ice (917 kg/m³ × 334 kJ/kg), J/m³.
constexpr double kIceLatentHeat = 3.06e8;

/// Years of spin-up are accelerated once they move the state by less than
/// this (K), and with the last kAndersonDepth of them.
constexpr double kAccelerateBelowK = 2.0;
constexpr std::size_t kAndersonDepth = 3;

/// Anderson mixing of the spin-up's years: from the last years' starts x,
/// ends g and drifts f = g − x, the start whose drift, linearly
/// extrapolated, is least. Sums run in order, so the result does not
/// depend on the threads.
class YearHistory {
public:
    void clear() {
        delta_f_.clear();
        delta_g_.clear();
        last_f_.clear();
    }

    /// Records a year (start x, end g, drift f) and, when there is a year
    /// before it, writes the next start into x; returns whether it did.
    bool next(std::vector<double>& x, const std::vector<double>& g, const std::vector<double>& f) {
        const std::size_t size = f.size();
        if (!last_f_.empty()) {
            std::vector<double> df(size);
            std::vector<double> dg(size);
            for (std::size_t j = 0; j < size; ++j) {
                df[j] = f[j] - last_f_[j];
                dg[j] = g[j] - last_g_[j];
            }
            delta_f_.push_back(std::move(df));
            delta_g_.push_back(std::move(dg));
            if (delta_f_.size() > kAndersonDepth) {
                delta_f_.erase(delta_f_.begin());
                delta_g_.erase(delta_g_.begin());
            }
        }
        last_f_ = f;
        last_g_ = g;
        const std::size_t m = delta_f_.size();
        if (m == 0) return false;
        // γ minimising |f − ΔF·γ|, by the normal equations (m ≤ 3), slightly
        // regularised.
        std::vector<double> a(m * m);
        std::vector<double> b(m);
        for (std::size_t r = 0; r < m; ++r) {
            for (std::size_t c = 0; c < m; ++c) a[r * m + c] = dot(delta_f_[r], delta_f_[c]);
            b[r] = dot(delta_f_[r], f);
        }
        double trace = 0.0;
        for (std::size_t r = 0; r < m; ++r) trace += a[r * m + r];
        if (!(trace > 0.0)) return false;
        for (std::size_t r = 0; r < m; ++r) a[r * m + r] += 1e-10 * trace;
        // Gaussian elimination: symmetric positive definite, no pivoting.
        for (std::size_t c = 0; c < m; ++c) {
            if (!(a[c * m + c] > 0.0)) return false;
            for (std::size_t r = c + 1; r < m; ++r) {
                const double q = a[r * m + c] / a[c * m + c];
                for (std::size_t k = c; k < m; ++k) a[r * m + k] -= q * a[c * m + k];
                b[r] -= q * b[c];
            }
        }
        std::vector<double> gamma(m);
        for (std::size_t c = m; c-- > 0;) {
            double sum = b[c];
            for (std::size_t k = c + 1; k < m; ++k) sum -= a[c * m + k] * gamma[k];
            gamma[c] = sum / a[c * m + c];
        }
        for (std::size_t j = 0; j < size; ++j) {
            double next = g[j];
            for (std::size_t r = 0; r < m; ++r) next -= gamma[r] * delta_g_[r][j];
            x[j] = next;
        }
        return true;
    }

private:
    static double dot(const std::vector<double>& u, const std::vector<double>& v) {
        double sum = 0.0;
        for (std::size_t j = 0; j < u.size(); ++j) sum += u[j] * v[j];
        return sum;
    }

    std::vector<std::vector<double>> delta_f_, delta_g_;  ///< oldest first
    std::vector<double> last_f_, last_g_;
};

constexpr detail::Require require{"climate map"};

void check_params(const ClimateParams& p) {
    require(p.steps_per_year >= 8 && p.steps_per_year <= 100'000, "steps_per_year must be in [8, 100000]");
    require(p.olr_b_wm2k > 0.0, "olr_b_wm2k must be positive");
    require(p.diffusion_wm2k >= 0.0, "diffusion_wm2k must not be negative");
    require(p.mixed_layer_depth_m > 0.0, "mixed_layer_depth_m must be positive");
    require(p.land_heat_capacity_m > 0.0, "land_heat_capacity_m must be positive");
    require(p.coast_exchange_wm2k >= 0.0, "coast_exchange_wm2k must not be negative");
    require(p.sea_ice_conductivity_wmk > 0.0, "sea_ice_conductivity_wmk must be positive");
    require(p.sea_ice_albedo_thickness_m > 0.0, "sea_ice_albedo_thickness_m must be positive");
    require(p.thin_ice_m > 0.0, "thin_ice_m must be positive");
    require(p.sea_ice_max_m > p.thin_ice_m, "sea_ice_max_m must exceed thin_ice_m");
    require(p.albedo_ocean >= 0.0 && p.albedo_ocean <= 1.0, "albedo_ocean must be in [0, 1]");
    require(p.albedo_land >= 0.0 && p.albedo_land <= 1.0, "albedo_land must be in [0, 1]");
    require(p.albedo_ice >= 0.0 && p.albedo_ice <= 1.0, "albedo_ice must be in [0, 1]");
    require(p.ice_transition_k > 0.0, "ice_transition_k must be positive");
    require(p.lapse_rate_k_per_km >= 0.0, "lapse_rate_k_per_km must not be negative");
    require(p.max_spinup_years >= 1, "max_spinup_years must be at least 1");
    require(p.tolerance_k > 0.0, "tolerance_k must be positive");
    require(p.grid_depth >= 0 && p.grid_depth <= 10, "grid_depth must be in [0, 10]");
    require(p.cloud_reference_cover >= 0.0 && p.cloud_reference_cover <= 1.0, "cloud_reference_cover must be in [0, 1]");
    require(p.cloud_albedo >= 0.0 && p.cloud_albedo < 1.0, "cloud_albedo must be in [0, 1)");
    require(p.cloud_greenhouse_wm2 >= 0.0, "cloud_greenhouse_wm2 must not be negative");
}

}  // namespace

struct ClimateMap::Forcing {
    // Steps × cells; the clouds' are empty without clouds.
    std::vector<double> insolation;  ///< daily mean starlight, under the clouds' shade (W/m²)
    std::vector<double> shade;       ///< factor of the clouds on it, against the reference cover
    std::vector<double> held;        ///< infrared the clouds hold back, against the reference (W/m²)

    [[nodiscard]] bool clouds() const { return !held.empty(); }
};

struct ClimateMap::State {
    std::vector<double> t_land;  ///< land temperature at sea level (°C)
    std::vector<double> e_sea;   ///< sea enthalpy (J/m²): 0 at the freezing point, < 0 under ice
};

struct ClimateMap::Year {
    // The cells, packed (a Cell spans two cache lines): the same every year.
    std::vector<std::uint32_t> neighbor;  ///< 3 per cell
    std::vector<double> coupling;         ///< 3 per cell
    std::vector<double> land;             ///< land fraction
    std::vector<double> area;
    // What land_ice_cover() takes of the cell.
    std::vector<double> lapse;  ///< to the land surface (K)
    std::vector<double> sheet;  ///< cover of the ice sheet

    /// Per step: the share of starlight the clouds take, against the
    /// reference: 1 / shade − 1 (empty without clouds).
    std::vector<double> unshaded;
    // Per sub-step: the starlight absorbed and the sea surface temperature.
    std::vector<double> q_land;
    std::vector<double> q_sea;
    std::vector<double> t_sea;
    /// The cells' mean temperature, written by a sub-step while the one
    /// before may still be read by the neighbours: two of them, in turn.
    std::array<std::vector<double>, 2> means;

    /// The year's budget, summed block by block (the same with any number
    /// of threads) and then over the blocks in order.
    struct alignas(64) Budget {
        double absorbed = 0.0, emitted = 0.0, deep = 0.0, shaded = 0.0, greenhouse = 0.0;
    };
    std::vector<Budget> budget;
};

ClimateMap::ClimateMap(const VoxelPlanet& planet, const StarSystem& star, const ClimateParams& params,
                       const ClimateMap* warm_start, std::span<const double> land_ice_m,
                       std::span<const double> cloud_cover)
    : params_(params), year_days_(star.year_days()), planet_radius_km_(planet.planet_radius_km()) {
    check_params(params_);
    build_mesh(planet, land_ice_m, cloud_cover);
    link_columns(planet);
    fit_substeps();
    State state = initial_state(star, warm_start);
    spin_up(forcing(star), state);
    year_statistics();
    fill_vertices();
}

void ClimateMap::build_mesh(const VoxelPlanet& planet, std::span<const double> land_ice_m,
                                         std::span<const double> cloud_cover) {
    // The surface cells at the climate depth, with their neighbours and the
    // transport coupling K_e / A_i.
    const ClimateParams& p = params_;
    mesh_depth_ = std::min(p.grid_depth, planet.grid().depth());
    mesh_ = std::make_shared<const SurfaceMesh>(mesh_depth_);
    const SurfaceMesh& mesh = *mesh_;
    const std::size_t n = mesh.size();
    require(land_ice_m.empty() || land_ice_m.size() == n, "land_ice_m must hold one value per mesh cell");
    require(cloud_cover.empty() || cloud_cover.size() == static_cast<std::size_t>(p.steps_per_year) * n,
            "cloud_cover must hold one value per snapshot and mesh cell");
    clouds_.assign(cloud_cover.begin(), cloud_cover.end());
    for (double& c : clouds_) c = std::clamp(c, 0.0, 1.0);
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

void ClimateMap::link_columns(const VoxelPlanet& planet) {
    // Each column's cell, land or sea, and its interpolation weights; then
    // the cells' land share and height.
    const std::size_t n = cells_.size();
    const std::vector<Column>& cols = planet.columns();
    columns_.resize(cols.size());
    std::vector<double> land_area(n, 0.0);
    std::vector<double> land_height(n, 0.0);
    std::vector<double> col_area(n, 0.0);
    for (std::size_t c = 0; c < cols.size(); ++c) {
        const Column& col = cols[c];
        CellId id = col.surface.id;
        while (id.depth() > mesh_depth_) id = id.parent();
        const std::size_t i = surface_index(id);
        const double a = col.surface.tri.area();
        const bool land = col.water_shells == 0;
        ColumnLink& link = columns_[c];
        link.height_km = land ? std::max(0.0, col.terrain.elevation_km - planet.sea_level_km()) : -1.0;
        col_area[i] += a;
        if (land) {
            land_area[i] += a;
            land_height[i] += a * link.height_km;
        }
        link.cell = i;
        link.vertex = mesh_->cell_vertices(i);
        link.weight = mesh_->vertex_weights(i, col.surface.tri.centroid());
    }
    for (std::size_t i = 0; i < n; ++i) {
        Cell& c = cells_[i];
        c.land = col_area[i] > 0.0 ? land_area[i] / col_area[i] : 0.0;
        c.land_height_km = land_area[i] > 0.0 ? land_height[i] / land_area[i] : 0.0;
        if (c.land == 0.0) c.land_ice_m = 0.0;
        land_area_ += c.area * c.land;
    }
}

std::vector<double> ClimateMap::insolation_table(const StarSystem& star) const {
    // At the middle of each step: daily_mean_insolation_factor, with the
    // latitudes' sines computed once.
    const std::size_t n = cells_.size();
    const int steps = params_.steps_per_year;
    const double dt_days = year_days_ / steps;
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
            insolation[index(k, i)] = flux * detail::insolation_factor(sin_lat[i], cos_lat[i], sin_d, cos_d);
        }
    }
    return insolation;
}

ClimateMap::Forcing ClimateMap::forcing(const StarSystem& star) const {
    // Clouds against the reference cover: shade (a factor on the starlight
    // that reaches the surface's albedo) and greenhouse (infrared held back).
    Forcing out;
    out.insolation = insolation_table(star);
    if (clouds_.empty()) return out;
    const ClimateParams& p = params_;
    out.shade.resize(clouds_.size());
    out.held.resize(clouds_.size());
    const double reference = 1.0 - p.cloud_albedo * p.cloud_reference_cover;
    for (std::size_t j = 0; j < clouds_.size(); ++j) {
        out.shade[j] = (1.0 - p.cloud_albedo * clouds_[j]) / reference;
        out.held[j] = p.cloud_greenhouse_wm2 * (clouds_[j] - p.cloud_reference_cover);
        out.insolation[j] *= out.shade[j];
    }
    return out;
}

double ClimateMap::land_heat_capacity() const { return kWaterHeatCapacity * params_.land_heat_capacity_m; }

double ClimateMap::sea_heat_capacity() const { return kWaterHeatCapacity * params_.mixed_layer_depth_m; }

void ClimateMap::fit_substeps() {
    // Explicit sub-steps, within the monotone limit of every state: land
    // (heat capacity C_L), open sea (C_sea) and sea ice. The surface of
    // ice follows its enthalpy E: with insulating thickness d(h),
    //   dT/dE = (A + B·T_freeze − Q)·k·d'(h) / (L·(k + B·d)²),
    // which acts as a heat capacity of its own; take its largest value.
    const ClimateParams& p = params_;
    const double c_land = land_heat_capacity();
    const double c_sea = sea_heat_capacity();
    const double nu = p.coast_exchange_wm2k;
    const double k_ice = p.sea_ice_conductivity_wmk;
    // Clearer skies than the reference emit more: the strongest cooling.
    const double cooling = p.olr_a_wm2 + p.olr_b_wm2k * p.sea_freezing_c +
                           (clouds_.empty() ? 0.0 : p.cloud_greenhouse_wm2 * p.cloud_reference_cover);
    double c_sea_min = c_sea;
    if (cooling > 0.0) {
        double worst = 0.0;  // largest d'(h) / (k + B·d)²
        for (int s = 0; s <= 4000; ++s) {
            const double thickness = p.sea_ice_max_m * s / 4000.0;
            const double d = insulation(thickness);
            const double slope = (insulation(thickness + 1e-6) - d) / 1e-6;
            const double g = k_ice + p.olr_b_wm2k * d;
            worst = std::max(worst, slope / (g * g));
        }
        if (worst > 0.0) c_sea_min = std::min(c_sea, kIceLatentHeat / (cooling * k_ice * worst));
    }
    const double dt = year_days_ / p.steps_per_year * kSecondsPerDay;
    double h_max = dt;
    for (const Cell& c : cells_) {
        const double k_sum = c.coupling[0] + c.coupling[1] + c.coupling[2];
        if (c.land > 0.0) h_max = std::min(h_max, 0.95 * c_land / (p.olr_b_wm2k + c.land * k_sum + (1.0 - c.land) * nu));
        if (c.land < 1.0) h_max = std::min(h_max, 0.95 * c_sea_min / (p.olr_b_wm2k + (1.0 - c.land) * k_sum + c.land * nu));
    }
    substeps_ = std::max(1, static_cast<int>(std::ceil(dt / h_max)));
}

ClimateMap::State ClimateMap::initial_state(const StarSystem& star, const ClimateMap* warm_start) const {
    // Land temperature and sea enthalpy: the warm start, or the zonal model
    // at t = 0 (cold sea starts with thin ice).
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const double c_sea = sea_heat_capacity();
    const double t_freeze = p.sea_freezing_c;
    State state{std::vector<double>(n), std::vector<double>(n)};
    auto& [t_land, e_sea] = state;
    if (warm_start && warm_start->mesh_depth_ == mesh_depth_ && warm_start->cells_.size() == n) {
        for (std::size_t i = 0; i < n; ++i) {
            t_land[i] = warm_start->land_sample(0, i);
            const double ice = warm_start->sea_ice_sample(0, i);
            e_sea[i] = ice > 0.0 ? -kIceLatentHeat * ice
                                 : c_sea * std::max(0.0, warm_start->sea_sample(0, i) - t_freeze);
        }
    } else {
        ClimateParams zonal = p;
        zonal.max_spinup_years = std::min(p.max_spinup_years, 50);
        zonal.bands = 4 * std::max(9, static_cast<int>(std::sqrt(static_cast<double>(n)) / 2.0));
        const ZonalClimate z(star, zonal);
        for (std::size_t i = 0; i < n; ++i) {
            const double t = z.temperature(0.0, cells_[i].latitude);
            t_land[i] = t;
            e_sea[i] = t > t_freeze ? c_sea * (t - t_freeze) : -kIceLatentHeat * 0.1 * (t_freeze - t);
        }
    }
    return state;
}

double ClimateMap::sea_temperature(double enthalpy, double absorbed, double held_back) const {
    // Under ice, it tends to T_freeze as the ice vanishes, so it is
    // continuous with the open water.
    const ClimateParams& p = params_;
    if (enthalpy >= 0.0) return p.sea_freezing_c + enthalpy / sea_heat_capacity();
    const double d = insulation(-enthalpy / kIceLatentHeat);
    const double t = (p.sea_ice_conductivity_wmk * p.sea_freezing_c + d * (absorbed + held_back - p.olr_a_wm2)) /
                     (p.sea_ice_conductivity_wmk + d * p.olr_b_wm2k);
    return std::min(t, 0.0);
}

double ClimateMap::sea_albedo(double enthalpy) const {
    const ClimateParams& p = params_;
    if (enthalpy >= 0.0) return p.albedo_ocean;  // no ice (and no tanh to take)
    return p.albedo_ocean +
           (p.albedo_ice - p.albedo_ocean) * sea_ice_cover(std::max(0.0, -enthalpy) / kIceLatentHeat);
}

void ClimateMap::spin_up(const Forcing& forcing, State& state) {
    // Whole years until one repeats the previous one (see ZonalClimate). The
    // state is compared in kelvin: land temperature, sea enthalpy / C_sea.
    // Near the periodic state the years are accelerated (Anderson mixing):
    // the next year starts from the combination of the last few that best
    // cancels their drift.
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    auto& [t_land, e_sea] = state;
    const double c_land = land_heat_capacity();
    const double c_sea = sea_heat_capacity();
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    double relax = 0.0;
    for (const Cell& c : cells_) {
        relax = std::max(relax, (c.land * c_land + (1.0 - c.land) * c_sea) / p.olr_b_wm2k);
    }
    const double relax_years = relax / (year_days_ * kSecondsPerDay);
    const double max_drift = p.tolerance_k / std::max(1.0, relax_years);
    land_.assign(static_cast<std::size_t>(p.steps_per_year) * n, 0.0);
    sea_.assign(land_.size(), 0.0);
    sea_ice_.assign(land_.size(), 0.0);
    // The state in kelvin, 2n values: before the year (x) and after it (g).
    auto pack = [&](std::vector<double>& x) {
        for (std::size_t i = 0; i < n; ++i) {
            x[2 * i] = cells_[i].land > 0.0 ? t_land[i] : 0.0;
            x[2 * i + 1] = cells_[i].land < 1.0 ? e_sea[i] / c_sea : 0.0;
        }
    };
    std::vector<double> x(2 * n);
    std::vector<double> g(2 * n);
    std::vector<double> drift(2 * n);
    Year work = make_year();
    YearHistory history;
    double last_change = std::numeric_limits<double>::infinity();
    for (int year = 1; year <= p.max_spinup_years; ++year) {
        pack(x);
        const std::vector<double> start_sea = e_sea;
        run_year(forcing, state, work);
        pack(g);
        // Sea ice that survives the year may still thicken (or thin) slowly
        // for centuries, as its insulation grows; its surface, and so the
        // climate, has settled long before. Under ice the year must repeat
        // the surface temperature, elsewhere the enthalpy.
        double change = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            drift[2 * i] = g[2 * i] - x[2 * i];
            drift[2 * i + 1] = g[2 * i + 1] - x[2 * i + 1];
            double sea_change = drift[2 * i + 1];
            if (cells_[i].land < 1.0 && e_sea[i] < 0.0 && start_sea[i] < 0.0) {
                const double q = forcing.insolation[index(0, i)] * (1.0 - sea_albedo(e_sea[i]));
                const double held = forcing.clouds() ? forcing.held[index(0, i)] : 0.0;
                sea_change = sea_temperature(e_sea[i], q, held) - sea_[index(0, i)];
            }
            change = std::max({change, std::abs(drift[2 * i]), std::abs(sea_change)});
        }
        spinup_years_ = year;
        if (change < max_drift) {
            converged_ = true;
            break;
        }
        // Far from the periodic state, or when a year moved more than the
        // one before, the ice may be tipping the climate elsewhere: start
        // the history again rather than extrapolate across.
        if (change > kAccelerateBelowK || change > last_change) history.clear();
        last_change = change;
        if (!history.next(x, g, drift)) continue;
        for (std::size_t i = 0; i < n; ++i) {
            if (cells_[i].land > 0.0) t_land[i] = x[2 * i];
            if (cells_[i].land < 1.0) e_sea[i] = std::max(e_floor, x[2 * i + 1] * c_sea);
        }
    }
}

ClimateMap::Year ClimateMap::make_year() const {
    const std::size_t n = cells_.size();
    Year year;
    year.neighbor.resize(3 * n);
    year.coupling.resize(3 * n);
    for (auto* v : {&year.land, &year.area, &year.lapse, &year.sheet, &year.q_land, &year.q_sea, &year.t_sea,
                    &year.means[0], &year.means[1]}) {
        v->resize(n);
    }
    if (!clouds_.empty()) year.unshaded.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Cell& c = cells_[i];
        for (std::size_t e = 0; e < 3; ++e) {
            year.neighbor[3 * i + e] = mesh_->neighbors(i)[e];
            year.coupling[3 * i + e] = c.coupling[e];
        }
        year.land[i] = c.land;
        year.area[i] = c.area;
        year.lapse[i] = height_cooling(c.land_height_km, c.land_ice_m);
        year.sheet[i] = ice_sheet_cover(c.land_ice_m);
    }
    return year;
}

void ClimateMap::run_year(const Forcing& forcing, State& state, Year& year) {
    const std::size_t n = cells_.size();
    year.budget.assign(detail::block_count(n), {});
    detail::in_parallel(n, [&](const detail::Part& part) {
        std::size_t current = 0;
        for (int k = 0; k < params_.steps_per_year; ++k) {
            record_snapshot(k, forcing, state, year, part);
            // Albedos follow the ice at every sub-step: holding them over a
            // whole step delays the melt-out of the ice and lets it swing
            // from one year to the next.
            for (int s = 0; s < substeps_; ++s) {
                absorb(k, forcing, state, year, year.means[current], part);
                part.sync();  // every mean is written
                exchange(k, forcing, state, year, year.means[current], part);
                // The next sub-step writes the other means: a thread there has
                // passed this sub-step's sync, so no one reads them any more.
                current = 1 - current;
            }
        }
    });
    sum_budget(year);
}

void ClimateMap::record_snapshot(int k, const Forcing& forcing, State& state, Year& year,
                                 const detail::Part& part) {
    auto& [t_land, e_sea] = state;
    const double* held = forcing.clouds() ? &forcing.held[index(k, 0)] : nullptr;
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const std::size_t at = index(k, i);
        if (held) year.unshaded[i] = 1.0 / forcing.shade[at] - 1.0;
        const double q = forcing.insolation[at] * (1.0 - sea_albedo(e_sea[i]));
        const double t_sea = sea_temperature(e_sea[i], q, held ? held[i] : 0.0);
        if (year.land[i] == 0.0) t_land[i] = t_sea;
        land_[at] = t_land[i];
        sea_[at] = t_sea;
        sea_ice_[at] = std::max(0.0, -e_sea[i]) / kIceLatentHeat;
    }
}

void ClimateMap::absorb(int k, const Forcing& forcing, const State& state, Year& year, std::vector<double>& mean,
                        const detail::Part& part) const {
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const auto& [t_land, e_sea] = state;
    const double* insolation = &forcing.insolation[index(k, 0)];
    const double* held = forcing.clouds() ? &forcing.held[index(k, 0)] : nullptr;
    for (std::size_t b = part.first_block(); b < part.end_block(); ++b) {
        Year::Budget& sum = year.budget[b];
        const std::size_t end = std::min(n, (b + 1) * detail::kBlockCells);
        for (std::size_t i = b * detail::kBlockCells; i < end; ++i) {
            const double f = year.land[i];
            const double q = insolation[i];
            double q_land = 0.0;
            if (f > 0.0) {
                const double ice = std::max(ice_cover(t_land[i] - year.lapse[i]), year.sheet[i]);
                q_land = q * (1.0 - (p.albedo_land + (p.albedo_ice - p.albedo_land) * ice));
            }
            const double q_sea = f < 1.0 ? q * (1.0 - sea_albedo(e_sea[i])) : 0.0;
            const double t_sea = sea_temperature(e_sea[i], q_sea, held ? held[i] : 0.0);
            year.q_land[i] = q_land;
            year.q_sea[i] = q_sea;
            year.t_sea[i] = t_sea;
            mean[i] = f * t_land[i] + (1.0 - f) * t_sea;
            const double taken = f * q_land + (1.0 - f) * q_sea;
            sum.absorbed += year.area[i] * taken;
            if (held) {
                sum.shaded += year.area[i] * taken * year.unshaded[i];  // with the reference, minus now
                sum.greenhouse += year.area[i] * held[i];
            }
        }
    }
}

void ClimateMap::exchange(int k, const Forcing& forcing, State& state, Year& year, const std::vector<double>& mean,
                          const detail::Part& part) const {
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    auto& [t_land, e_sea] = state;
    const double* held = forcing.clouds() ? &forcing.held[index(k, 0)] : nullptr;
    const double c_land = land_heat_capacity();
    const double h = year_days_ / p.steps_per_year * kSecondsPerDay / substeps_;
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    for (std::size_t b = part.first_block(); b < part.end_block(); ++b) {
        Year::Budget& sum = year.budget[b];
        const std::size_t end = std::min(n, (b + 1) * detail::kBlockCells);
        for (std::size_t i = b * detail::kBlockCells; i < end; ++i) {
            const double f = year.land[i];
            const double t_sea = year.t_sea[i];
            const std::uint32_t* other = &year.neighbor[3 * i];
            const double* coupling = &year.coupling[3 * i];
            const double transport = coupling[0] * (mean[other[0]] - mean[i]) +
                                     coupling[1] * (mean[other[1]] - mean[i]) +
                                     coupling[2] * (mean[other[2]] - mean[i]);
            const double from_sea = p.coast_exchange_wm2k * (t_sea - t_land[i]);  // into the land, per m² of contact
            const double kept = held ? held[i] : 0.0;
            const double out_land = p.olr_a_wm2 + p.olr_b_wm2k * t_land[i] - kept;
            const double out_sea = p.olr_a_wm2 + p.olr_b_wm2k * t_sea - kept;
            if (f > 0.0) {
                t_land[i] += h / c_land * (year.q_land[i] - out_land + transport + (1.0 - f) * from_sea);
            }
            if (f < 1.0) {
                e_sea[i] += h * (year.q_sea[i] - out_sea + transport - f * from_sea);
                if (e_sea[i] < e_floor) {  // the deep ocean warms the base of thick ice
                    sum.deep += year.area[i] * (1.0 - f) * (e_floor - e_sea[i]) / h;
                    e_sea[i] = e_floor;
                }
            }
            sum.emitted += year.area[i] * (f * out_land + (1.0 - f) * out_sea);
        }
    }
}

void ClimateMap::sum_budget(const Year& year) {
    Year::Budget total;
    for (const Year::Budget& b : year.budget) {
        total.absorbed += b.absorbed;
        total.emitted += b.emitted;
        total.deep += b.deep;
        total.shaded += b.shaded;
        total.greenhouse += b.greenhouse;
    }
    const double substeps = static_cast<double>(params_.steps_per_year) * substeps_;
    absorbed_ = total.absorbed / substeps;
    emitted_ = total.emitted / substeps;
    deep_ocean_ = total.deep / substeps;
    cloud_shade_ = total.shaded / substeps;
    cloud_greenhouse_ = total.greenhouse / substeps;
}

void ClimateMap::year_statistics() {
    // Mean, range and permanent ice of the last year.
    const int steps = params_.steps_per_year;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        Cell& c = cells_[i];
        c.mean = 0.0;
        c.min = 1e300;
        c.max = -1e300;
        double land_ice = 1.0;
        double sea_ice = 1.0;
        for (int k = 0; k < steps; ++k) {
            const double t = sample(k, i);
            c.mean += t / steps;
            c.min = std::min(c.min, t);
            c.max = std::max(c.max, t);
            land_ice = std::min(land_ice, land_ice_cover(c, land_sample(k, i)));
            sea_ice = std::min(sea_ice, sea_ice_cover(sea_ice_sample(k, i)));
        }
        c.permanent_ice = c.land * land_ice + (1.0 - c.land) * sea_ice;
    }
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
    std::vector<double> field(n);
    auto fill = [&](const std::vector<double>& samples, const std::vector<double>& share, std::vector<double>& out) {
        for (std::size_t k = 0; k < steps; ++k) {
            for (std::size_t i = 0; i < n; ++i) field[i] = share[i] * samples[k * n + i];
            const std::vector<double> at = mesh_->at_vertices(field);
            std::copy(at.begin(), at.end(), out.begin() + static_cast<std::ptrdiff_t>(k * vertices));
        }
    };
    fill(land_, land, vertex_land_);
    fill(sea_, sea, vertex_sea_);
    fill(sea_ice_, sea, vertex_sea_ice_);
}

double ClimateMap::insulation(double thickness_m) const {
    const double h = std::max(0.0, thickness_m);
    return h * h / (h + params_.thin_ice_m);
}

namespace {

/// tanh(x), skipping the call where it is ±1 to the last bit (tanh(22) is
/// 1 − 1.6e-19): most cells are far from their ice transitions.
double saturating_tanh(double x) {
    constexpr double kSaturated = 22.0;
    if (x >= kSaturated) return 1.0;
    if (x <= -kSaturated) return -1.0;
    return std::tanh(x);
}

}  // namespace

double ClimateMap::ice_cover(double temperature_c) const {
    return 0.5 * (1.0 - saturating_tanh((temperature_c - params_.ice_temperature_c) / params_.ice_transition_k));
}

double ClimateMap::sea_ice_cover(double thickness_m) const {
    return saturating_tanh(std::max(0.0, thickness_m) / params_.sea_ice_albedo_thickness_m);
}

double ClimateMap::ice_sheet_cover(double thickness_m) { return std::tanh(std::max(0.0, thickness_m) / 10.0); }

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
    const ColumnLink& link = columns_[column];
    return link.height_km >= 0.0 ? column_mean(k, link, vertex_land_, vertex_land_share_)
                                 : column_mean(k, link, vertex_sea_, vertex_sea_share_);
}

double ClimateMap::column_field(std::size_t column, std::span<const double> per_cell) const {
    if (per_cell.size() != cells_.size()) throw std::invalid_argument("climate map: per_cell must hold one value per mesh cell");
    const ColumnLink& link = columns_[column];
    double sum = 0.0;
    for (std::size_t v = 0; v < 3; ++v) sum += link.weight[v] * mesh_->vertex_mean(per_cell, link.vertex[v]);
    return sum;
}

double ClimateMap::column_sea_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    return link.height_km >= 0.0 ? 0.0 : column_mean(k, link, vertex_sea_ice_, vertex_sea_share_);
}

double ClimateMap::column_surface_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    const double t = column_sample(k, column);
    if (link.height_km < 0.0) return t;
    return t - height_cooling(link.height_km, cells_[link.cell].land_ice_m);
}

double ClimateMap::column_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    if (link.height_km < 0.0) return sea_ice_cover(column_sea_ice_sample(k, column));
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
    ColumnYear y{0.0, 1e300, -1e300, 0.0};
    for (int k = 0; k < steps; ++k) {
        const double t = column_surface_sample(k, column);
        y.mean += t / steps;
        y.min = std::min(y.min, t);
        y.max = std::max(y.max, t);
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

}  // namespace sphorex::procgen
