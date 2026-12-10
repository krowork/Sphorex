// Precipitation: the water cycle, from the evaporation to the rain.
#include "sphorex/climate/precipitation.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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
    std::vector<double> vapor_gain, vapor_loss, land_rate, cloud_gain, cloud_loss;
};

/// The mesh as the transport sees it, fixed over the water cycle.
struct Precipitation::Transport {
    /// One edge of a cell, seen from the cell.
    struct Link {
        std::uint32_t edge = 0;
        std::uint32_t a = 0;  ///< the edge's ends (a flux > 0 runs from a to b)
        std::uint32_t b = 0;
        std::uint32_t other = 0;  ///< the cell across the edge
        double sign = 0.0;        ///< −1 when the cell is a (a flux > 0 leaves it), else +1
    };
    std::vector<std::array<Link, 3>> links;
    std::vector<double> mixing;    ///< per edge: mixing coefficient · length / distance (m²/s)
    std::vector<double> inv_area;  ///< per cell (1/m²)
    std::vector<double> land;      ///< land fraction per cell
};

/// The conditions of one snapshot interval, held over its sub-steps.
struct Precipitation::Interval {
    double dt = 0.0;     ///< sub-step (s)
    double share = 0.0;  ///< of the interval, per sub-step
    std::vector<double> t_air, sat_air, sat_sea, sat_land, open_sea, uplift, sinking;
    std::vector<double> sea_gain, sea_loss, air_gain, inv_sat_air, inv_cover_scale;  ///< per cell
    std::vector<double> vapor_carry, cloud_carry;  ///< per edge: wind · length
    /// The transport, linear in the water: per cell, the share of its own
    /// water it carries out and of each neighbour's (by link) it takes in,
    /// per second.
    std::vector<double> vapor_out, cloud_out;
    std::vector<std::array<double, 3>> vapor_in, cloud_in;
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
         {&water.vapor_gain, &water.vapor_loss, &water.land_rate, &water.cloud_gain, &water.cloud_loss}) {
        v->assign(n, 0.0);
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
    transport.links.resize(n);
    transport.mixing.resize(edges.size());
    transport.inv_area.resize(n);
    transport.land.resize(n);
    for (std::size_t e = 0; e < edges.size(); ++e) {
        transport.mixing[e] = params_.mixing_m2_per_s * edges[e].length / edges[e].distance;
    }
    for (std::size_t i = 0; i < n; ++i) {
        std::array<Transport::Link, 3>& links = transport.links[i];
        for (std::size_t j = 0; j < 3; ++j) {
            const std::uint32_t e = mesh.cell_edges(i)[j];
            const bool is_a = edges[e].a == i;
            links[j] = {e, edges[e].a, edges[e].b, is_a ? edges[e].b : edges[e].a, is_a ? -1.0 : 1.0};
        }
        std::sort(links.begin(), links.end(), [](const auto& x, const auto& y) { return x.edge < y.edge; });
        transport.inv_area[i] = 1.0 / mesh.area(i);
        transport.land[i] = m.land_fraction(i);
    }
    return transport;
}

Precipitation::Interval Precipitation::make_interval(std::size_t edges, int substeps) const {
    const std::size_t n = cells_;
    Interval now;
    for (std::vector<double>* v : {&now.t_air, &now.sat_air, &now.sat_sea, &now.sat_land, &now.open_sea, &now.uplift,
                                   &now.sinking, &now.sea_gain, &now.sea_loss, &now.air_gain, &now.inv_sat_air,
                                   &now.inv_cover_scale}) {
        v->assign(n, 0.0);
    }
    now.vapor_carry.assign(edges, 0.0);
    now.cloud_carry.assign(edges, 0.0);
    now.vapor_out.assign(n, 0.0);
    now.cloud_out.assign(n, 0.0);
    now.vapor_in.assign(n, {});
    now.cloud_in.assign(n, {});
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

void Precipitation::set_transport(const SurfaceMesh& mesh, const EdgeWind& edge_wind, const Transport& transport,
                                  int k, Interval& now, const detail::Part& part) {
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    const auto [first_edge, last_edge] = part.items(edges.size());
    const double* wind = &edge_wind.vapor[static_cast<std::size_t>(k) * edges.size()];
    const double* cloud_wind = &edge_wind.cloud[static_cast<std::size_t>(k) * edges.size()];
    for (std::size_t e = first_edge; e < last_edge; ++e) {
        now.vapor_carry[e] = wind[e] * edges[e].length;
        now.cloud_carry[e] = cloud_wind[e] * edges[e].length;
    }
    part.sync();  // every edge is written
    // The transport of the interval, linear in the water: a flux
    // from a to b of (u⁺ + mixing)·W_a − (u⁻ + mixing)·W_b.
    for (std::size_t i = part.first(); i < part.last(); ++i) {
        double vapor_out = 0.0;
        double cloud_out = 0.0;
        for (std::size_t j = 0; j < 3; ++j) {
            const Transport::Link& l = transport.links[i][j];
            const double mixing = transport.mixing[l.edge];
            const bool leaving = l.sign < 0.0;  // the cell is a
            const double u = now.vapor_carry[l.edge];
            const double uc = now.cloud_carry[l.edge];
            const double down = std::max(0.0, u), up = std::max(0.0, -u);
            const double down_c = std::max(0.0, uc), up_c = std::max(0.0, -uc);
            vapor_out += (leaving ? down : up) + mixing;
            cloud_out += (leaving ? down_c : up_c) + mixing;
            now.vapor_in[i][j] = ((leaving ? up : down) + mixing) * transport.inv_area[i];
            now.cloud_in[i][j] = ((leaving ? up_c : down_c) + mixing) * transport.inv_area[i];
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
    Interval now = make_interval(mesh.edges().size(), substeps);
    const std::size_t total = static_cast<std::size_t>(steps) * n;
    vapor_.assign(total, 0.0);
    humidity_.assign(total, 0.0);
    cloud_.assign(total, 0.0);
    cover_.assign(total, 0.0);
    precip_.assign(total, 0.0);
    evap_.assign(total, 0.0);
    soil_.assign(total, 0.0);
    // Every thread steps its own cells; they meet once the winds of an
    // interval are set and within every sub-step, whenever the neighbours'
    // water is read. Each keeps its own count of which water is current (the
    // same in all).
    detail::in_parallel(n, [&](const detail::Part& part) {
        int current = water.now;
        for (int year = 0; year < years; ++year) {
            const bool recording = year == years - 1;
            for (int k = 0; k < steps; ++k) {
                set_conditions(m, k, now, part);
                if (recording) record_state(k, water, current, now, part);
                set_transport(mesh, edge_wind, transport, k, now, part);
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

void Precipitation::substep(const Transport& transport, const Interval& now, int k, bool recording, Water& water,
                            int current, const detail::Part& part) {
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
    const double dt = now.dt;
    const std::size_t first = part.first();
    const std::size_t last = part.last();
    const auto from = static_cast<std::size_t>(current);
    const double* w0 = water.vapor[from].data();
    const double* c0 = water.cloud[from].data();
    double* soil = water.soil.data();

    // The vapour's balance in every regime: the cloud dissolving into it,
    // the air it lifts and what it carries out.
    for (std::size_t i = first; i < last; ++i) {
        const double dry0 = now.sat_air[i] > 0.0 ? std::max(0.0, 1.0 - w0[i] * now.inv_sat_air[i]) : 1.0;
        water.vapor_gain[i] = c0[i] * (dry0 * per_d + now.sinking[i]);
        water.vapor_loss[i] = now.uplift[i] + now.vapor_out[i];
        water.land_rate[i] = transport.land[i] * soil[i] * per_capacity * per_e;
    }
    // The vapour w of a cell that ends with `held` (its start, gains and
    // what comes in, mm): w·(1 + dt·L(w)) = held + dt·G(w), with G and L
    // the regime's gain and loss. The left minus the right side grows with
    // w and is linear between the three saturations, so the regime is the
    // one between the two saturations it changes sign at.
    auto solve_vapor = [&](std::size_t i, double held) {
        const double sea = now.sat_sea[i];
        const double land = now.sat_land[i];
        const double air = now.sat_air[i];
        const double land_rate = water.land_rate[i];
        auto regime = [&](double w, double& gain, double& loss) {
            gain = 0.0;
            loss = water.vapor_loss[i];
            if (w < sea) {
                gain += now.sea_gain[i];
                loss += now.sea_loss[i];
            }
            if (w < land) {
                gain += land_rate * land;
                loss += land_rate;
            }
            if (w > air) {
                gain += now.air_gain[i];
                loss += per_c;
            }
        };
        auto excess = [&](double w) {
            double gain = 0.0;
            double loss = 0.0;
            regime(w, gain, loss);
            return w * (1.0 + dt * loss) - held - dt * gain;
        };
        double low = 0.0;
        double high = -1.0;  // < 0: no saturation above
        for (const double s : {sea, land, air}) {
            if (s <= 0.0) continue;
            if (excess(s) <= 0.0) {
                low = std::max(low, s);
            } else {
                high = high < 0.0 ? s : std::min(high, s);
            }
        }
        double gain = 0.0;
        double loss = 0.0;
        regime(high < 0.0 ? low + 1.0 : 0.5 * (low + high), gain, loss);
        double w = std::max(low, (held + dt * gain) / (1.0 + dt * loss));
        if (high >= 0.0) w = std::min(w, high);
        return w;
    };
    const double* w = w0;  // the iterate: the start, then each sweep's
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        double* next = water.vapor_sweep[static_cast<std::size_t>(sweep % 2)].data();
        for (std::size_t i = first; i < last; ++i) {
            const std::array<Transport::Link, 3>& links = transport.links[i];
            const std::array<double, 3>& in = now.vapor_in[i];
            const double carried = in[0] * w[links[0].other] + in[1] * w[links[1].other] + in[2] * w[links[2].other];
            next[i] = solve_vapor(i, w0[i] + dt * (water.vapor_gain[i] + carried));
        }
        part.sync();
        w = next;
    }

    // The cloud's balance with that vapour: condensation in; dissolving and
    // what it carries out. It rains above autoconversion_mm, if it ends there.
    for (std::size_t i = first; i < last; ++i) {
        const double sat_air = now.sat_air[i];
        const double dryness = sat_air > 0.0 ? std::max(0.0, 1.0 - w[i] * now.inv_sat_air[i]) : 1.0;
        water.cloud_gain[i] = std::max(0.0, w[i] - sat_air) * per_c + w[i] * now.uplift[i];
        water.cloud_loss[i] = dryness * per_d + now.sinking[i] + now.cloud_out[i];
    }
    const double* c = c0;
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
        double* next = water.cloud_sweep[static_cast<std::size_t>(sweep % 2)].data();
        for (std::size_t i = first; i < last; ++i) {
            const std::array<Transport::Link, 3>& links = transport.links[i];
            const std::array<double, 3>& in = now.cloud_in[i];
            const double carried = in[0] * c[links[0].other] + in[1] * c[links[1].other] + in[2] * c[links[2].other];
            const double held = c0[i] + dt * (water.cloud_gain[i] + carried);
            const double loss = 1.0 + dt * water.cloud_loss[i];
            const double dry = held / loss;
            next[i] = dry <= p.autoconversion_mm ? dry : (held + dt * rain_gain) / (loss + dt * per_p);
        }
        part.sync();
        c = next;
    }

    // The fluxes at that state, applied.
    double* vapor_next = water.vapor[1 - from].data();
    double* cloud_next = water.cloud[1 - from].data();
    for (std::size_t i = first; i < last; ++i) {
        // Carried in across the edges (upwind carriage plus mixing, from a
        // to b): each edge's flux is the same seen from either side.
        double vapor_in = 0.0;
        double cloud_in = 0.0;
        for (const Transport::Link& l : transport.links[i]) {
            const double u = now.vapor_carry[l.edge];
            const double uc = now.cloud_carry[l.edge];
            const double mixing = transport.mixing[l.edge];
            const double wa = w[l.a];
            const double wb = w[l.b];
            const double ca = c[l.a];
            const double cb = c[l.b];
            vapor_in += l.sign * (u * (u > 0.0 ? wa : wb) + mixing * (wa - wb));
            cloud_in += l.sign * (uc * (uc > 0.0 ? ca : cb) + mixing * (ca - cb));
        }
        vapor_in *= transport.inv_area[i];
        cloud_in *= transport.inv_area[i];
        const double f = transport.land[i];
        const double wet = soil[i] * per_capacity;
        const double sat_air = now.sat_air[i];
        const double e_sea = now.open_sea[i] * std::max(0.0, now.sat_sea[i] - w[i]) * per_e;
        const double e_land_per_land = wet * std::max(0.0, now.sat_land[i] - w[i]) * per_e;
        const double evap = e_sea + f * e_land_per_land;
        const double condense = std::max(0.0, w[i] - sat_air) * per_c + w[i] * now.uplift[i];
        const double dryness = sat_air > 0.0 ? std::max(0.0, 1.0 - w[i] * now.inv_sat_air[i]) : 1.0;
        const double dissolve = c[i] * (dryness * per_d + now.sinking[i]);
        const double rain = std::max(0.0, c[i] - p.autoconversion_mm) * per_p;
        vapor_next[i] = std::max(0.0, w0[i] + dt * (vapor_in + evap - condense + dissolve));
        cloud_next[i] = std::max(0.0, c0[i] + dt * (cloud_in + condense - dissolve - rain));
        const double soil_next = std::clamp(soil[i] + dt * (rain - e_land_per_land), 0.0, p.soil_capacity_mm);
        soil[i] = f > 0.0 ? soil_next : soil[i];
        if (recording) {
            const std::size_t at = index(k, i);
            precip_[at] += rain * dt;
            evap_[at] += evap * dt;
            cloud_[at] += now.share * cloud_next[i];
        }
    }
    part.sync();  // the next sub-step's sweeps overwrite the iterates read here
}

}  // namespace sphorex::climate
