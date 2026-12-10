// ClimateMap::Solver: the solution of the climate, stepped through whole years until one
// repeats the one before.
#include "sphorex/climate/climate_map.hpp"
#include "detail.hpp"
#include "../parallel.hpp"
#include "../star/detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace sphorex::climate {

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

/// tanh(x), skipping the call where it is ±1 to the last bit (tanh(22) is
/// 1 − 1.6e-19): most cells are far from their ice transitions.
double saturating_tanh(double x) {
    constexpr double kSaturated = 22.0;
    if (x >= kSaturated) return 1.0;
    if (x <= -kSaturated) return -1.0;
    return std::tanh(x);
}

}  // namespace

/// Solves the climate of a map whose cells are ready, and leaves in it every
/// snapshot, the budget and how the spin-up went.
class ClimateMap::Solver {
public:
    explicit Solver(ClimateMap& map) : map_(map), params_(map.params_), cells_(map.cells_) {}

    void run(const star::StarSystem& star, const ClimateMap* warm_start);

private:
    /// What drives the climate: the starlight and the clouds.
    struct Forcing {
        // Steps × cells; the clouds' are empty without clouds.
        std::vector<double> insolation;  ///< daily mean starlight, under the clouds' shade (W/m²)
        std::vector<double> shade;       ///< factor of the clouds on it, against the reference cover
        std::vector<double> held;        ///< infrared the clouds hold back, against the reference (W/m²)

        [[nodiscard]] bool clouds() const { return !held.empty(); }
    };
    /// The land and the sea as they are stepped.
    struct State {
        std::vector<double> t_land;  ///< land temperature at sea level (°C)
        std::vector<double> e_sea;   ///< sea enthalpy (J/m²): 0 at the freezing point, < 0 under ice
    };
    /// What the steps of a year read of the cells, and where they work.
    struct Year {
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

    /// Sets the map's sub-steps, within the stability limit of every state.
    void fit_substeps();
    [[nodiscard]] State initial_state(const star::StarSystem& star, const ClimateMap* warm_start) const;
    /// Daily mean starlight at the middle of each step, steps × cells.
    [[nodiscard]] std::vector<double> insolation_table(const star::StarSystem& star) const;
    /// The starlight under the clouds' shade, and the infrared they hold back.
    [[nodiscard]] Forcing make_forcing(const star::StarSystem& star) const;
    [[nodiscard]] Year make_year() const;
    /// Runs whole years until the climate repeats itself (or the cap).
    void spin_up();
    /// One year of sub-steps: its snapshots and its energy budget.
    void run_year();
    // On this thread's part of the cells:
    /// the state kept as snapshot k,
    void record_snapshot(int k, const detail::Part& part);
    /// the first half of a sub-step of step k: the starlight absorbed and the
    /// temperatures, with the cells' means in `mean`,
    void absorb(int k, std::vector<double>& mean, const detail::Part& part);
    /// and the second, once every mean is written: the heat exchanged between
    /// the cells, between land and sea and with space.
    void exchange(int k, const std::vector<double>& mean, const detail::Part& part);
    /// The global annual means of the year's budget.
    void sum_budget();

    /// Heat capacities of the land and of the sea's mixed layer, J/(m²·K).
    [[nodiscard]] double land_heat_capacity() const { return kWaterHeatCapacity * params_.land_heat_capacity_m; }
    [[nodiscard]] double sea_heat_capacity() const { return kWaterHeatCapacity * params_.mixed_layer_depth_m; }
    /// Insulating thickness d(h) of sea ice h metres thick.
    [[nodiscard]] double insulation(double thickness_m) const;
    /// Sea surface temperature from its enthalpy, given the starlight it
    /// absorbs and the infrared held back (only needed under ice).
    [[nodiscard]] double sea_temperature(double enthalpy, double absorbed, double held_back) const;
    [[nodiscard]] double sea_albedo(double enthalpy) const;

    ClimateMap& map_;
    const ClimateParams& params_;
    const std::vector<Cell>& cells_;
    Forcing forcing_;
    State state_;
    Year year_;
};

void ClimateMap::solve(const star::StarSystem& star, const ClimateMap* warm_start) {
    Solver(*this).run(star, warm_start);
}

void ClimateMap::Solver::run(const star::StarSystem& star, const ClimateMap* warm_start) {
    fit_substeps();
    state_ = initial_state(star, warm_start);
    forcing_ = make_forcing(star);
    year_ = make_year();
    spin_up();
}

double ClimateMap::Solver::insulation(double thickness_m) const {
    const double h = std::max(0.0, thickness_m);
    return h * h / (h + params_.thin_ice_m);
}

std::vector<double> ClimateMap::Solver::insolation_table(const star::StarSystem& star) const {
    // At the middle of each step: daily_mean_insolation_factor, with the
    // latitudes' sines computed once.
    const std::size_t n = cells_.size();
    const int steps = params_.steps_per_year;
    const double dt_days = map_.year_days_ / steps;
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
            insolation[map_.index(k, i)] = flux * star::detail::insolation_factor(sin_lat[i], cos_lat[i], sin_d, cos_d);
        }
    }
    return insolation;
}

ClimateMap::Solver::Forcing ClimateMap::Solver::make_forcing(const star::StarSystem& star) const {
    // Clouds against the reference cover: shade (a factor on the starlight
    // that reaches the surface's albedo) and greenhouse (infrared held back).
    Forcing out;
    out.insolation = insolation_table(star);
    if (map_.clouds_.empty()) return out;
    const ClimateParams& p = params_;
    out.shade.resize(map_.clouds_.size());
    out.held.resize(map_.clouds_.size());
    const double reference = 1.0 - p.cloud_albedo * p.cloud_reference_cover;
    for (std::size_t j = 0; j < map_.clouds_.size(); ++j) {
        out.shade[j] = (1.0 - p.cloud_albedo * map_.clouds_[j]) / reference;
        out.held[j] = p.cloud_greenhouse_wm2 * (map_.clouds_[j] - p.cloud_reference_cover);
        out.insolation[j] *= out.shade[j];
    }
    return out;
}

void ClimateMap::Solver::fit_substeps() {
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
                           (map_.clouds_.empty() ? 0.0 : p.cloud_greenhouse_wm2 * p.cloud_reference_cover);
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
    const double dt = map_.year_days_ / p.steps_per_year * kSecondsPerDay;
    double h_max = dt;
    for (const Cell& c : cells_) {
        const double k_sum = c.coupling[0] + c.coupling[1] + c.coupling[2];
        if (c.land > 0.0) h_max = std::min(h_max, 0.95 * c_land / (p.olr_b_wm2k + c.land * k_sum + (1.0 - c.land) * nu));
        if (c.land < 1.0) h_max = std::min(h_max, 0.95 * c_sea_min / (p.olr_b_wm2k + (1.0 - c.land) * k_sum + c.land * nu));
    }
    map_.substeps_ = std::max(1, static_cast<int>(std::ceil(dt / h_max)));
}

ClimateMap::Solver::State ClimateMap::Solver::initial_state(const star::StarSystem& star,
                                                            const ClimateMap* warm_start) const {
    // Land temperature and sea enthalpy: the warm start, or the zonal model
    // at t = 0 (cold sea starts with thin ice).
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const double c_sea = sea_heat_capacity();
    const double t_freeze = p.sea_freezing_c;
    State state{std::vector<double>(n), std::vector<double>(n)};
    auto& [t_land, e_sea] = state;
    if (warm_start && warm_start->mesh_depth_ == map_.mesh_depth_ && warm_start->cells_.size() == n) {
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

// The ice covers are here, and not with what the climate answers, so that the
// compiler can inline them in absorb().
double ClimateMap::ice_cover(double temperature_c) const {
    return 0.5 * (1.0 - saturating_tanh((temperature_c - params_.ice_temperature_c) / params_.ice_transition_k));
}

double ClimateMap::sea_ice_cover(double thickness_m) const {
    return saturating_tanh(std::max(0.0, thickness_m) / params_.sea_ice_albedo_thickness_m);
}

double ClimateMap::ice_sheet_cover(double thickness_m) { return std::tanh(std::max(0.0, thickness_m) / 10.0); }

double ClimateMap::Solver::sea_temperature(double enthalpy, double absorbed, double held_back) const {
    // Under ice, it tends to T_freeze as the ice vanishes, so it is
    // continuous with the open water.
    const ClimateParams& p = params_;
    if (enthalpy >= 0.0) return p.sea_freezing_c + enthalpy / sea_heat_capacity();
    const double d = insulation(-enthalpy / kIceLatentHeat);
    const double t = (p.sea_ice_conductivity_wmk * p.sea_freezing_c + d * (absorbed + held_back - p.olr_a_wm2)) /
                     (p.sea_ice_conductivity_wmk + d * p.olr_b_wm2k);
    return std::min(t, 0.0);
}

double ClimateMap::Solver::sea_albedo(double enthalpy) const {
    const ClimateParams& p = params_;
    if (enthalpy >= 0.0) return p.albedo_ocean;  // no ice (and no tanh to take)
    return p.albedo_ocean +
           (p.albedo_ice - p.albedo_ocean) * map_.sea_ice_cover(std::max(0.0, -enthalpy) / kIceLatentHeat);
}

void ClimateMap::Solver::spin_up() {
    // Whole years until one repeats the previous one (see ZonalClimate). The
    // state is compared in kelvin: land temperature, sea enthalpy / C_sea.
    // Near the periodic state the years are accelerated (Anderson mixing):
    // the next year starts from the combination of the last few that best
    // cancels their drift.
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    auto& [t_land, e_sea] = state_;
    const double c_land = land_heat_capacity();
    const double c_sea = sea_heat_capacity();
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    double relax = 0.0;
    for (const Cell& c : cells_) {
        relax = std::max(relax, (c.land * c_land + (1.0 - c.land) * c_sea) / p.olr_b_wm2k);
    }
    const double relax_years = relax / (map_.year_days_ * kSecondsPerDay);
    const double max_drift = p.tolerance_k / std::max(1.0, relax_years);
    map_.land_.assign(static_cast<std::size_t>(p.steps_per_year) * n, 0.0);
    map_.sea_.assign(map_.land_.size(), 0.0);
    map_.sea_ice_.assign(map_.land_.size(), 0.0);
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
    YearHistory history;
    double last_change = std::numeric_limits<double>::infinity();
    for (int year = 1; year <= p.max_spinup_years; ++year) {
        pack(x);
        const std::vector<double> start_sea = e_sea;
        run_year();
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
                const double q = forcing_.insolation[map_.index(0, i)] * (1.0 - sea_albedo(e_sea[i]));
                const double held = forcing_.clouds() ? forcing_.held[map_.index(0, i)] : 0.0;
                sea_change = sea_temperature(e_sea[i], q, held) - map_.sea_[map_.index(0, i)];
            }
            change = std::max({change, std::abs(drift[2 * i]), std::abs(sea_change)});
        }
        map_.spinup_years_ = year;
        if (change < max_drift) {
            map_.converged_ = true;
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

ClimateMap::Solver::Year ClimateMap::Solver::make_year() const {
    const std::size_t n = cells_.size();
    Year year;
    year.neighbor.resize(3 * n);
    year.coupling.resize(3 * n);
    for (auto* v : {&year.land, &year.area, &year.lapse, &year.sheet, &year.q_land, &year.q_sea, &year.t_sea,
                    &year.means[0], &year.means[1]}) {
        v->resize(n);
    }
    if (!map_.clouds_.empty()) year.unshaded.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Cell& c = cells_[i];
        for (std::size_t e = 0; e < 3; ++e) {
            year.neighbor[3 * i + e] = map_.mesh_->neighbors(i)[e];
            year.coupling[3 * i + e] = c.coupling[e];
        }
        year.land[i] = c.land;
        year.area[i] = c.area;
        year.lapse[i] = map_.height_cooling(c.land_height_km, c.land_ice_m);
        year.sheet[i] = ice_sheet_cover(c.land_ice_m);
    }
    return year;
}

void ClimateMap::Solver::run_year() {
    const std::size_t n = cells_.size();
    year_.budget.assign(detail::block_count(n), {});
    detail::in_parallel(n, [&](const detail::Part& part) {
        std::size_t current = 0;
        for (int k = 0; k < params_.steps_per_year; ++k) {
            record_snapshot(k, part);
            // Albedos follow the ice at every sub-step: holding them over a
            // whole step delays the melt-out of the ice and lets it swing
            // from one year to the next.
            for (int s = 0; s < map_.substeps_; ++s) {
                absorb(k, year_.means[current], part);
                part.sync();  // every mean is written
                exchange(k, year_.means[current], part);
                // The next sub-step writes the other means: a thread there has
                // passed this sub-step's sync, so no one reads them any more.
                current = 1 - current;
            }
        }
    });
    sum_budget();
}

void ClimateMap::Solver::record_snapshot(int k, const detail::Part& part) {
    auto& [t_land, e_sea] = state_;
    const double* held = forcing_.clouds() ? &forcing_.held[map_.index(k, 0)] : nullptr;
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const std::size_t at = map_.index(k, i);
        if (held) year_.unshaded[i] = 1.0 / forcing_.shade[at] - 1.0;
        const double q = forcing_.insolation[at] * (1.0 - sea_albedo(e_sea[i]));
        const double t_sea = sea_temperature(e_sea[i], q, held ? held[i] : 0.0);
        if (year_.land[i] == 0.0) t_land[i] = t_sea;
        map_.land_[at] = t_land[i];
        map_.sea_[at] = t_sea;
        map_.sea_ice_[at] = std::max(0.0, -e_sea[i]) / kIceLatentHeat;
    }
}

void ClimateMap::Solver::absorb(int k, std::vector<double>& mean, const detail::Part& part) {
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    const auto& [t_land, e_sea] = state_;
    const double* insolation = &forcing_.insolation[map_.index(k, 0)];
    const double* held = forcing_.clouds() ? &forcing_.held[map_.index(k, 0)] : nullptr;
    for (std::size_t b = part.first_block(); b < part.end_block(); ++b) {
        Year::Budget& sum = year_.budget[b];
        const std::size_t end = std::min(n, (b + 1) * detail::kBlockCells);
        for (std::size_t i = b * detail::kBlockCells; i < end; ++i) {
            const double f = year_.land[i];
            const double q = insolation[i];
            double q_land = 0.0;
            if (f > 0.0) {
                const double ice = std::max(map_.ice_cover(t_land[i] - year_.lapse[i]), year_.sheet[i]);
                q_land = q * (1.0 - (p.albedo_land + (p.albedo_ice - p.albedo_land) * ice));
            }
            const double q_sea = f < 1.0 ? q * (1.0 - sea_albedo(e_sea[i])) : 0.0;
            const double t_sea = sea_temperature(e_sea[i], q_sea, held ? held[i] : 0.0);
            year_.q_land[i] = q_land;
            year_.q_sea[i] = q_sea;
            year_.t_sea[i] = t_sea;
            mean[i] = f * t_land[i] + (1.0 - f) * t_sea;
            const double taken = f * q_land + (1.0 - f) * q_sea;
            sum.absorbed += year_.area[i] * taken;
            if (held) {
                sum.shaded += year_.area[i] * taken * year_.unshaded[i];  // with the reference, minus now
                sum.greenhouse += year_.area[i] * held[i];
            }
        }
    }
}

void ClimateMap::Solver::exchange(int k, const std::vector<double>& mean, const detail::Part& part) {
    const ClimateParams& p = params_;
    const std::size_t n = cells_.size();
    auto& [t_land, e_sea] = state_;
    const double* held = forcing_.clouds() ? &forcing_.held[map_.index(k, 0)] : nullptr;
    const double c_land = land_heat_capacity();
    const double h = map_.year_days_ / p.steps_per_year * kSecondsPerDay / map_.substeps_;
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    for (std::size_t b = part.first_block(); b < part.end_block(); ++b) {
        Year::Budget& sum = year_.budget[b];
        const std::size_t end = std::min(n, (b + 1) * detail::kBlockCells);
        for (std::size_t i = b * detail::kBlockCells; i < end; ++i) {
            const double f = year_.land[i];
            const double t_sea = year_.t_sea[i];
            const std::uint32_t* other = &year_.neighbor[3 * i];
            const double* coupling = &year_.coupling[3 * i];
            const double transport = coupling[0] * (mean[other[0]] - mean[i]) +
                                     coupling[1] * (mean[other[1]] - mean[i]) +
                                     coupling[2] * (mean[other[2]] - mean[i]);
            const double from_sea = p.coast_exchange_wm2k * (t_sea - t_land[i]);  // into the land, per m² of contact
            const double kept = held ? held[i] : 0.0;
            const double out_land = p.olr_a_wm2 + p.olr_b_wm2k * t_land[i] - kept;
            const double out_sea = p.olr_a_wm2 + p.olr_b_wm2k * t_sea - kept;
            if (f > 0.0) {
                t_land[i] += h / c_land * (year_.q_land[i] - out_land + transport + (1.0 - f) * from_sea);
            }
            if (f < 1.0) {
                e_sea[i] += h * (year_.q_sea[i] - out_sea + transport - f * from_sea);
                if (e_sea[i] < e_floor) {  // the deep ocean warms the base of thick ice
                    sum.deep += year_.area[i] * (1.0 - f) * (e_floor - e_sea[i]) / h;
                    e_sea[i] = e_floor;
                }
            }
            sum.emitted += year_.area[i] * (f * out_land + (1.0 - f) * out_sea);
        }
    }
}

void ClimateMap::Solver::sum_budget() {
    Year::Budget total;
    for (const Year::Budget& b : year_.budget) {
        total.absorbed += b.absorbed;
        total.emitted += b.emitted;
        total.deep += b.deep;
        total.shaded += b.shaded;
        total.greenhouse += b.greenhouse;
    }
    const double substeps = static_cast<double>(params_.steps_per_year) * map_.substeps_;
    map_.absorbed_ = total.absorbed / substeps;
    map_.emitted_ = total.emitted / substeps;
    map_.deep_ocean_ = total.deep / substeps;
    map_.cloud_shade_ = total.shaded / substeps;
    map_.cloud_greenhouse_ = total.greenhouse / substeps;
}

}  // namespace sphorex::climate
