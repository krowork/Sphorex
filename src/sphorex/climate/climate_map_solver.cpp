// ClimateMap::Solver: the solution of the climate, stepped through whole years until one
// repeats the one before.
#include "sphorex/climate/climate_map.hpp"
#include "detail.hpp"
#include "../parallel.hpp"
#include "../simd.hpp"
#include "../star/detail.hpp"

#include <algorithm>
#include <array>
#include <bit>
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
// The loops over the cells multiply by reciprocals: a division takes several
// times as long.
constexpr double kPerIceLatentHeat = 1.0 / kIceLatentHeat;
/// Sea ice this thick (m) takes the ocean's heat (ocean_ice_flux_wm2) in
/// full; thinner, in proportion.
constexpr double kBasalRampM = 0.1;
/// The water that comes up into the mixed layer is this much as far above
/// the freezing point as the mixed layer's (the top of the thermocline).
constexpr double kBelowShare = 0.6;
/// The deep ocean gives the heat the upwelling took back to the seas of
/// its latitudes: bands this wide (degrees), blended linearly between their
/// middles.
constexpr double kReturnBandDeg = 10.0;
constexpr int kReturnBands = 18;
/// Bands of latitude of the zonal means the diffusion keeps apart: half as
/// many again as the cells are wide (some 5° on a mesh of depth 7, 11° at
/// 5), so that none is empty but at the poles, up to this many.
constexpr int kZonalBands = 90;
constexpr double kZonalBandCells = 1.5;

/// The two bands a latitude (radians) is blended from, and the second's weight.
struct ReturnBands {
    int first = 0;
    double second_weight = 0.0;
};
ReturnBands return_bands(double latitude) {
    const double x = std::clamp((latitude * 180.0 / kPi + 90.0) / kReturnBandDeg - 0.5, 0.0, kReturnBands - 1.0);
    const int first = std::min(static_cast<int>(x), kReturnBands - 2);
    return {first, x - first};
}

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

/// tanh(x), with an error under 1e-15. The same formula everywhere, without
/// calls or branches, so that the loops over the cells take several at once
/// (std::tanh was a good part of the climate's time).
inline double smooth_tanh(double x) {
    // With y = −2|x|: tanh |x| = (1 − eʸ) / (1 + eʸ). At 22 it is 1 to the
    // last bit.
    const double y = -2.0 * std::min(std::abs(x), 22.0);
    // y = k·ln 2 + 2z with |z| ≤ ln 2 / 4: adding kRound leaves k in the last
    // bits of the sum.
    constexpr double kRound = 0x1.8p52;
    const double shifted = y * 1.4426950408889634 + kRound;
    const double k = shifted - kRound;
    const double z = 0.5 * ((y - k * 0x1.62e42fee00000p-1) - k * 0x1.a39ef35793c76p-33);
    const double power = std::bit_cast<double>((std::bit_cast<std::uint64_t>(shifted) + 1023) << 52);  // 2ᵏ
    // tanh z = n / d, by its continued fraction: so eʸ = 2ᵏ·(d + n) / (d − n),
    // and a single division is left.
    const double z2 = z * z;
    const double n = z * (135135.0 + z2 * (17325.0 + z2 * (378.0 + z2)));
    const double d = 135135.0 + z2 * (62370.0 + z2 * (3150.0 + z2 * 28.0));
    const double below = d - n;
    const double above = power * (d + n);
    return std::copysign((below - above) / (below + above), x);
}

/// Cells whose ice covers absorb() works out together.
constexpr std::size_t kIceCells = 32;

/// smooth_tanh() of some cells, in place. Most are far from their ice
/// transitions: where all are (0, or 1 to the last bit) there is nothing to
/// work out.
SPHOREX_WIDE void smooth_tanh_of(std::array<double, kIceCells>& x) {
    int between = 0;
    for (const double v : x) between += static_cast<int>(v != 0.0) & static_cast<int>(std::abs(v) < 22.0);
    if (between == 0) {
        for (double& v : x) v = std::clamp(v, -1.0, 1.0);
    } else {
        for (double& v : x) v = smooth_tanh(v);
    }
}

}  // namespace

/// Solves the climate of a map whose cells are ready, and leaves in it every
/// snapshot, the budget and how the spin-up went.
class ClimateMap::Solver {
public:
    explicit Solver(ClimateMap& map)
        : map_(map), params_(map.params_), cells_(map.cells_), per_sea_heat_(1.0 / sea_heat_capacity()) {}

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
        std::array<std::vector<std::uint32_t>, 4> neighbor;  ///< by side
        std::array<std::vector<double>, 4> coupling;         ///< by side
        std::array<std::vector<std::uint32_t>, 4> corner;    ///< the cells over the corners
        std::array<std::vector<double>, 4> corner_coupling;
        std::vector<double> land;             ///< land fraction
        /// The currents: how fast the water across each side warms or cools
        /// the cell's sea, per kelvin of difference (1/s; see make_year()):
        /// between open seas, and where either has ice.
        std::array<std::vector<double>, 4> current;
        std::array<std::vector<double>, 4> current_upstream;
        /// The upwelling of every step: how fast it cools the mixed layer,
        /// per kelvin over the freezing point (1/s; steps × cells).
        std::vector<double> lift;
        std::vector<double> area;
        /// The cell's band of latitude for the zonal means, and the band
        /// below its latitude and how far it is towards the next, to read
        /// them between the bands' middles.
        std::vector<std::uint32_t> zonal_band, zonal_below;
        std::vector<double> zonal_above;
        /// How many bands there are; the area of each, of the nearest filled
        /// one for an empty band (at a pole), and that one.
        int zonal_bands = 0;
        std::array<double, kZonalBands> zonal_area{};
        std::array<std::uint32_t, kZonalBands> zonal_source{};
        /// Per block of cells and band, the sum of area × mean temperature,
        /// written by a sub-step with its means: two of them, in turn.
        std::array<std::vector<double>, 2> zonal_sums;
        // What land_ice_cover() takes of the cell.
        std::vector<double> lapse;  ///< to the land surface (K)
        std::vector<double> sheet;  ///< cover of the ice sheet

        /// Per step: the share of starlight the clouds take, against the
        /// reference: 1 / shade − 1 (empty without clouds).
        std::vector<double> unshaded;
        // Per sub-step: the ice, the starlight absorbed and the sea surface
        // temperature.
        std::vector<double> ice_land;  ///< cover of the land, and
        std::vector<double> ice_sea;   ///< of the sea
        std::vector<double> q_land;
        std::vector<double> q_sea;
        std::vector<double> t_sea;
        /// The cells' mean temperature, written by a sub-step while the one
        /// before may still be read by the neighbours: two of them, in turn.
        std::array<std::vector<double>, 2> means;
        /// The water under the ice, or at the surface (°C), in turn as the means.
        std::array<std::vector<double>, 2> waters;

        /// The year's budget, summed over the sub-steps in each cell (W/m² of
        /// the cell).
        std::vector<double> absorbed, emitted, deep, shaded, greenhouse;
        /// The heat the upwelling took from the cell's sea (W/m² of sea, summed).
        std::vector<double> upwelled;
    };

    /// Where step k of cell i is in the tables of the forcing (k-major).
    [[nodiscard]] std::size_t index(int k, std::size_t i) const {
        return static_cast<std::size_t>(k) * cells_.size() + i;
    }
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
    void absorb(int k, std::vector<double>& mean, std::vector<double>& water, const detail::Part& part);
    /// and the second, once every mean is written: the heat exchanged between
    /// the cells, between land and sea and with space.
    void exchange(int k, const std::vector<double>& mean, const std::vector<double>& water,
                  const std::array<double, kZonalBands>& zonal, const detail::Part& part);
    /// The sums of zonal_sums of this thread's blocks, from their means;
    void sum_zonal(const std::vector<double>& mean, std::vector<double>& sums, const detail::Part& part) const;
    /// and, once all are written, the zonal mean temperature of every band.
    [[nodiscard]] std::array<double, kZonalBands> zonal_means(const std::vector<double>& sums) const;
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
    double per_sea_heat_;  ///< 1 / sea_heat_capacity()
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
    detail::in_parallel(insolation.size(), [&](const detail::Part& part) {
        const auto [first, last] = part.items(static_cast<std::size_t>(steps));
        for (int k = static_cast<int>(first); k < static_cast<int>(last); ++k) {
            const double t = (k + 0.5) * dt_days;
            const double flux = star.flux(t);
            const double declination = star.subsolar_latitude(t);
            const double sin_d = std::sin(declination);
            const double cos_d = std::cos(declination);
            for (std::size_t i = 0; i < n; ++i) {
                insolation[index(k, i)] =
                    flux * star::detail::insolation_factor(sin_lat[i], cos_lat[i], sin_d, cos_d);
            }
        }
    });
    return insolation;
}

ClimateMap::Solver::Forcing ClimateMap::Solver::make_forcing(const star::StarSystem& star) const {
    // Clouds against the reference cover: shade (a factor on the starlight
    // that reaches the surface's albedo) and greenhouse (infrared held back).
    Forcing out;
    out.insolation = insolation_table(star);
    if (!map_.has_clouds()) return out;
    const ClimateParams& p = params_;
    const std::span<const double> clouds = map_.clouds_.samples();
    out.shade.resize(clouds.size());
    out.held.resize(clouds.size());
    const double reference = 1.0 - p.cloud_albedo * p.cloud_reference_cover;
    const bool kinds = map_.kind_shade_.cell_count() > 0;
    const std::span<const double> shading = kinds ? map_.kind_shade_.samples() : clouds;
    const std::span<const double> holding = kinds ? map_.kind_held_.samples() : clouds;
    for (std::size_t j = 0; j < clouds.size(); ++j) {
        out.shade[j] = (1.0 - p.cloud_albedo * shading[j]) / reference;
        out.held[j] = p.cloud_greenhouse_wm2 * (holding[j] - p.cloud_reference_cover);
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
                           (!map_.has_clouds() ? 0.0 : p.cloud_greenhouse_wm2 * p.cloud_reference_cover);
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
        const double k_sum = c.total_coupling();
        if (c.land > 0.0) h_max = std::min(h_max, 0.95 * c_land / (p.olr_b_wm2k + c.land * k_sum + (1.0 - c.land) * nu));
        if (c.land < 1.0) h_max = std::min(h_max, 0.95 * c_sea_min / (p.olr_b_wm2k + (1.0 - c.land) * k_sum + c.land * nu));
    }
    // The currents and the upwelling act on the water, whatever its ice.
    {
        const double radius_m = map_.planet_radius_km_ * 1000.0;
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            const Cell& c = cells_[i];
            const double sea_m2 = (1.0 - c.land) * c.area * 4.0 * kPi * radius_m * radius_m;
            if (sea_m2 <= 0.0) continue;
            const auto& q = map_.ocean_flow_[i];
            double up = 0.0;
            for (int k = 0; k < p.steps_per_year; ++k) up = std::max(up, map_.upwelling_.sample(k, i));
            const double rate = (std::abs(q[0]) + std::abs(q[1]) + std::abs(q[2]) + std::abs(q[3]) +
                                 (1.0 - kBelowShare) * up * sea_m2) /
                                (sea_m2 * p.mixed_layer_depth_m);
            const double k_sum = c.total_coupling();
            const double rest = (p.olr_b_wm2k + (1.0 - c.land) * k_sum + c.land * nu) / c_sea_min;
            if (rate > 0.0) h_max = std::min(h_max, 0.95 / (rest + rate));
        }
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
        // At the season this one starts in: from one glacial step to the next
        // the precession moves the seasons by some two weeks, and the land
        // of a fortnight earlier would be many degrees off.
        const star::StarSystem& before = warm_start->star_;
        const double day = before.params() == star.params() ? 0.0 : before.day_of_season(star.season(0.0));
        const detail::Moment then = warm_start->moment(day);
        for (std::size_t i = 0; i < n; ++i) {
            t_land[i] = then([&](int k) { return warm_start->land_.sample(k, i); });
            e_sea[i] = then([&](int k) {
                const double ice = warm_start->sea_ice_.sample(k, i);
                return ice > 0.0 ? -kIceLatentHeat * ice
                                 : c_sea * std::max(0.0, warm_start->sea_.sample(k, i) - t_freeze);
            });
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
    return 0.5 * (1.0 - smooth_tanh((temperature_c - params_.ice_temperature_c) * per_ice_transition_));
}

double ClimateMap::sea_ice_cover(double thickness_m) const {
    return smooth_tanh(std::max(0.0, thickness_m) * per_ice_thickness_);
}

double ClimateMap::ice_sheet_cover(double thickness_m) { return smooth_tanh(std::max(0.0, thickness_m) / 10.0); }

double ClimateMap::Solver::sea_temperature(double enthalpy, double absorbed, double held_back) const {
    // Under ice, it tends to T_freeze as the ice vanishes, so it is
    // continuous with the open water.
    const ClimateParams& p = params_;
    // (k·T_freeze + d·(Q − A)) / (k + d·B), with both sides times h + thin_ice_m
    // to take a single division: d = h²/(h + thin_ice_m), see insulation().
    const double h = std::max(0.0, -enthalpy * kPerIceLatentHeat);
    const double conduction = p.sea_ice_conductivity_wmk * (h + p.thin_ice_m);
    const double iced = (conduction * p.sea_freezing_c + h * h * (absorbed + held_back - p.olr_a_wm2)) /
                        (conduction + h * h * p.olr_b_wm2k);
    // The ice melts at 0 °C. Without ice that is T_freeze, which the enthalpy
    // then warms.
    const double no_ice = std::max(0.0, p.sea_freezing_c);
    const double warmest = enthalpy >= 0.0 ? no_ice : 0.0;
    return std::min(iced, warmest) + std::max(0.0, enthalpy) * per_sea_heat_;
}

double ClimateMap::Solver::sea_albedo(double enthalpy) const {
    const ClimateParams& p = params_;
    return p.albedo_ocean +
           (p.albedo_ice - p.albedo_ocean) * map_.sea_ice_cover(std::max(0.0, -enthalpy) * kPerIceLatentHeat);
}

void ClimateMap::Solver::spin_up() {
    // Whole years until one repeats the previous one (see ZonalClimate). The
    // state is compared in kelvin: land temperature, sea enthalpy / C_sea.
    // Near the periodic state the years are accelerated (Anderson mixing):
    // the next year starts from the combination of the last few that best
    // cancels their drift. Ice that lasts the year is the exception: it may
    // thicken for decades towards sea_ice_max_m, and where it thickens the
    // faster the thicker it is, the line through such years puts the zero of
    // its drift at thinner ice, a state the years only move away from.
    // Thinned back there again and again, the ice would never reach its
    // floor, and the climate would cycle. So the acceleration may hurry such
    // ice the way its year moved it, but never turn it back.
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
    for (YearlyField<double>* f : {&map_.land_, &map_.sea_, &map_.sea_ice_}) {
        *f = {p.steps_per_year, n, map_.year_days_, SampleKind::State};
    }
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
    std::vector<char> perennial(n);  ///< sea ice the whole year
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
            perennial[i] = cells_[i].land < 1.0 && e_sea[i] < 0.0 && start_sea[i] < 0.0;
            if (perennial[i]) {
                const double q = forcing_.insolation[index(0, i)] * (1.0 - sea_albedo(e_sea[i]));
                const double held = forcing_.clouds() ? forcing_.held[index(0, i)] : 0.0;
                sea_change = sea_temperature(e_sea[i], q, held) - map_.sea_.sample(0, i);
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
            const bool along = (x[2 * i + 1] - g[2 * i + 1]) * drift[2 * i + 1] > 0.0;
            if (cells_[i].land < 1.0 && (!perennial[i] || along)) e_sea[i] = std::max(e_floor, x[2 * i + 1] * c_sea);
        }
    }
}

ClimateMap::Solver::Year ClimateMap::Solver::make_year() const {
    const std::size_t n = cells_.size();
    Year year;
    for (std::size_t e = 0; e < 4; ++e) {
        year.neighbor[e].resize(n);
        year.coupling[e].resize(n);
        year.corner[e].resize(n);
        year.corner_coupling[e].resize(n);
        year.current[e].assign(n, 0.0);
        year.current_upstream[e].assign(n, 0.0);
    }
    year.lift.assign(static_cast<std::size_t>(params_.steps_per_year) * n, 0.0);
    year.zonal_band.resize(n);
    year.zonal_below.resize(n);
    year.zonal_above.resize(n);
    const double cell_angle = std::sqrt(4.0 * kPi / static_cast<double>(n));
    const int bands = std::clamp(static_cast<int>(std::lround(kPi / (kZonalBandCells * cell_angle))), 2, kZonalBands);
    year.zonal_bands = bands;
    for (std::size_t i = 0; i < n; ++i) {
        const double x = (cells_[i].latitude + kPi / 2.0) / (kPi / bands);
        year.zonal_band[i] = static_cast<std::uint32_t>(std::clamp(static_cast<int>(x), 0, bands - 1));
        const double y = std::clamp(x - 0.5, 0.0, bands - 1.0);
        const int below = std::min(static_cast<int>(y), bands - 2);
        year.zonal_below[i] = static_cast<std::uint32_t>(below);
        year.zonal_above[i] = y - below;
        year.zonal_area[year.zonal_band[i]] += cells_[i].area;
    }
    for (int b = 0; b < bands; ++b) {
        for (int d = 0; d < bands; ++d) {
            const int c = b + (b < bands / 2 ? d : -d);
            if (c >= 0 && c < bands && year.zonal_area[static_cast<std::size_t>(c)] > 0.0) {
                year.zonal_source[static_cast<std::size_t>(b)] = static_cast<std::uint32_t>(c);
                break;
            }
        }
    }
    for (auto& sums : year.zonal_sums) sums.assign(detail::block_count(n) * static_cast<std::size_t>(bands), 0.0);
    for (auto* v : {&year.land, &year.area, &year.lapse, &year.sheet, &year.ice_land, &year.ice_sea, &year.q_land, &year.q_sea, &year.t_sea,
                    &year.means[0], &year.means[1], &year.waters[0], &year.waters[1], &year.absorbed, &year.emitted,
                    &year.deep, &year.shaded, &year.greenhouse, &year.upwelled}) {
        v->resize(n);
    }
    if (map_.has_clouds()) year.unshaded.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Cell& c = cells_[i];
        for (std::size_t e = 0; e < 4; ++e) {
            year.neighbor[e][i] = map_.mesh_->neighbors(i)[e];
            year.coupling[e][i] = c.coupling[e];
            year.corner[e][i] = c.corner[e];
            year.corner_coupling[e][i] = c.corner_coupling[e];
        }
        year.land[i] = c.land;
        year.area[i] = c.area;
        year.lapse[i] = map_.height_cooling(c.land_height_km, c.land_ice_m);
        year.sheet[i] = ice_sheet_cover(c.land_ice_m);
        const double sea_m2 = (1.0 - c.land) * c.area * 4.0 * kPi * std::pow(map_.planet_radius_km_ * 1000.0, 2);
        if (sea_m2 <= 0.0) continue;
        // Each side's water carries its heat (ρc·q·T across the side, the
        // flow q in): the cell gains ρc·q·(T_side − T) per side, as no water
        // gathers in it. T_side is the upstream water's, or between open seas
        // nearer the mean of both, as far as the diffusion of the cells keeps
        // that from overshooting: upstream alone smears the currents' heat
        // across them, and the flow around a planet without coasts would
        // carry heat polewards. Under ice the diffusion acts on the ice's
        // surface and not on the water, so there it is upstream.
        const double radius_m = map_.planet_radius_km_ * 1000.0;
        for (std::size_t e = 0; e < 4; ++e) {
            const double q = map_.ocean_flow_[i][e];
            if (q == 0.0) continue;
            const std::size_t j = year.neighbor[e][i];
            const double held = c.coupling[e] * c.area * 4.0 * kPi * radius_m * radius_m * (1.0 - c.land) *
                                (1.0 - cells_[j].land);  // W/K, the same from both sides
            const double upstream = std::max(0.5, 1.0 - held / (kWaterHeatCapacity * std::abs(q)));
            const double per_k = q / (sea_m2 * params_.mixed_layer_depth_m);
            year.current[e][i] = (q > 0.0 ? upstream : 1.0 - upstream) * per_k;
            year.current_upstream[e][i] = q > 0.0 ? per_k : 0.0;
        }
        for (int k = 0; k < params_.steps_per_year; ++k) {
            year.lift[index(k, i)] = (1.0 - kBelowShare) * map_.upwelling_.sample(k, i) / params_.mixed_layer_depth_m;
        }
    }
    return year;
}

void ClimateMap::Solver::run_year() {
    const std::size_t n = cells_.size();
    for (auto* sum : {&year_.absorbed, &year_.emitted, &year_.deep, &year_.shaded, &year_.greenhouse, &year_.upwelled}) {
        std::fill(sum->begin(), sum->end(), 0.0);
    }
    const bool zonal_apart = params_.anomaly_diffusion < 1.0;
    detail::in_parallel(n, [&](const detail::Part& part) {
        std::size_t current = 0;
        // The zonal means of the cells' temperatures: every thread sums its
        // own blocks, and once all have, works them all out, block by block
        // (the same whatever the threads), rather than wait for one to.
        std::array<double, kZonalBands> zonal{};
        for (int k = 0; k < params_.steps_per_year; ++k) {
            record_snapshot(k, part);
            // Albedos follow the ice at every sub-step: holding them over a
            // whole step delays the melt-out of the ice and lets it swing
            // from one year to the next.
            for (int s = 0; s < map_.substeps_; ++s) {
                absorb(k, year_.means[current], year_.waters[current], part);
                if (zonal_apart) sum_zonal(year_.means[current], year_.zonal_sums[current], part);
                part.sync();  // every mean is written
                if (zonal_apart) zonal = zonal_means(year_.zonal_sums[current]);
                exchange(k, year_.means[current], year_.waters[current], zonal, part);
                // The next sub-step writes the other means: a thread there has
                // passed this sub-step's sync, so no one reads them any more.
                current = 1 - current;
            }
        }
    });
    sum_budget();
}

void ClimateMap::Solver::sum_zonal(const std::vector<double>& mean, std::vector<double>& sums,
                                   const detail::Part& part) const {
    const auto bands = static_cast<std::size_t>(year_.zonal_bands);
    for (std::size_t block = part.first_block(); block < part.end_block(); ++block) {
        double* sum = &sums[block * bands];
        std::fill(sum, sum + bands, 0.0);
        const std::size_t end = std::min(mean.size(), (block + 1) * detail::kBlockCells);
        for (std::size_t i = block * detail::kBlockCells; i < end; ++i) sum[year_.zonal_band[i]] += year_.area[i] * mean[i];
    }
}

std::array<double, kZonalBands> ClimateMap::Solver::zonal_means(const std::vector<double>& sums) const {
    const auto bands = static_cast<std::size_t>(year_.zonal_bands);
    std::array<double, kZonalBands> total{};
    for (std::size_t at = 0; at < sums.size(); at += bands) {
        for (std::size_t b = 0; b < bands; ++b) total[b] += sums[at + b];
    }
    std::array<double, kZonalBands> band{};
    for (std::size_t b = 0; b < bands; ++b) {
        const std::size_t c = year_.zonal_source[b];
        band[b] = total[c] / year_.zonal_area[c];
    }
    return band;
}

void ClimateMap::Solver::record_snapshot(int k, const detail::Part& part) {
    auto& [t_land, e_sea] = state_;
    const double* held = forcing_.clouds() ? &forcing_.held[index(k, 0)] : nullptr;
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const std::size_t at = index(k, i);
        if (held) {
            year_.unshaded[i] = 1.0 / forcing_.shade[at] - 1.0;
            year_.greenhouse[i] += map_.substeps_ * held[i];
        }
        const double q = forcing_.insolation[at] * (1.0 - sea_albedo(e_sea[i]));
        const double t_sea = sea_temperature(e_sea[i], q, held ? held[i] : 0.0);
        if (year_.land[i] == 0.0) t_land[i] = t_sea;
        map_.land_.sample(k, i) = t_land[i];
        map_.sea_.sample(k, i) = t_sea;
        map_.sea_ice_.sample(k, i) = std::max(0.0, -e_sea[i]) * kPerIceLatentHeat;
    }
}

SPHOREX_WIDE void ClimateMap::Solver::absorb(int k, std::vector<double>& mean, std::vector<double>& water,
                                             const detail::Part& part) {
    // This loop and the one of exchange() take several cells at once: plain
    // arrays, and choices without branches.
    const ClimateParams& p = params_;
    const double* insolation = &forcing_.insolation[index(k, 0)];
    const double* t_land = state_.t_land.data();
    const double* e_sea = state_.e_sea.data();
    const double* land = year_.land.data();
    const double* lapse = year_.lapse.data();
    const double* sheet = year_.sheet.data();
    double* q_land = year_.q_land.data();
    double* q_sea = year_.q_sea.data();
    double* t_sea = year_.t_sea.data();
    double* absorbed = year_.absorbed.data();
    double* means = mean.data();
    double* waters = water.data();
    // The ice covers first, in loops of their own: they take longest.
    double* ice_land = year_.ice_land.data();
    double* ice_sea = year_.ice_sea.data();
    const double warm = p.ice_temperature_c;
    const double per_transition = map_.per_ice_transition_;
    const double per_thickness = map_.per_ice_thickness_ * kPerIceLatentHeat;
    for (std::size_t start = part.first(); start < part.last(); start += kIceCells) {
        const std::size_t count = std::min(kIceCells, part.last() - start);
        std::array<double, kIceCells> x{};
        for (std::size_t j = 0; j < count; ++j) {
            const double cover = (t_land[start + j] - lapse[start + j] - warm) * per_transition;
            x[j] = land[start + j] > 0.0 ? cover : 0.0;
        }
        smooth_tanh_of(x);
        for (std::size_t j = 0; j < count; ++j) ice_land[start + j] = std::max(0.5 * (1.0 - x[j]), sheet[start + j]);
        x = {};
        for (std::size_t j = 0; j < count; ++j) x[j] = std::max(0.0, -e_sea[start + j]) * per_thickness;
        smooth_tanh_of(x);
        for (std::size_t j = 0; j < count; ++j) ice_sea[start + j] = x[j];
    }
    auto step = [&](auto held_back) {
        SPHOREX_EACH_APART
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            const double f = land[i];
            const double albedo_land = p.albedo_land + (p.albedo_ice - p.albedo_land) * ice_land[i];
            const double albedo_sea = p.albedo_ocean + (p.albedo_ice - p.albedo_ocean) * ice_sea[i];
            const double on_land = insolation[i] * (1.0 - albedo_land);
            const double on_sea = insolation[i] * (1.0 - albedo_sea);
            q_land[i] = f > 0.0 ? on_land : 0.0;
            q_sea[i] = f < 1.0 ? on_sea : 0.0;
            t_sea[i] = sea_temperature(e_sea[i], q_sea[i], held_back(i));
            means[i] = f * t_land[i] + (1.0 - f) * t_sea[i];
            waters[i] = p.sea_freezing_c + std::max(0.0, e_sea[i]) * per_sea_heat_;
            absorbed[i] += f * q_land[i] + (1.0 - f) * q_sea[i];
        }
    };
    if (!forcing_.clouds()) {
        step([](std::size_t) { return 0.0; });
        return;
    }
    const double* held = &forcing_.held[index(k, 0)];
    step([held](std::size_t i) { return held[i]; });
    const double* unshaded = year_.unshaded.data();
    double* shaded = year_.shaded.data();
    SPHOREX_EACH_APART
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        shaded[i] += (land[i] * q_land[i] + (1.0 - land[i]) * q_sea[i]) * unshaded[i];  // with the reference, minus now
    }
}

SPHOREX_WIDE void ClimateMap::Solver::exchange(int k, const std::vector<double>& mean, const std::vector<double>& water,
                                               const std::array<double, kZonalBands>& zonal,
                                               const detail::Part& part) {
    const ClimateParams& p = params_;
    const double h = map_.year_days_ / p.steps_per_year * kSecondsPerDay / map_.substeps_;
    const double per_step = 1.0 / h;
    const double per_land = h / land_heat_capacity();
    const double e_floor = -kIceLatentHeat * p.sea_ice_max_m;
    const double ocean_flux = p.ocean_ice_flux_wm2;
    const double per_ramp = kPerIceLatentHeat / kBasalRampM;
    double* t_land = state_.t_land.data();
    double* e_sea = state_.e_sea.data();
    const double* means = mean.data();
    const double* bands = zonal.data();
    const std::uint32_t* below = year_.zonal_below.data();
    const double* above = year_.zonal_above.data();
    // The zonal mean at a cell's latitude, between the bands' middles.
    const auto zonal_at = [&](std::size_t i) {
        return (1.0 - above[i]) * bands[below[i]] + above[i] * bands[below[i] + 1];
    };
    const double apart = p.anomaly_diffusion;
    const double along = 1.0 - apart;
    const double* waters = water.data();
    const double* land = year_.land.data();
    const double* current0 = year_.current[0].data();
    const double* current1 = year_.current[1].data();
    const double* current2 = year_.current[2].data();
    const double* current3 = year_.current[3].data();
    const double* upstream0 = year_.current_upstream[0].data();
    const double* upstream1 = year_.current_upstream[1].data();
    const double* upstream2 = year_.current_upstream[2].data();
    const double* upstream3 = year_.current_upstream[3].data();
    const double* lift = &year_.lift[index(k, 0)];
    double* upwelled = year_.upwelled.data();
    const double c_sea = sea_heat_capacity();
    const double freezing = p.sea_freezing_c;
    const double* returns = map_.upwelling_returns_.data();
    const double* q_land = year_.q_land.data();
    const double* q_sea = year_.q_sea.data();
    const double* t_sea = year_.t_sea.data();
    const std::uint32_t* other0 = year_.neighbor[0].data();
    const std::uint32_t* other1 = year_.neighbor[1].data();
    const std::uint32_t* other2 = year_.neighbor[2].data();
    const std::uint32_t* other3 = year_.neighbor[3].data();
    const double* coupling0 = year_.coupling[0].data();
    const double* coupling1 = year_.coupling[1].data();
    const double* coupling2 = year_.coupling[2].data();
    const double* coupling3 = year_.coupling[3].data();
    const std::uint32_t* corner0 = year_.corner[0].data();
    const std::uint32_t* corner1 = year_.corner[1].data();
    const std::uint32_t* corner2 = year_.corner[2].data();
    const std::uint32_t* corner3 = year_.corner[3].data();
    const double* over0 = year_.corner_coupling[0].data();
    const double* over1 = year_.corner_coupling[1].data();
    const double* over2 = year_.corner_coupling[2].data();
    const double* over3 = year_.corner_coupling[3].data();
    double* emitted = year_.emitted.data();
    double* deep = year_.deep.data();
    auto step = [&](auto held_back) {
        SPHOREX_EACH_APART
        for (std::size_t i = part.first(); i < part.last(); ++i) {
            const double f = land[i];
            // The diffusion of the zonal means in full, and of the
            // departures from them in part (with all of it, of the means).
            const auto spread = [&](const auto& t) {
                const double here = t(i);
                return coupling0[i] * (t(other0[i]) - here) + coupling1[i] * (t(other1[i]) - here) +
                       coupling2[i] * (t(other2[i]) - here) + coupling3[i] * (t(other3[i]) - here) +
                       over0[i] * (t(corner0[i]) - here) + over1[i] * (t(corner1[i]) - here) +
                       over2[i] * (t(corner2[i]) - here) + over3[i] * (t(corner3[i]) - here);
            };
            const double transport =
                apart * spread([&](std::size_t j) { return means[j]; }) + along * spread(zonal_at);
            const double from_sea = p.coast_exchange_wm2k * (t_sea[i] - t_land[i]);  // into the land, per m² of contact
            const double out_land = p.olr_a_wm2 + p.olr_b_wm2k * t_land[i] - held_back(i);
            const double out_sea = p.olr_a_wm2 + p.olr_b_wm2k * t_sea[i] - held_back(i);
            const double warmed = t_land[i] + per_land * (q_land[i] - out_land + transport + (1.0 - f) * from_sea);
            t_land[i] = f > 0.0 ? warmed : t_land[i];
            // The ocean warms the base of the ice (in full from kBasalRampM
            // on, so that it does not switch on and off as thin ice comes and
            // goes), and of the thickest as much as it loses.
            const double basal = ocean_flux * std::clamp(-e_sea[i] * per_ramp, 0.0, 1.0);
            // The currents bring the water of the cells around (see
            // make_year(); between open seas on both sides, or upstream),
            // and the upwelling colder water from below, which the deep
            // ocean makes up for over the seas of its latitudes (`returned`,
            // from the year before).
            const double w = waters[i];
            const double returned = returns[i];
            const double w0 = waters[other0[i]], w1 = waters[other1[i]], w2 = waters[other2[i]], w3 = waters[other3[i]];
            const bool open = w > freezing;
            const double c0 = open && w0 > freezing ? current0[i] : upstream0[i];
            const double c1 = open && w1 > freezing ? current1[i] : upstream1[i];
            const double c2 = open && w2 > freezing ? current2[i] : upstream2[i];
            const double c3 = open && w3 > freezing ? current3[i] : upstream3[i];
            const double carried = c_sea * (c0 * (w0 - w) + c1 * (w1 - w) + c2 * (w2 - w) + c3 * (w3 - w));
            const double cooled = c_sea * lift[i] * (w - freezing);
            const double stored =
                e_sea[i] + h * (q_sea[i] - out_sea + transport - f * from_sea + basal + carried - cooled + returned);
            const double next = f < 1.0 ? stored : e_sea[i];
            e_sea[i] = std::max(e_floor, next);
            deep[i] += (1.0 - f) * ((e_sea[i] - next) * per_step + basal + returned - cooled);
            upwelled[i] += f < 1.0 ? cooled : 0.0;
            emitted[i] += f * out_land + (1.0 - f) * out_sea;
        }
    };
    if (forcing_.clouds()) {
        const double* held = &forcing_.held[index(k, 0)];
        step([held](std::size_t i) { return held[i]; });
    } else {
        step([](std::size_t) { return 0.0; });
    }
}

void ClimateMap::Solver::sum_budget() {
    auto global = [&](const std::vector<double>& per_cell) {
        double sum = 0.0;
        for (std::size_t i = 0; i < per_cell.size(); ++i) sum += year_.area[i] * per_cell[i];
        return sum;
    };
    const double substeps = static_cast<double>(params_.steps_per_year) * map_.substeps_;
    map_.absorbed_ = global(year_.absorbed) / substeps;
    map_.emitted_ = global(year_.emitted) / substeps;
    map_.deep_ocean_ = global(year_.deep) / substeps;
    map_.cloud_shade_ = global(year_.shaded) / substeps;
    map_.cloud_greenhouse_ = global(year_.greenhouse) / substeps;
    // What the upwelling took from the seas, given back to those of its
    // latitudes next year.
    const std::size_t n = year_.area.size();
    std::array<double, kReturnBands> sea{}, upwelled{};
    double total_sea = 0.0, total = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const ReturnBands b = return_bands(cells_[i].latitude);
        const double area = year_.area[i] * (1.0 - year_.land[i]);
        const double taken = area * year_.upwelled[i] / substeps;
        for (const auto& [band, weight] : {std::pair{b.first, 1.0 - b.second_weight}, std::pair{b.first + 1, b.second_weight}}) {
            sea[static_cast<std::size_t>(band)] += weight * area;
            upwelled[static_cast<std::size_t>(band)] += weight * taken;
        }
        total_sea += area;
        total += taken;
    }
    map_.upwelling_returns_.assign(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        const ReturnBands b = return_bands(cells_[i].latitude);
        for (const auto& [band, weight] : {std::pair{b.first, 1.0 - b.second_weight}, std::pair{b.first + 1, b.second_weight}}) {
            const auto k = static_cast<std::size_t>(band);
            if (sea[k] > 0.0) map_.upwelling_returns_[i] += weight * upwelled[k] / sea[k];
        }
    }
    map_.upwelling_return_ = total_sea > 0.0 ? total / total_sea : 0.0;
}

}  // namespace sphorex::climate
