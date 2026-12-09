#include "sphorex/procgen/climate_map.hpp"
#include "detail.hpp"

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
/// Latent heat of fusion of a cubic metre of ice (917 kg/m³ × 334 kJ/kg), J/m³.
constexpr double kIceLatentHeat = 3.06e8;

using detail::fraction;
using detail::arc;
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

ClimateMap::ClimateMap(const VoxelPlanet& planet, const StarSystem& star, const ClimateParams& params,
                       const ClimateMap* warm_start, std::span<const double> land_ice_m,
                       std::span<const double> cloud_cover)
    : params_(params), year_days_(star.year_days()) {
    check_params(params_);
    const std::vector<Vec3> centre = build_mesh(planet, land_ice_m, cloud_cover);
    link_columns(planet, centre);
    std::vector<double> insolation = insolation_table(star);
    std::vector<double> shade;
    std::vector<double> held;
    apply_clouds(insolation, shade, held);
    fit_substeps();
    std::vector<double> t_land;
    std::vector<double> e_sea;
    initial_state(star, warm_start, t_land, e_sea);
    spin_up(insolation, shade, held, t_land, e_sea);
    year_statistics();
}

std::vector<Vec3> ClimateMap::build_mesh(const VoxelPlanet& planet, std::span<const double> land_ice_m,
                                         std::span<const double> cloud_cover) {
    // The surface cells at the climate depth, with their neighbours and the
    // transport coupling K_e / A_i.
    const ClimateParams& p = params_;
    mesh_depth_ = std::min(p.grid_depth, planet.grid().depth());
    const std::vector<SurfaceCell> surface = surface_cells(mesh_depth_);
    const std::size_t n = surface.size();
    require(land_ice_m.empty() || land_ice_m.size() == n, "land_ice_m must hold one value per mesh cell");
    require(cloud_cover.empty() || cloud_cover.size() == static_cast<std::size_t>(p.steps_per_year) * n,
            "cloud_cover must hold one value per snapshot and mesh cell");
    clouds_.assign(cloud_cover.begin(), cloud_cover.end());
    for (double& c : clouds_) c = std::clamp(c, 0.0, 1.0);
    std::vector<Vec3> centre(n);
    cells_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        centre[i] = surface[i].tri.centroid();
        cells_[i].id = surface[i].id;
        cells_[i].latitude = std::asin(std::clamp(centre[i].z, -1.0, 1.0));
        cells_[i].area = surface[i].tri.area() / (4.0 * kPi);
        cells_[i].land_ice_m = land_ice_m.empty() ? 0.0 : std::max(0.0, land_ice_m[i]);
    }
    for (std::size_t i = 0; i < n; ++i) {
        const std::array<CellId, 3> nb = edge_neighbors(cells_[i].id);
        const std::array<double, 3> length = surface[i].tri.edge_lengths();
        const double area_sr = cells_[i].area * 4.0 * kPi;
        for (std::size_t e = 0; e < 3; ++e) {
            const std::size_t j = cell_index(nb[e]);
            cells_[i].neighbors[e] = static_cast<std::uint32_t>(j);
            cells_[i].coupling[e] = p.diffusion_wm2k * length[e] / arc(centre[i], centre[j]) / area_sr;
        }
    }
    return centre;
}

std::size_t ClimateMap::cell_index(CellId id) const {
    const auto it =
        std::lower_bound(cells_.begin(), cells_.end(), id, [](const Cell& c, CellId v) { return c.id < v; });
    return static_cast<std::size_t>(it - cells_.begin());
}

void ClimateMap::link_columns(const VoxelPlanet& planet, const std::vector<Vec3>& centre) {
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
        const std::size_t i = cell_index(id);
        const double a = col.surface.tri.area();
        const bool land = col.water_shells == 0;
        ColumnLink& link = columns_[c];
        link.height_km = land ? std::max(0.0, col.terrain.elevation_km - planet.sea_level_km()) : -1.0;
        col_area[i] += a;
        if (land) {
            land_area[i] += a;
            land_height[i] += a * link.height_km;
        }
        link.cell = {i, cells_[i].neighbors[0], cells_[i].neighbors[1], cells_[i].neighbors[2]};
        // Inverse squared distance, softened by a fraction of the cell spacing.
        const Vec3 at = col.surface.tri.centroid();
        double spacing = 0.0;
        for (std::size_t e = 1; e < 4; ++e) spacing += arc(centre[i], centre[link.cell[e]]) / 3.0;
        const double soft = 0.3 * spacing;
        for (std::size_t e = 0; e < 4; ++e) {
            const double d = arc(at, centre[link.cell[e]]);
            link.weight[e] = 1.0 / (d * d + soft * soft);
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

std::vector<double> ClimateMap::insolation_table(const StarSystem& star) const {
    // At the middle of each step: the formula of daily_mean_insolation_factor,
    // with the latitudes' sines computed once.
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
            const double x = -sin_lat[i] * sin_d;
            const double y = cos_lat[i] * cos_d;
            double h0 = 0.0;
            if (x <= -y) h0 = kPi;
            else if (x < y) h0 = std::acos(x / y);
            insolation[index(k, i)] = flux * std::max(0.0, (h0 * sin_lat[i] * sin_d + y * std::sin(h0)) / kPi);
        }
    }
    return insolation;
}

void ClimateMap::apply_clouds(std::vector<double>& insolation, std::vector<double>& shade,
                              std::vector<double>& held) const {
    // Clouds against the reference cover: shade (a factor on the starlight
    // that reaches the surface's albedo) and greenhouse (infrared held back).
    if (clouds_.empty()) return;
    const ClimateParams& p = params_;
    shade.resize(clouds_.size());
    held.resize(clouds_.size());
    const double reference = 1.0 - p.cloud_albedo * p.cloud_reference_cover;
    for (std::size_t j = 0; j < clouds_.size(); ++j) {
        shade[j] = (1.0 - p.cloud_albedo * clouds_[j]) / reference;
        held[j] = p.cloud_greenhouse_wm2 * (clouds_[j] - p.cloud_reference_cover);
        insolation[j] *= shade[j];
    }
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

void ClimateMap::initial_state(const StarSystem& star, const ClimateMap* warm_start, std::vector<double>& t_land,
                               std::vector<double>& e_sea) const {
    // Land temperature and sea enthalpy: the warm start, or the zonal model
    // at t = 0 (cold sea starts with thin ice).
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const double c_sea = sea_heat_capacity();
    const double t_freeze = p.sea_freezing_c;
    t_land.assign(n, 0.0);
    e_sea.assign(n, 0.0);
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
    return p.albedo_ocean +
           (p.albedo_ice - p.albedo_ocean) * sea_ice_cover(std::max(0.0, -enthalpy) / kIceLatentHeat);
}

void ClimateMap::spin_up(const std::vector<double>& insolation, const std::vector<double>& shade,
                         const std::vector<double>& held, std::vector<double>& t_land, std::vector<double>& e_sea) {
    // Whole years until one repeats the previous one (see ZonalClimate),
    // with Aitken extrapolation of the slow geometric drift. The state is
    // compared in kelvin: land temperature, sea enthalpy / C_sea.
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const double c_land = land_heat_capacity();
    const double c_sea = sea_heat_capacity();
    double relax = 0.0;
    for (const Cell& c : cells_) {
        relax = std::max(relax, (c.land * c_land + (1.0 - c.land) * c_sea) / p.olr_b_wm2k);
    }
    const double relax_years = relax / (year_days_ * kSecondsPerDay);
    const double max_drift = p.tolerance_k / std::max(1.0, relax_years);
    land_.assign(static_cast<std::size_t>(p.steps_per_year) * n, 0.0);
    sea_.assign(land_.size(), 0.0);
    sea_ice_.assign(land_.size(), 0.0);
    std::vector<double> start_land(n);
    std::vector<double> start_sea(n);
    std::vector<double> drift(2 * n);
    std::vector<double> last_drift;
    for (int year = 1; year <= p.max_spinup_years; ++year) {
        start_land = t_land;
        start_sea = e_sea;
        run_year(insolation, shade, held, t_land, e_sea);
        // Sea ice that survives the year may still thicken (or thin) slowly
        // for centuries, as its insulation grows; its surface, and so the
        // climate, has settled long before. Under ice the year must repeat
        // the surface temperature, elsewhere the enthalpy.
        double change = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            drift[2 * i] = cells_[i].land > 0.0 ? t_land[i] - start_land[i] : 0.0;
            drift[2 * i + 1] = cells_[i].land < 1.0 ? (e_sea[i] - start_sea[i]) / c_sea : 0.0;
            double sea_change = drift[2 * i + 1];
            if (cells_[i].land < 1.0 && e_sea[i] < 0.0 && start_sea[i] < 0.0) {
                const double q = insolation[index(0, i)] * (1.0 - sea_albedo(e_sea[i]));
                sea_change = sea_temperature(e_sea[i], q, held.empty() ? 0.0 : held[index(0, i)]) - sea_[index(0, i)];
            }
            change = std::max({change, std::abs(drift[2 * i]), std::abs(sea_change)});
        }
        spinup_years_ = year;
        if (change < max_drift) {
            converged_ = true;
            break;
        }
        if (!last_drift.empty()) {
            double num = 0.0;
            double den = 0.0;
            for (std::size_t i = 0; i < 2 * n; ++i) {
                num += drift[i] * last_drift[i];
                den += last_drift[i] * last_drift[i];
            }
            const double ratio = den > 0.0 ? num / den : 0.0;
            if (ratio > 0.05 && ratio < 0.95) {
                const double gain = ratio / (1.0 - ratio);
                for (std::size_t i = 0; i < n; ++i) {
                    t_land[i] += drift[2 * i] * gain;
                    e_sea[i] += drift[2 * i + 1] * c_sea * gain;
                }
                last_drift.clear();  // the next pair must not straddle the jump
                continue;
            }
        }
        last_drift = drift;
    }
}

void ClimateMap::run_year(const std::vector<double>& insolation, const std::vector<double>& shade,
                          const std::vector<double>& held, std::vector<double>& t_land, std::vector<double>& e_sea) {
    // One year of sub-steps: records the snapshots and the year's energy
    // budget (absorbed_, emitted_, deep_ocean_, cloud_shade_, cloud_greenhouse_).
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const int steps = p.steps_per_year;
    const double c_land = land_heat_capacity();
    const double nu = p.coast_exchange_wm2k;
    const double h = year_days_ / steps * kSecondsPerDay / substeps_;
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    std::vector<std::uint32_t> nb(3 * n);
    std::vector<double> kc(3 * n);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            nb[3 * i + e] = cells_[i].neighbors[e];
            kc[3 * i + e] = cells_[i].coupling[e];
        }
    }
    std::vector<double> q_land(n);
    std::vector<double> q_sea(n);
    std::vector<double> t_sea(n);
    std::vector<double> mean(n);
    double absorbed = 0.0;
    double emitted = 0.0;
    double deep = 0.0;
    double shaded = 0.0;
    double greenhouse = 0.0;
    for (int k = 0; k < steps; ++k) {
        // Snapshot at the start of the step.
        const double* g_k = held.empty() ? nullptr : &held[index(k, 0)];
        for (std::size_t i = 0; i < n; ++i) {
            const double q = insolation[index(k, i)] * (1.0 - sea_albedo(e_sea[i]));
            t_sea[i] = sea_temperature(e_sea[i], q, g_k ? g_k[i] : 0.0);
            if (cells_[i].land == 0.0) t_land[i] = t_sea[i];
            land_[index(k, i)] = t_land[i];
            sea_[index(k, i)] = t_sea[i];
            sea_ice_[index(k, i)] = std::max(0.0, -e_sea[i]) / kIceLatentHeat;
        }
        // Albedos follow the ice at every sub-step: holding them over a
        // whole step delays the melt-out of the ice and lets it swing
        // from one year to the next.
        for (int s = 0; s < substeps_; ++s) {
            for (std::size_t i = 0; i < n; ++i) {
                const Cell& c = cells_[i];
                const double q = insolation[index(k, i)];
                q_land[i] = c.land > 0.0 ? q * (1.0 - (p.albedo_land + (p.albedo_ice - p.albedo_land) *
                                                                           land_ice_cover(c, t_land[i])))
                                         : 0.0;
                q_sea[i] = c.land < 1.0 ? q * (1.0 - sea_albedo(e_sea[i])) : 0.0;
                t_sea[i] = sea_temperature(e_sea[i], q_sea[i], g_k ? g_k[i] : 0.0);
                mean[i] = c.land * t_land[i] + (1.0 - c.land) * t_sea[i];
                const double taken = c.land * q_land[i] + (1.0 - c.land) * q_sea[i];
                absorbed += c.area * taken;
                if (g_k) {
                    const double sh = shade[index(k, i)];
                    shaded += c.area * taken * (1.0 / sh - 1.0);  // with the reference, minus now
                    greenhouse += c.area * g_k[i];
                }
            }
            for (std::size_t i = 0; i < n; ++i) {
                const Cell& c = cells_[i];
                const std::size_t j = 3 * i;
                const double transport = kc[j] * (mean[nb[j]] - mean[i]) + kc[j + 1] * (mean[nb[j + 1]] - mean[i]) +
                                         kc[j + 2] * (mean[nb[j + 2]] - mean[i]);
                const double exchange = nu * (t_sea[i] - t_land[i]);  // into the land, per m² of contact
                const double kept = g_k ? g_k[i] : 0.0;
                const double out_land = p.olr_a_wm2 + p.olr_b_wm2k * t_land[i] - kept;
                const double out_sea = p.olr_a_wm2 + p.olr_b_wm2k * t_sea[i] - kept;
                if (c.land > 0.0) {
                    t_land[i] += h / c_land * (q_land[i] - out_land + transport + (1.0 - c.land) * exchange);
                }
                if (c.land < 1.0) {
                    e_sea[i] += h * (q_sea[i] - out_sea + transport - c.land * exchange);
                    if (e_sea[i] < e_floor) {  // the deep ocean warms the base of thick ice
                        deep += c.area * (1.0 - c.land) * (e_floor - e_sea[i]) / h;
                        e_sea[i] = e_floor;
                    }
                }
                emitted += c.area * (c.land * out_land + (1.0 - c.land) * out_sea);
            }
        }
    }
    absorbed_ = absorbed / (static_cast<double>(steps) * substeps_);
    emitted_ = emitted / (static_cast<double>(steps) * substeps_);
    deep_ocean_ = deep / (static_cast<double>(steps) * substeps_);
    cloud_shade_ = shaded / (static_cast<double>(steps) * substeps_);
    cloud_greenhouse_ = greenhouse / (static_cast<double>(steps) * substeps_);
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

double ClimateMap::insulation(double thickness_m) const {
    const double h = std::max(0.0, thickness_m);
    return h * h / (h + params_.thin_ice_m);
}

double ClimateMap::ice_cover(double temperature_c) const {
    return 0.5 * (1.0 - std::tanh((temperature_c - params_.ice_temperature_c) / params_.ice_transition_k));
}

double ClimateMap::sea_ice_cover(double thickness_m) const {
    return std::tanh(std::max(0.0, thickness_m) / params_.sea_ice_albedo_thickness_m);
}

double ClimateMap::ice_sheet_cover(double thickness_m) { return std::tanh(std::max(0.0, thickness_m) / 10.0); }

double ClimateMap::land_ice_cover(const Cell& c, double land_temperature_c) const {
    const double surface = land_temperature_c - params_.lapse_rate_k_per_km * (c.land_height_km + c.land_ice_m / 1000.0);
    return std::max(ice_cover(surface), ice_sheet_cover(c.land_ice_m));
}

double ClimateMap::land_surface_sample(int k, std::size_t i) const {
    const Cell& c = cells_[i];
    return land_sample(k, i) - params_.lapse_rate_k_per_km * (c.land_height_km + c.land_ice_m / 1000.0);
}

double ClimateMap::sample(int k, std::size_t i) const {
    const double f = cells_[i].land;
    return f * land_sample(k, i) + (1.0 - f) * sea_sample(k, i);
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
    // Land columns read the land of the nearby cells, sea columns their sea.
    const ColumnLink& link = columns_[column];
    const bool land = link.height_km >= 0.0;
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
        const std::size_t i = link.cell[e];
        const double share = land ? cells_[i].land : 1.0 - cells_[i].land;
        const double w = link.weight[e] * share;
        sum += w * (land ? land_sample(k, i) : sea_sample(k, i));
        weight += w;
    }
    return weight > 0.0 ? sum / weight : sample(k, link.cell[0]);
}

double ClimateMap::column_field(std::size_t column, std::span<const double> per_cell) const {
    if (per_cell.size() != cells_.size()) throw std::invalid_argument("climate map: per_cell must hold one value per mesh cell");
    const ColumnLink& link = columns_[column];
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
        sum += link.weight[e] * per_cell[link.cell[e]];
        weight += link.weight[e];
    }
    return sum / weight;
}

double ClimateMap::column_sea_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    if (link.height_km >= 0.0) return 0.0;
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t e = 0; e < 4; ++e) {
        const std::size_t i = link.cell[e];
        const double w = link.weight[e] * (1.0 - cells_[i].land);
        sum += w * sea_ice_sample(k, i);
        weight += w;
    }
    return weight > 0.0 ? sum / weight : 0.0;
}

double ClimateMap::column_surface_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    const double t = column_sample(k, column);
    if (link.height_km < 0.0) return t;
    const double ice_km = cells_[link.cell[0]].land_ice_m / 1000.0;
    return t - params_.lapse_rate_k_per_km * (link.height_km + ice_km);
}

double ClimateMap::column_ice_sample(int k, std::size_t column) const {
    const ColumnLink& link = columns_[column];
    if (link.height_km < 0.0) return sea_ice_cover(column_sea_ice_sample(k, column));
    return std::max(ice_cover(column_surface_sample(k, column)), ice_sheet_cover(cells_[link.cell[0]].land_ice_m));
}

double ClimateMap::temperature(double t_days, std::size_t column) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * column_sample(k0, column) + w * column_sample(k1, column);
}

double ClimateMap::surface_temperature(double t_days, std::size_t column) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * column_surface_sample(k0, column) + w * column_surface_sample(k1, column);
}

double ClimateMap::sea_ice_thickness(double t_days, std::size_t column) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * column_sea_ice_sample(k0, column) + w * column_sea_ice_sample(k1, column);
}

double ClimateMap::ice(double t_days, std::size_t column) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * column_ice_sample(k0, column) + w * column_ice_sample(k1, column);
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
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = cells_[i];
        const double land = (1.0 - w) * land_ice_cover(c, land_sample(k0, i)) + w * land_ice_cover(c, land_sample(k1, i));
        const double sea = sea_ice_cover((1.0 - w) * sea_ice_sample(k0, i) + w * sea_ice_sample(k1, i));
        sum += c.area * (c.land * land + (1.0 - c.land) * sea);
    }
    return sum;
}

double ClimateMap::sea_ice_area(double t_days) const {
    int k0 = 0;
    int k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    double sum = 0.0;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = cells_[i];
        sum += c.area * (1.0 - c.land) * sea_ice_cover((1.0 - w) * sea_ice_sample(k0, i) + w * sea_ice_sample(k1, i));
    }
    return sum;
}

double ClimateMap::permanent_ice_area() const {
    double sum = 0.0;
    for (const Cell& c : cells_) sum += c.area * c.permanent_ice;
    return sum;
}

}  // namespace sphorex::procgen
