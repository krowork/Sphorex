// Precipitation: the water cycle, from the evaporation to the rain.
#include "sphorex/climate/precipitation.hpp"
#include "detail.hpp"
#include "../parallel.hpp"
#include "../simd.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace sphorex::climate {

namespace {

using detail::kSecondsPerDay;

// The water cycle is stepped by backward Euler (see Precipitation::substep).
// Its sub-steps are at most kStepPerTimescale times the shortest timescale
// of the exchanges within a cell (only for accuracy: they are taken at the
// end of the step) and let the fastest cell carry out at most kMaxCourant
// times its water per step, where kSweeps Jacobi sweeps solve the transport.
// Fewer sweeps look as good on most planets, but blow up where the mixing is
// strong for the size of the cells (a small planet, say).
constexpr double kStepPerTimescale = 3.0;
constexpr double kMaxCourant = 4.0;
constexpr int kSweeps = 4;

/// The vapour above condensation_humidity condenses in this. From 1 to 48
/// hours the rain and the clouds hardly change, so it is not a parameter.
constexpr double kCondensationHours = 6.0;

}  // namespace

/// Relaxation times of the exchanges within a cell, in seconds.
struct Precipitation::Timescales {
    double evaporation = 0.0;
    double condensation = 0.0;
    double dissipation = 0.0;
    double precipitation = 0.0;
};

/// The numbers of a sub-step: single precision takes twice as many cells at
/// once, and its rounding is far below what the sub-steps get wrong.
using Real = float;
using Reals = std::vector<Real>;

/// The water of every cell (mm): vapour, cloud water and soil water, and
/// the scratch of a sub-step. A sub-step reads the neighbours' water, so it
/// does not update vapour and cloud in place: it reads one of each pair and
/// writes the other.
struct Precipitation::Water {
    std::array<Reals, 2> vapor, cloud;
    Reals soil;
    int now = 0;  ///< the pair's current one
    /// The sweeps' iterates.
    std::array<Reals, 2> vapor_sweep, cloud_sweep;
    /// Per cell, the vapour a sub-step ends with as a function of the water
    /// the cell holds (see substep()): that water before any comes in, over
    /// what it takes to reach the lowest saturation (mm), what it takes from
    /// each saturation to the next (mm), the vapour each mm more leaves below
    /// the lowest, and how much that changes at each.
    Reals start;
    std::array<Reals, 2> span;
    Reals keeps;
    std::array<Reals, 3> bend;
    /// And the cloud water: what the cell holds before any comes in, the
    /// most that does not rain (mm), what each mm leaves below that, and how
    /// much it changes there.
    Reals cloud_start, rains_at, cloud_keeps, cloud_bend;
    /// Vapour condensing (mm/s), and cloud dissolving over the sub-step (mm).
    Reals condense, dissolved;
};

/// The mesh as the transport sees it, fixed over the water cycle.
struct Precipitation::Transport {
    // By side of the cells (0 to 3, in the order of their edges), per cell:
    std::array<std::vector<std::uint32_t>, 4> edge;
    std::array<std::vector<std::uint32_t>, 4> other;  ///< the cell across
    std::array<std::vector<double>, 4> length;  ///< of the edge (m), < 0 where the wind along it leaves the cell
    std::array<std::vector<double>, 4> mixing;  ///< mixing coefficient · length / distance (m²/s)
    std::vector<double> inv_area;  ///< per cell (1/m²)
    Reals land;                    ///< land fraction per cell
};

/// The conditions of one snapshot interval, held over its sub-steps.
struct Precipitation::Interval {
    double dt = 0.0;     ///< sub-step (s)
    double share = 0.0;  ///< of the interval, per sub-step
    // Per cell:
    Reals sat_air, sat_sea, sat_land, inv_sat_air, inv_cover_scale, uplift, sinking;
    Reals sea_rate;  ///< evaporation from the open sea, per mm short of sat_sea (per s)
    /// The three saturations in increasing order, and how the rate at which
    /// vapour is lost changes above each: by `turn` (per s), less the rate
    /// the land evaporates at where `land_turn` is 1.
    std::array<Reals, 3> level, turn, land_turn;
    /// The transport, linear in the water: per cell, the share of its own
    /// water it carries out and of each neighbour's (by side) it takes in,
    /// per sub-step.
    Reals vapor_out, cloud_out;
    std::array<Reals, 4> vapor_in, cloud_in;
};

Precipitation::Timescales Precipitation::timescales() const {
    constexpr double kSecondsPerHour = 3600.0;
    return {params_.evaporation_days * kSecondsPerDay, kCondensationHours * kSecondsPerHour,
            params_.cloud_dissipation_hours * kSecondsPerHour, params_.precipitation_hours * kSecondsPerHour};
}

int Precipitation::fit_substeps(const SurfaceMesh& mesh, const EdgeWind& edge_wind) const {
    // Short enough for the exchanges' accuracy and for the sweeps (see
    // kStepPerTimescale and kMaxCourant). What a cell carries out is
    // bounded by all the flow across its edges, either way (the clouds'
    // wind may be the faster).
    const PrecipitationParams& p = params_;
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    const Timescales tau = timescales();
    const double sample_s = year_days_ / samples_ * kSecondsPerDay;
    const double shortest = std::min({tau.evaporation, tau.condensation, tau.dissipation, tau.precipitation});
    std::vector<double> rates(static_cast<std::size_t>(samples_), 0.0);  // the fastest cell's, per snapshot
    detail::in_parallel(static_cast<std::size_t>(samples_) * cells_, [&](const detail::Part& part) {
        const auto [first, last] = part.items(rates.size());
        std::vector<double> out(cells_);
        for (std::size_t k = first; k < last; ++k) {
            std::fill(out.begin(), out.end(), 0.0);
            for (std::size_t e = 0; e < edges.size(); ++e) {
                const SurfaceMesh::Edge& ed = edges[e];
                const std::size_t at = k * edges.size() + e;
                const double u = std::max(std::abs(edge_wind.vapor[at]), std::abs(edge_wind.cloud[at]));
                const double flow = u * ed.length + p.mixing_m2_per_s * ed.spread;
                out[ed.a] += flow;
                out[ed.b] += flow;
            }
            double rate = 0.0;
            for (MeshCellIndex i{0}; i < cells_; ++i) rate = std::max(rate, out[i] / mesh.area(i));
            rates[k] = rate;
        }
    });
    const double rate_max = *std::max_element(rates.begin(), rates.end());
    const double exchange = std::ceil(sample_s / (kStepPerTimescale * shortest));
    const double transport = std::ceil(sample_s * rate_max / kMaxCourant);
    return std::max(1, static_cast<int>(std::max(exchange, transport)));
}

Precipitation::Water Precipitation::initial_water(const ClimateMap& m, const Precipitation* start) const {
    const std::size_t n = cells_;
    Water water;
    for (auto* pair : {&water.vapor, &water.cloud, &water.vapor_sweep, &water.cloud_sweep, &water.span}) {
        for (Reals& v : *pair) v.assign(n, Real{0});
    }
    for (Reals& v : water.bend) v.assign(n, Real{0});
    for (Reals* v : {&water.start, &water.keeps, &water.cloud_start, &water.rains_at, &water.cloud_keeps,
                     &water.cloud_bend, &water.condense, &water.dissolved}) {
        v->assign(n, Real{0});
    }
    if (start) {
        water.vapor[0] = start->end_vapor_;
        water.cloud[0] = start->end_cloud_;
        water.soil = start->end_soil_;
        return water;
    }
    water.soil.assign(n, static_cast<Real>(0.5 * params_.soil_capacity_mm));
    for (MeshCellIndex i{0}; i < n; ++i) {
        water.vapor[0][i] = static_cast<Real>(params_.condensation_humidity * saturation_mm(m.sample(0, i)));
    }
    return water;
}

Precipitation::Transport Precipitation::transport_over(const ClimateMap& m, const SurfaceMesh& mesh) const {
    const std::size_t n = cells_;
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    Transport transport;
    for (std::size_t j = 0; j < 4; ++j) {
        transport.edge[j].resize(n);
        transport.other[j].resize(n);
        transport.length[j].resize(n);
        transport.mixing[j].resize(n);
    }
    transport.inv_area.resize(n);
    transport.land.resize(n);
    for (MeshCellIndex i{0}; i < n; ++i) {
        std::array<std::uint32_t, 4> sides = mesh.cell_edges(i);
        std::sort(sides.begin(), sides.end());
        for (std::size_t j = 0; j < 4; ++j) {
            const SurfaceMesh::Edge& ed = edges[sides[j]];
            const bool is_a = ed.a == i;  // the wind along an edge runs from a to b
            transport.edge[j][i] = sides[j];
            transport.other[j][i] = is_a ? ed.b : ed.a;
            transport.length[j][i] = is_a ? -ed.length : ed.length;
            transport.mixing[j][i] = params_.mixing_m2_per_s * ed.spread;
        }
        transport.inv_area[i] = 1.0 / mesh.area(i);
        transport.land[i] = static_cast<Real>(m.land_fraction(i));
    }
    return transport;
}

Precipitation::Interval Precipitation::make_interval(int substeps) const {
    const std::size_t n = cells_;
    Interval now;
    for (Reals* v : {&now.sat_air, &now.sat_sea, &now.sat_land, &now.inv_sat_air, &now.inv_cover_scale, &now.uplift,
                     &now.sinking, &now.sea_rate, &now.vapor_out, &now.cloud_out}) {
        v->assign(n, Real{0});
    }
    for (auto* three : {&now.level, &now.turn, &now.land_turn}) {
        for (Reals& v : *three) v.assign(n, Real{0});
    }
    for (auto* sides : {&now.vapor_in, &now.cloud_in}) {
        for (Reals& v : *sides) v.assign(n, Real{0});
    }
    now.dt = year_days_ / samples_ * kSecondsPerDay / substeps;
    now.share = 1.0 / substeps;
    return now;
}

void Precipitation::set_conditions(const ClimateMap& m, int k, Interval& now, const detail::Part& part) const {
    const PrecipitationParams& p = params_;
    const Timescales tau = timescales();
    // One over the scale height of the saturated vapour (1/m): what it loses
    // per kelvin, times the cooling with height.
    const double per_scale_height = p.vapor_per_k * m.params().lapse_rate_k_per_km / 1000.0;
    // Within what single precision can hold, whatever vapor_per_k is.
    const auto saturated = [&](double t) { return std::clamp(saturation_mm(t), 1e-20, 1e20); };
    for (MeshCellIndex i{part.first()}; i < part.last(); ++i) {
        const double f = m.land_fraction(i);
        const double t_land = m.land_surface_sample(k, i);
        const double t_sea = m.sea().sample(k, i);
        const double t_air = f * t_land + (1.0 - f) * t_sea;
        const double saturation = saturated(t_air);
        const double sat_air = p.condensation_humidity * saturation;
        const double sat_sea = saturated(t_sea);
        const double sat_land = saturated(t_land);
        const double open_sea = (1.0 - f) * (1.0 - m.sea_ice_cover(m.sea_ice().sample(k, i)));
        const double ascent = ascent_.sample(k, i);
        now.sat_air[i] = static_cast<Real>(sat_air);
        now.sat_sea[i] = static_cast<Real>(sat_sea);
        now.sat_land[i] = static_cast<Real>(sat_land);
        now.inv_sat_air[i] = static_cast<Real>(1.0 / sat_air);
        now.inv_cover_scale[i] = static_cast<Real>(std::min(1.0 / cover_scale(saturation), 1e30));
        now.uplift[i] = static_cast<Real>((std::max(0.0, ascent) + storm_ascent_.sample(k, i)) * per_scale_height);
        now.sinking[i] = static_cast<Real>(std::max(0.0, -ascent) * per_scale_height);
        now.sea_rate[i] = static_cast<Real>(open_sea / tau.evaporation);
        // Over the sea's saturation and over the land's they stop
        // evaporating; over the air's the vapour condenses.
        struct Turn {
            Real level, turn, land_turn;
        };
        std::array<Turn, 3> turns{{{now.sat_sea[i], -now.sea_rate[i], Real{0}},
                                   {now.sat_land[i], Real{0}, Real{1}},
                                   {now.sat_air[i], static_cast<Real>(1.0 / tau.condensation), Real{0}}}};
        const auto sort_two = [&](std::size_t a, std::size_t b) {
            if (turns[b].level < turns[a].level) std::swap(turns[a], turns[b]);
        };
        sort_two(0, 1);
        sort_two(1, 2);
        sort_two(0, 1);
        for (std::size_t j = 0; j < 3; ++j) {
            now.level[j][i] = turns[j].level;
            now.turn[j][i] = turns[j].turn;
            now.land_turn[j][i] = turns[j].land_turn;
        }
    }
}

void Precipitation::set_transport(const EdgeWind& edge_wind, const Transport& transport, int k, Interval& now,
                                  const detail::Part& part) const {
    // The transport of the interval, linear in the water: across each side
    // (u⁺ + mixing)·W_other comes in and (u⁻ + mixing)·W goes out.
    const std::size_t edges = edge_wind.vapor.size() / static_cast<std::size_t>(samples_);
    const float* wind = &edge_wind.vapor[static_cast<std::size_t>(k) * edges];
    const float* cloud_wind = &edge_wind.cloud[static_cast<std::size_t>(k) * edges];
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const double per_cell = now.dt * transport.inv_area[i];
        double vapor_out = 0.0;
        double cloud_out = 0.0;
        for (std::size_t j = 0; j < 4; ++j) {
            const std::uint32_t e = transport.edge[j][i];
            const double mixing = transport.mixing[j][i];
            const double u = wind[e] * transport.length[j][i];  // > 0 into the cell
            const double uc = cloud_wind[e] * transport.length[j][i];
            vapor_out += std::max(0.0, -u) + mixing;
            cloud_out += std::max(0.0, -uc) + mixing;
            now.vapor_in[j][i] = static_cast<Real>((std::max(0.0, u) + mixing) * per_cell);
            now.cloud_in[j][i] = static_cast<Real>((std::max(0.0, uc) + mixing) * per_cell);
        }
        now.vapor_out[i] = static_cast<Real>(vapor_out * per_cell);
        now.cloud_out[i] = static_cast<Real>(cloud_out * per_cell);
    }
}

void Precipitation::record_state(int k, const Water& water, int current, const Interval& now,
                                 const detail::Part& part) {
    const Reals& vapor = water.vapor[static_cast<std::size_t>(current)];
    const double humidity = params_.condensation_humidity;  // of air at sat_air
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        vapor_.sample(k, i) = vapor[i];
        humidity_.sample(k, i) = humidity * vapor[i] * now.inv_sat_air[i];
        soil_.sample(k, i) = water.soil[i] / params_.soil_capacity_mm;
    }
}

void Precipitation::record_cover(int k, const Interval& now, const detail::Part& part) {
    // Of the interval's mean cloud water: it changes so little within one
    // that the mean of every sub-step's cover is the same to some 0.0005.
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        cover_.sample(k, i) = 1.0 - std::exp(-std::max(0.0, cloud_.sample(k, i)) * now.inv_cover_scale[i]);
    }
}

void Precipitation::water_cycle(const ClimateMap& m, const SurfaceMesh& mesh, const EdgeWind& edge_wind,
                                int substeps, const Precipitation* warm_start) {
    // Spin-up, then one recorded year. Vapour and cloud water are carried
    // across the edges (upwind) and mixed; in each cell vapour evaporates
    // in, condenses into cloud, and cloud evaporates back or rains out.
    const std::size_t n = cells_;
    const int steps = samples_;
    const bool warm = warm_start && warm_start->cells_ == n && !warm_start->end_vapor_.empty();
    // A warm start is the end of a similar year: record the next one directly.
    const int years = warm ? 1 : params_.spinup_years + 1;
    Water water = initial_water(m, warm ? warm_start : nullptr);
    const Transport transport = transport_over(m, mesh);
    Interval now = make_interval(substeps);
    for (YearlyField<double>* f : {&vapor_, &humidity_, &soil_}) *f = {steps, n, year_days_, SampleKind::State};
    for (YearlyField<double>* f : {&cloud_, &cover_, &precip_, &evap_}) *f = {steps, n, year_days_, SampleKind::Mean};
    // Every thread steps its own cells; they meet within every
    // sub-step, whenever the neighbours' water is read. Each keeps its own
    // count of which water is current (the same in all).
    detail::in_parallel(n, [&](const detail::Part& part) {
        int current = water.now;
        for (int year = 0; year < years; ++year) {
            const bool recording = year == years - 1;
            for (int k = 0; k < steps; ++k) {
                set_conditions(m, k, now, part);
                if (recording) record_state(k, water, current, now, part);
                set_transport(edge_wind, transport, k, now, part);
                for (int s = 0; s < substeps; ++s) {
                    substep(transport, now, k, recording, water, current, part);
                    current = 1 - current;
                }
                if (recording) record_cover(k, now, part);
            }
        }
        if (part.first() == 0) water.now = current;  // the same in every thread
    });
    const auto current = static_cast<std::size_t>(water.now);
    end_vapor_ = water.vapor[current];
    end_cloud_ = water.cloud[current];
    end_soil_ = water.soil;
}

SPHOREX_WIDE void Precipitation::substep(const Transport& transport, const Interval& now, int k, bool recording,
                                         Water& water, int current, const detail::Part& part) {
    // Backward Euler: each cell ends the step with the water that balances
    // what it held against the transport and the exchanges within it, all
    // taken at the end of the step. The transport is linear in the water,
    // and each exchange is linear within its regime (evaporating or not,
    // condensing or not, raining or not), which is the end state's: so the
    // step stays stable and the regimes do not flip back and forth however
    // long it is. First some of the cloud dissolves, in the air of the start
    // of the step: never more than there is, and the vapour gets just what
    // the cloud loses, or the one would be left with less than nothing and
    // water would be made up. Then the vapour is solved, and then the cloud
    // with the vapour's condensation; each by Jacobi sweeps over the cells.
    // Then the fluxes at that state are applied: what one cell gives another
    // takes, however far the sweeps converged.
    const PrecipitationParams& p = params_;
    const Timescales tau = timescales();
    constexpr Real kZero{0};
    constexpr Real kOne{1};
    const auto per_e = static_cast<Real>(1.0 / tau.evaporation);
    const auto per_c = static_cast<Real>(1.0 / tau.condensation);
    const auto per_d = static_cast<Real>(1.0 / tau.dissipation);
    const auto per_p = static_cast<Real>(1.0 / tau.precipitation);
    const auto per_capacity = static_cast<Real>(1.0 / p.soil_capacity_mm);
    const auto rain_above = static_cast<Real>(p.autoconversion_mm);
    const auto capacity = static_cast<Real>(p.soil_capacity_mm);
    const auto dt = static_cast<Real>(now.dt);
    const std::size_t first = part.first();
    const std::size_t last = part.last();
    const auto from = static_cast<std::size_t>(current);

    // The loops below take several cells at once: plain arrays, and choices
    // without branches.
    const Real* w0 = water.vapor[from].data();
    const Real* c0 = water.cloud[from].data();
    Real* soil = water.soil.data();
    const Real* land = transport.land.data();
    const std::uint32_t* other0 = transport.other[0].data();
    const std::uint32_t* other1 = transport.other[1].data();
    const std::uint32_t* other2 = transport.other[2].data();
    const std::uint32_t* other3 = transport.other[3].data();
    const Real* sat_sea = now.sat_sea.data();
    const Real* sat_land = now.sat_land.data();
    const Real* sat_air = now.sat_air.data();
    const Real* inv_sat_air = now.inv_sat_air.data();
    const Real* uplift = now.uplift.data();
    const Real* sinking = now.sinking.data();
    const Real* sea_rate = now.sea_rate.data();
    const Real* vapor_out = now.vapor_out.data();
    const Real* cloud_out = now.cloud_out.data();

    // The vapour w of a cell that ends with `held` (its start, the cloud
    // that dissolves and what comes in, mm): w·(1 + dt·L(w)) − dt·G(w) =
    // held, with G and L the regime's gain and loss. The left side grows
    // with w along straight lines that meet at the three saturations, so w
    // grows with `held` along straight lines too. Only `held` changes from
    // one sweep to the next: the lines are worked out once.
    const Real* level0 = now.level[0].data();
    const Real* level1 = now.level[1].data();
    const Real* level2 = now.level[2].data();
    const Real* turn0 = now.turn[0].data();
    const Real* turn1 = now.turn[1].data();
    const Real* turn2 = now.turn[2].data();
    const Real* land_turn0 = now.land_turn[0].data();
    const Real* land_turn1 = now.land_turn[1].data();
    const Real* land_turn2 = now.land_turn[2].data();
    Real* dissolved = water.dissolved.data();
    Real* start = water.start.data();
    Real* span1 = water.span[0].data();
    Real* span2 = water.span[1].data();
    Real* keeps = water.keeps.data();
    Real* bend0 = water.bend[0].data();
    Real* bend1 = water.bend[1].data();
    Real* bend2 = water.bend[2].data();
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        // The cloud dissolves the faster the farther from saturated the air
        // is, and where it sinks. Backward Euler too, so it never runs out.
        const Real dissolving = dt * (std::max(kZero, kOne - w0[i] * inv_sat_air[i]) * per_d + sinking[i]);
        dissolved[i] = c0[i] * dissolving / (kOne + dissolving);
        const Real land_rate = land[i] * soil[i] * per_capacity * per_e;
        // 1 + dt·L below, between and above the saturations.
        const Real slope0 = kOne + vapor_out[i] + dt * (uplift[i] + sea_rate[i] + land_rate);
        const Real slope1 = slope0 + dt * (turn0[i] - land_turn0[i] * land_rate);
        const Real slope2 = slope1 + dt * (turn1[i] - land_turn1[i] * land_rate);
        const Real slope3 = slope2 + dt * (turn2[i] - land_turn2[i] * land_rate);
        const Real lowest = level0[i] * slope0 - dt * (sea_rate[i] * sat_sea[i] + land_rate * sat_land[i]);
        start[i] = w0[i] + dissolved[i] - lowest;
        span1[i] = (level1[i] - level0[i]) * slope1;
        span2[i] = (level2[i] - level1[i]) * slope2;
        const Real keeps1 = kOne / slope1;
        const Real keeps2 = kOne / slope2;
        keeps[i] = kOne / slope0;
        bend0[i] = keeps1 - keeps[i];
        bend1[i] = keeps2 - keeps1;
        bend2[i] = kOne / slope3 - keeps2;
    }
    const Real* in0 = now.vapor_in[0].data();
    const Real* in1 = now.vapor_in[1].data();
    const Real* in2 = now.vapor_in[2].data();
    const Real* in3 = now.vapor_in[3].data();
    const Real* w = w0;  // the iterate: the start, then each sweep's
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        Real* next = water.vapor_sweep[static_cast<std::size_t>(sweep % 2)].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const Real over0 = start[i] + (in0[i] * w[other0[i]] + in1[i] * w[other1[i]] + in2[i] * w[other2[i]] +
                                           in3[i] * w[other3[i]]);
            const Real over1 = over0 - span1[i];
            const Real over2 = over1 - span2[i];
            next[i] = level0[i] + over0 * keeps[i] + std::max(over0, kZero) * bend0[i] +
                      std::max(over1, kZero) * bend1[i] + std::max(over2, kZero) * bend2[i];
        }
        part.sync();
        w = next;
    }

    // The cloud's balance with that vapour: condensation in, and what it
    // carries out. It rains above autoconversion_mm, if it ends there. Two
    // straight lines.
    Real* condense = water.condense.data();
    Real* cloud_start = water.cloud_start.data();
    Real* rains_at = water.rains_at.data();
    Real* cloud_keeps = water.cloud_keeps.data();
    Real* cloud_bend = water.cloud_bend.data();
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        condense[i] = std::max(kZero, w[i] - sat_air[i]) * per_c + w[i] * uplift[i];
        const Real slope = kOne + cloud_out[i];
        cloud_start[i] = c0[i] - dissolved[i] + dt * condense[i];
        rains_at[i] = rain_above * slope;
        cloud_keeps[i] = kOne / slope;
        cloud_bend[i] = kOne / (slope + dt * per_p) - cloud_keeps[i];
    }
    const Real* cloud_in0 = now.cloud_in[0].data();
    const Real* cloud_in1 = now.cloud_in[1].data();
    const Real* cloud_in2 = now.cloud_in[2].data();
    const Real* cloud_in3 = now.cloud_in[3].data();
    const Real* c = c0;
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        Real* next = water.cloud_sweep[static_cast<std::size_t>(sweep % 2)].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const Real held = cloud_start[i] + (cloud_in0[i] * c[other0[i]] + cloud_in1[i] * c[other1[i]] +
                                                cloud_in2[i] * c[other2[i]] + cloud_in3[i] * c[other3[i]]);
            next[i] = held * cloud_keeps[i] + std::max(held - rains_at[i], kZero) * cloud_bend[i];
        }
        part.sync();
        c = next;
    }

    // The fluxes at that state, applied.
    Real* vapor_next = water.vapor[1 - from].data();
    Real* cloud_next = water.cloud[1 - from].data();
    Real* rain = cloud_keeps;  // done with: they hold the fluxes
    Real* evap = cloud_bend;
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        const Real vapor_in =
            in0[i] * w[other0[i]] + in1[i] * w[other1[i]] + in2[i] * w[other2[i]] + in3[i] * w[other3[i]];
        const Real cloud_in = cloud_in0[i] * c[other0[i]] + cloud_in1[i] * c[other1[i]] +
                              cloud_in2[i] * c[other2[i]] + cloud_in3[i] * c[other3[i]];
        const Real e_sea = sea_rate[i] * std::max(kZero, sat_sea[i] - w[i]);
        const Real e_land_per_land = soil[i] * per_capacity * std::max(kZero, sat_land[i] - w[i]) * per_e;
        const Real to_cloud = dt * condense[i] - dissolved[i];  // mm
        evap[i] = e_sea + land[i] * e_land_per_land;
        rain[i] = std::max(kZero, c[i] - rain_above) * per_p;
        vapor_next[i] = std::max(kZero, w0[i] + (vapor_in - vapor_out[i] * w[i]) + dt * evap[i] - to_cloud);
        cloud_next[i] = std::max(kZero, c0[i] + (cloud_in - cloud_out[i] * c[i]) + to_cloud - dt * rain[i]);
        const Real soil_next = std::min(std::max(soil[i] + dt * (rain[i] - e_land_per_land), kZero), capacity);
        soil[i] = land[i] > kZero ? soil_next : soil[i];
    }
    if (recording) {
        double* precip_sum = &precip_.sample(k, 0);
        double* evap_sum = &evap_.sample(k, 0);
        double* cloud_sum = &cloud_.sample(k, 0);
        const double step = now.dt;
        const double share = now.share;
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            precip_sum[i] += double{rain[i]} * step;
            evap_sum[i] += double{evap[i]} * step;
            cloud_sum[i] += share * double{cloud_next[i]};
        }
    }
    part.sync();  // the next sub-step's sweeps overwrite the iterates read here
}

}  // namespace sphorex::climate
