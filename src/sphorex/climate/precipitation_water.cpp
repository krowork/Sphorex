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
#include <limits>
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

}  // namespace

/// Relaxation times of the exchanges within a cell, in seconds.
struct Precipitation::Timescales {
    double evaporation = 0.0;
    double condensation = 0.0;
    double dissipation = 0.0;
    double precipitation = 0.0;
};

/// The water of every cell (mm): vapour, cloud water and soil water, and
/// the scratch of a sub-step. A sub-step reads the neighbours' water, so it
/// does not update vapour and cloud in place: it reads one of each pair and
/// writes the other.
struct Precipitation::Water {
    std::array<std::vector<double>, 2> vapor, cloud;
    std::vector<double> soil;
    int now = 0;  ///< the pair's current one
    /// The sweeps' iterates.
    std::array<std::vector<double>, 2> vapor_sweep, cloud_sweep;
    /// Per cell, the parts of the balance that hold in every regime (per s,
    /// and mm per s).
    std::vector<double> vapor_gain, vapor_loss, land_rate, land_gain, cloud_gain, cloud_loss;
    /// Per cell, the two sides of the vapour's balance w·(1 + dt·L) = held +
    /// dt·G where w is the saturation over the sea, over the land and in the
    /// air: the left side and dt·G (mm).
    std::array<std::vector<double>, 3> left_at, gain_at;
};

/// The mesh as the transport sees it, fixed over the water cycle.
struct Precipitation::Transport {
    // By side of the cells (0 to 2, in the order of their edges), per cell:
    std::array<std::vector<std::uint32_t>, 3> edge;
    std::array<std::vector<std::uint32_t>, 3> other;  ///< the cell across
    std::array<std::vector<double>, 3> length;  ///< of the edge (m), < 0 where the wind along it leaves the cell
    std::array<std::vector<double>, 3> mixing;  ///< mixing coefficient · length / distance (m²/s)
    std::vector<double> inv_area;  ///< per cell (1/m²)
    std::vector<double> land;      ///< land fraction per cell
};

/// The conditions of one snapshot interval, held over its sub-steps.
struct Precipitation::Interval {
    double dt = 0.0;     ///< sub-step (s)
    double share = 0.0;  ///< of the interval, per sub-step
    std::vector<double> t_air, sat_air, sat_sea, sat_land, open_sea, uplift, sinking;
    std::vector<double> sea_gain, sea_loss, air_gain, inv_sat_air, inv_cover_scale;  ///< per cell
    /// By side of the cells, per cell: wind · length, > 0 into the cell.
    std::array<std::vector<double>, 3> vapor_carry, cloud_carry;
    /// The transport, linear in the water: per cell, the share of its own
    /// water it carries out and of each neighbour's (by side) it takes in,
    /// per second.
    std::vector<double> vapor_out, cloud_out;
    std::array<std::vector<double>, 3> vapor_in, cloud_in;
};

Precipitation::Timescales Precipitation::timescales() const {
    constexpr double kSecondsPerHour = 3600.0;
    return {params_.evaporation_days * kSecondsPerDay, params_.condensation_hours * kSecondsPerHour,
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
    double rate_max = 0.0;
    std::vector<double> out(cells_);
    for (int k = 0; k < samples_; ++k) {
        std::fill(out.begin(), out.end(), 0.0);
        for (std::size_t e = 0; e < edges.size(); ++e) {
            const SurfaceMesh::Edge& ed = edges[e];
            const std::size_t at = static_cast<std::size_t>(k) * edges.size() + e;
            const double u = std::max(std::abs(edge_wind.vapor[at]), std::abs(edge_wind.cloud[at]));
            const double flow = u * ed.length + p.mixing_m2_per_s * ed.length / ed.distance;
            out[ed.a] += flow;
            out[ed.b] += flow;
        }
        for (std::size_t i = 0; i < cells_; ++i) {
            rate_max = std::max(rate_max, out[i] / mesh.area(i));
        }
    }
    const double exchange = std::ceil(sample_s / (kStepPerTimescale * shortest));
    const double transport = std::ceil(sample_s * rate_max / kMaxCourant);
    return std::max(1, static_cast<int>(std::max(exchange, transport)));
}

Precipitation::Water Precipitation::initial_water(const ClimateMap& m, const Precipitation* start) const {
    const std::size_t n = cells_;
    Water water;
    for (auto* pair : {&water.vapor, &water.cloud, &water.vapor_sweep, &water.cloud_sweep}) {
        for (std::vector<double>& v : *pair) v.assign(n, 0.0);
    }
    for (std::vector<double>* v :
         {&water.vapor_gain, &water.vapor_loss, &water.land_rate, &water.land_gain, &water.cloud_gain,
          &water.cloud_loss}) {
        v->assign(n, 0.0);
    }
    for (auto* three : {&water.left_at, &water.gain_at}) {
        for (std::vector<double>& v : *three) v.assign(n, 0.0);
    }
    if (start) {
        water.vapor[0] = start->end_vapor_;
        water.cloud[0] = start->end_cloud_;
        water.soil = start->end_soil_;
        return water;
    }
    water.soil.assign(n, 0.5 * params_.soil_capacity_mm);
    for (std::size_t i = 0; i < n; ++i) {
        water.vapor[0][i] = params_.condensation_humidity * saturation_mm(m.sample(0, i));
    }
    return water;
}

Precipitation::Transport Precipitation::transport_over(const ClimateMap& m, const SurfaceMesh& mesh) const {
    const std::size_t n = cells_;
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    Transport transport;
    for (std::size_t j = 0; j < 3; ++j) {
        transport.edge[j].resize(n);
        transport.other[j].resize(n);
        transport.length[j].resize(n);
        transport.mixing[j].resize(n);
    }
    transport.inv_area.resize(n);
    transport.land.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        std::array<std::uint32_t, 3> sides = mesh.cell_edges(i);
        std::sort(sides.begin(), sides.end());
        for (std::size_t j = 0; j < 3; ++j) {
            const SurfaceMesh::Edge& ed = edges[sides[j]];
            const bool is_a = ed.a == i;  // the wind along an edge runs from a to b
            transport.edge[j][i] = sides[j];
            transport.other[j][i] = is_a ? ed.b : ed.a;
            transport.length[j][i] = is_a ? -ed.length : ed.length;
            transport.mixing[j][i] = params_.mixing_m2_per_s * ed.length / ed.distance;
        }
        transport.inv_area[i] = 1.0 / mesh.area(i);
        transport.land[i] = m.land_fraction(i);
    }
    return transport;
}

Precipitation::Interval Precipitation::make_interval(int substeps) const {
    const std::size_t n = cells_;
    Interval now;
    for (std::vector<double>* v : {&now.t_air, &now.sat_air, &now.sat_sea, &now.sat_land, &now.open_sea, &now.uplift,
                                   &now.sinking, &now.sea_gain, &now.sea_loss, &now.air_gain, &now.inv_sat_air,
                                   &now.inv_cover_scale}) {
        v->assign(n, 0.0);
    }
    now.vapor_out.assign(n, 0.0);
    now.cloud_out.assign(n, 0.0);
    for (auto* sides : {&now.vapor_carry, &now.cloud_carry, &now.vapor_in, &now.cloud_in}) {
        for (std::vector<double>& v : *sides) v.assign(n, 0.0);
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
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const double f = m.land_fraction(i);
        const double t_land = m.land_surface_sample(k, i);
        const double t_sea = m.sea_sample(k, i);
        now.t_air[i] = f * t_land + (1.0 - f) * t_sea;
        now.sat_air[i] = p.condensation_humidity * saturation_mm(now.t_air[i]);
        now.sat_sea[i] = saturation_mm(t_sea);
        now.sat_land[i] = saturation_mm(t_land);
        now.open_sea[i] = (1.0 - f) * (1.0 - m.sea_ice_cover(m.sea_ice_sample(k, i)));
        now.uplift[i] = std::max(0.0, ascent_[index(k, i)]) * per_scale_height;
        now.sinking[i] = std::max(0.0, -ascent_[index(k, i)]) * per_scale_height;
        now.sea_gain[i] = now.open_sea[i] * now.sat_sea[i] / tau.evaporation;
        now.sea_loss[i] = now.open_sea[i] / tau.evaporation;
        now.air_gain[i] = now.sat_air[i] / tau.condensation;
        now.inv_sat_air[i] = now.sat_air[i] > 0.0 ? 1.0 / now.sat_air[i] : 0.0;
        now.inv_cover_scale[i] = 1.0 / cover_scale(now.t_air[i]);
    }
}

void Precipitation::set_transport(const EdgeWind& edge_wind, const Transport& transport, int k, Interval& now,
                                  const detail::Part& part) const {
    // The transport of the interval, linear in the water: across each side
    // (u⁺ + mixing)·W_other comes in and (u⁻ + mixing)·W goes out.
    const std::size_t edges = edge_wind.vapor.size() / static_cast<std::size_t>(samples_);
    const double* wind = &edge_wind.vapor[static_cast<std::size_t>(k) * edges];
    const double* cloud_wind = &edge_wind.cloud[static_cast<std::size_t>(k) * edges];
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        double vapor_out = 0.0;
        double cloud_out = 0.0;
        for (std::size_t j = 0; j < 3; ++j) {
            const std::uint32_t e = transport.edge[j][i];
            const double mixing = transport.mixing[j][i];
            const double u = wind[e] * transport.length[j][i];
            const double uc = cloud_wind[e] * transport.length[j][i];
            now.vapor_carry[j][i] = u;
            now.cloud_carry[j][i] = uc;
            vapor_out += std::max(0.0, -u) + mixing;
            cloud_out += std::max(0.0, -uc) + mixing;
            now.vapor_in[j][i] = (std::max(0.0, u) + mixing) * transport.inv_area[i];
            now.cloud_in[j][i] = (std::max(0.0, uc) + mixing) * transport.inv_area[i];
        }
        now.vapor_out[i] = vapor_out * transport.inv_area[i];
        now.cloud_out[i] = cloud_out * transport.inv_area[i];
    }
}

void Precipitation::record_state(int k, const Water& water, int current, const Interval& now,
                                 const detail::Part& part) {
    const std::vector<double>& vapor = water.vapor[static_cast<std::size_t>(current)];
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        vapor_[index(k, i)] = vapor[i];
        humidity_[index(k, i)] = vapor[i] / saturation_mm(now.t_air[i]);
        soil_[index(k, i)] = water.soil[i] / params_.soil_capacity_mm;
    }
}

void Precipitation::record_cover(int k, const Interval& now, const detail::Part& part) {
    // Of the interval's mean cloud water: it changes so little within one
    // that the mean of every sub-step's cover is the same to some 0.0005.
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        const std::size_t at = index(k, i);
        cover_[at] = 1.0 - std::exp(-std::max(0.0, cloud_[at]) * now.inv_cover_scale[i]);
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
    const std::size_t total = static_cast<std::size_t>(steps) * n;
    vapor_.assign(total, 0.0);
    humidity_.assign(total, 0.0);
    cloud_.assign(total, 0.0);
    cover_.assign(total, 0.0);
    precip_.assign(total, 0.0);
    evap_.assign(total, 0.0);
    soil_.assign(total, 0.0);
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
    // long it is. The vapour is solved first, with the cloud that dissolves
    // into it at the start of the step, then the cloud with the vapour's
    // condensation; each by Jacobi sweeps over the cells. Then the fluxes at
    // that state are applied: water is conserved exactly, however far the
    // sweeps converged.
    const PrecipitationParams& p = params_;
    const Timescales tau = timescales();
    // Rates as reciprocals: a product is several times cheaper than a
    // division in these loops.
    const double per_e = 1.0 / tau.evaporation;
    const double per_c = 1.0 / tau.condensation;
    const double per_d = 1.0 / tau.dissipation;
    const double per_p = 1.0 / tau.precipitation;
    const double per_capacity = 1.0 / p.soil_capacity_mm;
    const double rain_gain = p.autoconversion_mm * per_p;
    const double rain_above = p.autoconversion_mm;
    const double capacity = p.soil_capacity_mm;
    const double dt = now.dt;
    const std::size_t first = part.first();
    const std::size_t last = part.last();
    const auto from = static_cast<std::size_t>(current);

    // The loops below take several cells at once: plain arrays, and choices
    // without branches.
    const double* w0 = water.vapor[from].data();
    const double* c0 = water.cloud[from].data();
    double* soil = water.soil.data();
    const double* land = transport.land.data();
    const double* inv_area = transport.inv_area.data();
    const std::uint32_t* other0 = transport.other[0].data();
    const std::uint32_t* other1 = transport.other[1].data();
    const std::uint32_t* other2 = transport.other[2].data();
    const double* open_sea = now.open_sea.data();
    const double* sat_sea = now.sat_sea.data();
    const double* sat_land = now.sat_land.data();
    const double* sat_air = now.sat_air.data();
    const double* inv_sat_air = now.inv_sat_air.data();
    const double* uplift = now.uplift.data();
    const double* sinking = now.sinking.data();
    const double* sea_gain = now.sea_gain.data();
    const double* sea_loss = now.sea_loss.data();
    const double* air_gain = now.air_gain.data();
    const double* vapor_out = now.vapor_out.data();
    const double* cloud_out = now.cloud_out.data();
    double* vapor_gain = water.vapor_gain.data();
    double* vapor_loss = water.vapor_loss.data();
    double* land_rate = water.land_rate.data();
    double* land_gain = water.land_gain.data();
    double* cloud_gain = water.cloud_gain.data();
    double* cloud_loss = water.cloud_loss.data();
    // How far from saturated the air is, 0 to 1.
    auto dryness = [&](double w, std::size_t i) {
        return sat_air[i] > 0.0 ? std::max(0.0, 1.0 - w * inv_sat_air[i]) : 1.0;
    };

    // The vapour's balance in every regime: the cloud dissolving into it,
    // the air it lifts and what it carries out.
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        vapor_gain[i] = c0[i] * (dryness(w0[i], i) * per_d + sinking[i]);
        vapor_loss[i] = uplift[i] + vapor_out[i];
        land_rate[i] = land[i] * soil[i] * per_capacity * per_e;
        land_gain[i] = land_rate[i] * sat_land[i];
    }
    // The vapour w of a cell that ends with `held` (its start, gains and
    // what comes in, mm): w·(1 + dt·L(w)) = held + dt·G(w), with G and L
    // the regime's gain and loss. The left minus the right side grows with
    // w, so its sign at each saturation tells on which side of it w is: that
    // gives the regime, where both sides are linear. Only `held` changes
    // from one sweep to the next.
    const std::array<const double*, 3> saturations{sat_sea, sat_land, sat_air};
    for (std::size_t s = 0; s < 3; ++s) {
        const double* level = saturations[s];
        double* left_at = water.left_at[s].data();
        double* gain_at = water.gain_at[s].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const double at = level[i];
            const double gain = (at < sat_sea[i] ? sea_gain[i] : 0.0) + (at < sat_land[i] ? land_gain[i] : 0.0) +
                                (at > sat_air[i] ? air_gain[i] : 0.0);
            const double loss = vapor_loss[i] + (at < sat_sea[i] ? sea_loss[i] : 0.0) +
                                (at < sat_land[i] ? land_rate[i] : 0.0) + (at > sat_air[i] ? per_c : 0.0);
            left_at[i] = at * (1.0 + dt * loss);
            gain_at[i] = dt * gain;
        }
    }
    const double* left_sea = water.left_at[0].data();
    const double* left_land = water.left_at[1].data();
    const double* left_air = water.left_at[2].data();
    const double* gain_sea = water.gain_at[0].data();
    const double* gain_land = water.gain_at[1].data();
    const double* gain_air = water.gain_at[2].data();
    const double* in0 = now.vapor_in[0].data();
    const double* in1 = now.vapor_in[1].data();
    const double* in2 = now.vapor_in[2].data();
    constexpr double kNone = std::numeric_limits<double>::infinity();
    const double* w = w0;  // the iterate: the start, then each sweep's
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        double* next = water.vapor_sweep[static_cast<std::size_t>(sweep % 2)].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const double carried = in0[i] * w[other0[i]] + in1[i] * w[other1[i]] + in2[i] * w[other2[i]];
            const double held = w0[i] + dt * (vapor_gain[i] + carried);
            const bool under_sea = left_sea[i] - held - gain_sea[i] > 0.0;
            const bool under_land = left_land[i] - held - gain_land[i] > 0.0;
            const bool under_air = left_air[i] - held - gain_air[i] > 0.0;
            const double gain =
                (under_sea ? sea_gain[i] : 0.0) + (under_land ? land_gain[i] : 0.0) + (under_air ? 0.0 : air_gain[i]);
            const double loss = vapor_loss[i] + (under_sea ? sea_loss[i] : 0.0) + (under_land ? land_rate[i] : 0.0) +
                                (under_air ? 0.0 : per_c);
            // Between the saturations around it.
            const double low = std::max(std::max(under_sea ? 0.0 : sat_sea[i], under_land ? 0.0 : sat_land[i]),
                                        under_air ? 0.0 : sat_air[i]);
            const double high = std::min(std::min(under_sea ? sat_sea[i] : kNone, under_land ? sat_land[i] : kNone),
                                         under_air ? sat_air[i] : kNone);
            next[i] = std::min(std::max(low, (held + dt * gain) / (1.0 + dt * loss)), high);
        }
        part.sync();
        w = next;
    }

    // The cloud's balance with that vapour: condensation in; dissolving and
    // what it carries out. It rains above autoconversion_mm, if it ends there.
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        cloud_gain[i] = std::max(0.0, w[i] - sat_air[i]) * per_c + w[i] * uplift[i];
        cloud_loss[i] = dryness(w[i], i) * per_d + sinking[i] + cloud_out[i];
    }
    in0 = now.cloud_in[0].data();
    in1 = now.cloud_in[1].data();
    in2 = now.cloud_in[2].data();
    const double* c = c0;
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        double* next = water.cloud_sweep[static_cast<std::size_t>(sweep % 2)].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const double carried = in0[i] * c[other0[i]] + in1[i] * c[other1[i]] + in2[i] * c[other2[i]];
            const double held = c0[i] + dt * (cloud_gain[i] + carried);
            const double loss = 1.0 + dt * cloud_loss[i];
            const double dry = held / loss;
            const double raining = (held + dt * rain_gain) / (loss + dt * per_p);
            next[i] = dry <= rain_above ? dry : raining;
        }
        part.sync();
        c = next;
    }

    // The fluxes at that state, applied. First what is carried in across the
    // sides (upwind carriage plus mixing): the same seen from either cell.
    // The sweeps' gains are done with: they hold the sums.
    double* vapor_in = vapor_gain;
    double* cloud_in = cloud_gain;
    std::fill(vapor_in + first, vapor_in + last, 0.0);
    std::fill(cloud_in + first, cloud_in + last, 0.0);
    for (std::size_t j = 0; j < 3; ++j) {
        const std::uint32_t* other = transport.other[j].data();
        const double* mixing = transport.mixing[j].data();
        const double* u = now.vapor_carry[j].data();
        const double* uc = now.cloud_carry[j].data();
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            const double wo = w[other[i]];
            const double co = c[other[i]];
            vapor_in[i] += u[i] * (u[i] > 0.0 ? wo : w[i]) + mixing[i] * (wo - w[i]);
            cloud_in[i] += uc[i] * (uc[i] > 0.0 ? co : c[i]) + mixing[i] * (co - c[i]);
        }
    }
    double* vapor_next = water.vapor[1 - from].data();
    double* cloud_next = water.cloud[1 - from].data();
    double* rain = cloud_loss;  // done with, too
    double* evap = vapor_loss;
    SPHOREX_EACH_APART
    for (std::size_t i = first; i < last; ++i) {
        const double wet = soil[i] * per_capacity;
        const double e_sea = open_sea[i] * std::max(0.0, sat_sea[i] - w[i]) * per_e;
        const double e_land_per_land = wet * std::max(0.0, sat_land[i] - w[i]) * per_e;
        evap[i] = e_sea + land[i] * e_land_per_land;
        const double condense = std::max(0.0, w[i] - sat_air[i]) * per_c + w[i] * uplift[i];
        const double dissolve = c[i] * (dryness(w[i], i) * per_d + sinking[i]);
        rain[i] = std::max(0.0, c[i] - rain_above) * per_p;
        vapor_next[i] = std::max(0.0, w0[i] + dt * (vapor_in[i] * inv_area[i] + evap[i] - condense + dissolve));
        cloud_next[i] = std::max(0.0, c0[i] + dt * (cloud_in[i] * inv_area[i] + condense - dissolve - rain[i]));
        const double soil_next = std::min(std::max(soil[i] + dt * (rain[i] - e_land_per_land), 0.0), capacity);
        soil[i] = land[i] > 0.0 ? soil_next : soil[i];
    }
    if (recording) {
        double* precip_sum = &precip_[index(k, 0)];
        double* evap_sum = &evap_[index(k, 0)];
        double* cloud_sum = &cloud_[index(k, 0)];
        const double share = now.share;
        SPHOREX_EACH_APART
        for (std::size_t i = first; i < last; ++i) {
            precip_sum[i] += rain[i] * dt;
            evap_sum[i] += evap[i] * dt;
            cloud_sum[i] += share * cloud_next[i];
        }
    }
    part.sync();  // the next sub-step's sweeps overwrite the iterates read here
}

}  // namespace sphorex::climate
