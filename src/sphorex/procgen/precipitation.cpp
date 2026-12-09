#include "sphorex/procgen/precipitation.hpp"
#include "detail.hpp"
#include "parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

constexpr double kSecondsPerDay = 86400.0;
constexpr double kEarthDayHours = 23.934;
constexpr double kDeg = kPi / 180.0;

constexpr detail::Require require{"precipitation"};

/// Latitude bands of the zonal means that place the thermal equator.
constexpr int kBands = 36;
constexpr double kBandWidth = kPi / kBands;

double band_latitude(double b) { return -kPi / 2.0 + (b + 0.5) * kBandWidth; }

/// Zonal mean temperature (sea level) of snapshot k, per band; an empty
/// band (coarse mesh at a pole) takes the nearest filled one.
std::vector<double> zonal_means(const ClimateMap& m, int k) {
    std::vector<double> sum(kBands, 0.0);
    std::vector<double> weight(kBands, 0.0);
    for (std::size_t i = 0; i < m.cell_count(); ++i) {
        const int b = std::clamp(static_cast<int>((m.cell_latitude(i) + kPi / 2.0) / kBandWidth), 0, kBands - 1);
        sum[static_cast<std::size_t>(b)] += m.cell_area(i) * m.sample(k, i);
        weight[static_cast<std::size_t>(b)] += m.cell_area(i);
    }
    std::vector<double> zonal(kBands);
    for (int b = 0; b < kBands; ++b) {
        if (weight[static_cast<std::size_t>(b)] > 0.0) {
            zonal[static_cast<std::size_t>(b)] = sum[static_cast<std::size_t>(b)] / weight[static_cast<std::size_t>(b)];
            continue;
        }
        for (int d = 1; d < kBands; ++d) {
            const int c = b + (b < kBands / 2 ? d : -d);
            if (c >= 0 && c < kBands && weight[static_cast<std::size_t>(c)] > 0.0) {
                zonal[static_cast<std::size_t>(b)] = sum[static_cast<std::size_t>(c)] / weight[static_cast<std::size_t>(c)];
                break;
            }
        }
    }
    return zonal;
}

/// The zonal mean temperature at a latitude (linear between bands).
double zonal_at(const std::vector<double>& zonal, double latitude) {
    const double x = std::clamp((latitude + kPi / 2.0) / kBandWidth - 0.5, 0.0, kBands - 1.0);
    const int b0 = std::min(static_cast<int>(x), kBands - 2);
    const double w = x - b0;
    return (1.0 - w) * zonal[static_cast<std::size_t>(b0)] + w * zonal[static_cast<std::size_t>(b0 + 1)];
}

/// Latitude of the thermal equator: the warmest band within 45° (refined
/// by a parabola), kept within 0.8 of the Hadley edge and 30°.
double thermal_equator_of(const std::vector<double>& zonal, double hadley) {
    int best = kBands / 2;
    for (int b = 0; b < kBands; ++b) {
        if (std::abs(band_latitude(b)) <= 45.0 * kDeg && zonal[static_cast<std::size_t>(b)] > zonal[static_cast<std::size_t>(best)]) best = b;
    }
    double peak = best;
    if (best > 0 && best < kBands - 1) {
        const double y0 = zonal[static_cast<std::size_t>(best - 1)];
        const double y1 = zonal[static_cast<std::size_t>(best)];
        const double y2 = zonal[static_cast<std::size_t>(best + 1)];
        const double curve = y0 - 2.0 * y1 + y2;
        if (curve < 0.0) peak += std::clamp(0.5 * (y0 - y2) / curve, -0.5, 0.5);
    }
    const double limit = std::min(0.8 * hadley, 30.0 * kDeg);
    return std::clamp(band_latitude(peak), -limit, limit);
}

void check_params(const PrecipitationParams& p) {
    require(p.planet_radius_km > 0.0, "planet_radius_km must be positive");
    require(p.hadley_edge_deg >= 5.0 && p.hadley_edge_deg <= 80.0, "hadley_edge_deg must be in [5, 80]");
    require(p.wind_speed_ms >= 0.0, "wind_speed_ms must not be negative");
    require(p.thermal_pressure_per_k >= 0.0, "thermal_pressure_per_k must not be negative");
    require(p.max_deflection_deg >= 0.0 && p.max_deflection_deg <= 90.0, "max_deflection_deg must be in [0, 90]");
    require(p.vapor_at_0c_mm > 0.0, "vapor_at_0c_mm must be positive");
    require(p.vapor_per_k >= 0.0, "vapor_per_k must not be negative");
    require(p.evaporation_days > 0.0, "evaporation_days must be positive");
    require(p.soil_capacity_mm > 0.0, "soil_capacity_mm must be positive");
    require(p.condensation_humidity > 0.0 && p.condensation_humidity <= 1.0, "condensation_humidity must be in (0, 1]");
    require(p.condensation_hours > 0.0, "condensation_hours must be positive");
    require(p.boundary_layer_km >= 0.0, "boundary_layer_km must not be negative");
    require(p.moisture_scale_km > 0.0, "moisture_scale_km must be positive");
    require(p.cloud_wind_scale >= 0.0, "cloud_wind_scale must not be negative");
    require(p.cloud_dissipation_hours > 0.0, "cloud_dissipation_hours must be positive");
    require(p.autoconversion_mm >= 0.0, "autoconversion_mm must not be negative");
    require(p.precipitation_hours > 0.0, "precipitation_hours must be positive");
    require(p.cloud_cover_mm > 0.0, "cloud_cover_mm must be positive");
    require(p.mixing_m2_per_s >= 0.0, "mixing_m2_per_s must not be negative");
    require(p.spinup_years >= 1, "spinup_years must be at least 1");
    require(p.feedback_passes >= 0, "feedback_passes must not be negative");
}

}  // namespace

/// Relaxation times of the exchanges within a cell, in seconds.
struct Precipitation::Timescales {
    double evaporation = 0.0;
    double condensation = 0.0;
    double dissipation = 0.0;
    double precipitation = 0.0;
};

/// The water of every cell (mm): vapour, cloud water and soil water.
/// Vapour and cloud are read from the neighbours, so a sub-step does not
/// update them in place: it reads one of each pair and writes the other.
struct Precipitation::Water {
    std::array<std::vector<double>, 2> vapor, cloud;
    std::vector<double> soil;
    int now = 0;  ///< the pair's current one
};

/// What the transport needs of the mesh, fixed over the water cycle.
struct Precipitation::Transport {
    /// One edge of a cell, seen from the cell.
    struct Link {
        std::uint32_t edge = 0;
        std::uint32_t a = 0;  ///< the edge's ends (flux runs from a to b)
        std::uint32_t b = 0;
        double sign = 0.0;  ///< −1 when the cell is a (the flux leaves it), else +1
    };
    /// Each cell's three edges by increasing edge index: the order in which
    /// a loop over the edges would add their fluxes up.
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
};

Precipitation::Precipitation(const ClimateMap& m, const StarSystem& star, const PrecipitationParams& params,
                             const Precipitation* warm_start)
    : params_(params), cells_(m.cell_count()), samples_(m.samples_per_year()), year_days_(m.year_days()) {
    check_params(params_);
    require(m.mesh().size() == cells_, "the climate mesh does not match its cells");
    const SurfaceMesh mesh = m.mesh().scaled(params_.planet_radius_km * 1000.0);
    const std::vector<double> edge_wind = circulate(m, star, mesh);
    const int substeps = fit_substeps(mesh, edge_wind);
    water_cycle(m, mesh, edge_wind, substeps, warm_start);
    annual_totals(m);
}

std::vector<double> Precipitation::circulate(const ClimateMap& m, const StarSystem& star, const SurfaceMesh& mesh) {
    // Every snapshot: the thermal equator, the pressure belts around it with
    // the thermal lows and highs of land, the wind down the pressure
    // gradient turned by the spin, its flow across the edges and the ascent
    // it forces.
    const PrecipitationParams& p = params_;
    const std::size_t n = cells_;
    const int steps = samples_;
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    hadley_deg_ = std::clamp(p.hadley_edge_deg * std::sqrt(star.sidereal_day_hours() / kEarthDayHours), 15.0, 60.0);
    const double hadley = hadley_deg_ * kDeg;
    const std::size_t total = static_cast<std::size_t>(steps) * n;
    itcz_.assign(static_cast<std::size_t>(steps), 0.0);
    pressure_.assign(total, 0.0);
    ascent_.assign(total, 0.0);
    wind_.assign(total, Vec3{});
    std::vector<double> edge_wind(static_cast<std::size_t>(steps) * edges.size());

    std::vector<double> height(n);
    for (std::size_t i = 0; i < n; ++i) {
        height[i] = m.land_fraction(i) * (1000.0 * m.land_height_km(i) + m.land_ice_m(i));
    }
    std::vector<Vec3> height_gradient;
    mesh.gradient(height, height_gradient);
    const double sin_full = std::sin(15.0 * kDeg);
    std::vector<double> pressure(n);
    std::vector<Vec3> grad;
    std::vector<double> divergence(n);
    for (int k = 0; k < steps; ++k) {
        const std::vector<double> zonal = zonal_means(m, k);
        const double equator = thermal_equator_of(zonal, hadley);
        itcz_[static_cast<std::size_t>(k)] = equator;

        // Pressure: belts around the thermal equator, plus the thermal lows
        // and highs of land.
        for (std::size_t i = 0; i < n; ++i) {
            const double lat = m.cell_latitude(i);
            const double s = lat - equator;
            const double side = s >= 0.0 ? kPi / 2.0 - equator : kPi / 2.0 + equator;  // to the pole
            const double a = std::abs(s);
            const double x = a < hadley ? (kPi / 6.0) * a / hadley
                                        : kPi / 6.0 + (kPi / 3.0) * (a - hadley) / std::max(side - hadley, 1e-3);
            const double anomaly = m.sample(k, i) - zonal_at(zonal, lat);
            pressure[i] = -std::cos(6.0 * x) - p.thermal_pressure_per_k * m.land_fraction(i) * anomaly;
            pressure_[index(k, i)] = pressure[i];
        }
        // Wind: down the gradient, turned by the spin.
        mesh.gradient(pressure, grad);
        const double scale = p.wind_speed_ms * mesh.radius() / 6.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double sin_lat = std::sin(m.cell_latitude(i));
            const double turn = p.max_deflection_deg * kDeg * std::min(1.0, std::abs(sin_lat) / sin_full);
            const double angle = sin_lat >= 0.0 ? -turn : turn;  // clockwise in the north
            const Vec3 v = grad[i] * -scale;
            Vec3 w = v * std::cos(angle) + cross(mesh.centroid(i), v) * std::sin(angle);
            const double speed = w.length();
            if (speed > 2.0 * p.wind_speed_ms) w *= 2.0 * p.wind_speed_ms / speed;
            wind_[index(k, i)] = w;
        }
        // Flow across the edges, divergence and the forced ascent.
        std::fill(divergence.begin(), divergence.end(), 0.0);
        for (std::size_t e = 0; e < edges.size(); ++e) {
            const SurfaceMesh::Edge& ed = edges[e];
            const double u = 0.5 * dot(wind_[index(k, ed.a)] + wind_[index(k, ed.b)], ed.direction);
            edge_wind[static_cast<std::size_t>(k) * edges.size() + e] = u;
            divergence[ed.a] += u * ed.length;
            divergence[ed.b] -= u * ed.length;
        }
        for (std::size_t i = 0; i < n; ++i) {
            ascent_[index(k, i)] = -divergence[i] / mesh.area(i) * p.boundary_layer_km * 1000.0 +
                                   dot(wind_[index(k, i)], height_gradient[i]);
        }
    }
    return edge_wind;
}

Precipitation::Timescales Precipitation::timescales() const {
    constexpr double kSecondsPerHour = 3600.0;
    return {params_.evaporation_days * kSecondsPerDay, params_.condensation_hours * kSecondsPerHour,
            params_.cloud_dissipation_hours * kSecondsPerHour, params_.precipitation_hours * kSecondsPerHour};
}

int Precipitation::fit_substeps(const SurfaceMesh& mesh, const std::vector<double>& edge_wind) const {
    // Stable for the advection and mixing of every snapshot (the clouds'
    // wind may be the faster). The exchanges within a cell are taken at
    // their end-of-step state (implicit), so they need only be no faster
    // than a few time steps for accuracy.
    const PrecipitationParams& p = params_;
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    const Timescales tau = timescales();
    const double sample_s = year_days_ / samples_ * kSecondsPerDay;
    const double carry = std::max(1.0, p.cloud_wind_scale);
    double rate_max = 1.0 / std::min({tau.evaporation, tau.condensation, tau.dissipation, tau.precipitation}) / 3.0;
    std::vector<double> out(cells_);
    for (int k = 0; k < samples_; ++k) {
        std::fill(out.begin(), out.end(), 0.0);
        for (std::size_t e = 0; e < edges.size(); ++e) {
            const SurfaceMesh::Edge& ed = edges[e];
            const double u = std::abs(edge_wind[static_cast<std::size_t>(k) * edges.size() + e]);
            const double flow = carry * u * ed.length + p.mixing_m2_per_s * ed.length / ed.distance;
            out[ed.a] += flow;
            out[ed.b] += flow;
        }
        for (std::size_t i = 0; i < cells_; ++i) {
            rate_max = std::max(rate_max, out[i] / mesh.area(i));
        }
    }
    return std::max(1, static_cast<int>(std::ceil(sample_s * rate_max / 0.5)));
}

void Precipitation::water_cycle(const ClimateMap& m, const SurfaceMesh& mesh, const std::vector<double>& edge_wind,
                                int substeps, const Precipitation* warm_start) {
    // Spin-up, then one recorded year. Vapour and cloud water are carried
    // across the edges (upwind) and mixed; in each cell vapour evaporates
    // in, condenses into cloud, and cloud evaporates back or rains out.
    const PrecipitationParams& p = params_;
    const std::size_t n = cells_;
    const int steps = samples_;
    const double scale_h = p.moisture_scale_km * 1000.0;
    Water water;
    for (std::vector<double>& v : water.vapor) v.assign(n, 0.0);
    for (std::vector<double>& v : water.cloud) v.assign(n, 0.0);
    water.soil.assign(n, 0.5 * p.soil_capacity_mm);
    const bool warm = warm_start && warm_start->cells_ == n && !warm_start->end_vapor_.empty();
    if (warm) {
        water.vapor[0] = warm_start->end_vapor_;
        water.cloud[0] = warm_start->end_cloud_;
        water.soil = warm_start->end_soil_;
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            water.vapor[0][i] = p.condensation_humidity * saturation_mm(m.sample(0, i));
        }
    }
    // A warm start is the end of a similar year: record the next one directly.
    const int years = warm ? 1 : p.spinup_years + 1;
    const std::size_t total = static_cast<std::size_t>(steps) * n;
    vapor_.assign(total, 0.0);
    humidity_.assign(total, 0.0);
    cloud_.assign(total, 0.0);
    cover_.assign(total, 0.0);
    precip_.assign(total, 0.0);
    evap_.assign(total, 0.0);
    soil_.assign(total, 0.0);
    const std::vector<SurfaceMesh::Edge>& edges = mesh.edges();
    Transport transport;
    transport.links.resize(n);
    transport.mixing.resize(edges.size());
    transport.inv_area.resize(n);
    transport.land.resize(n);
    for (std::size_t e = 0; e < edges.size(); ++e) {
        transport.mixing[e] = p.mixing_m2_per_s * edges[e].length / edges[e].distance;
    }
    for (std::size_t i = 0; i < n; ++i) {
        std::array<Transport::Link, 3>& links = transport.links[i];
        for (std::size_t j = 0; j < 3; ++j) {
            const std::uint32_t e = mesh.cell_edges(i)[j];
            links[j] = {e, edges[e].a, edges[e].b, edges[e].a == i ? -1.0 : 1.0};
        }
        std::sort(links.begin(), links.end(), [](const auto& x, const auto& y) { return x.edge < y.edge; });
        transport.inv_area[i] = 1.0 / mesh.area(i);
        transport.land[i] = m.land_fraction(i);
    }
    const Timescales tau = timescales();
    Interval now;
    for (std::vector<double>* v : {&now.t_air, &now.sat_air, &now.sat_sea, &now.sat_land, &now.open_sea, &now.uplift,
                                   &now.sinking, &now.sea_gain, &now.sea_loss, &now.air_gain, &now.inv_sat_air,
                                   &now.inv_cover_scale}) {
        v->assign(n, 0.0);
    }
    now.vapor_carry.assign(edges.size(), 0.0);
    now.cloud_carry.assign(edges.size(), 0.0);
    now.dt = year_days_ / steps * kSecondsPerDay / substeps;
    now.share = 1.0 / substeps;
    // Every thread steps its own cells; they meet once the conditions of an
    // interval are set and after every sub-step, when the neighbours' water
    // is read. Each keeps its own count of which water is current (the same
    // in all).
    detail::in_parallel(n, [&](const detail::Part& part) {
        const std::size_t first = part.first();
        const std::size_t last = part.last();
        const auto [first_edge, last_edge] = part.items(edges.size());
        int current = water.now;
        for (int year = 0; year < years; ++year) {
            const bool recording = year == years - 1;
            for (int k = 0; k < steps; ++k) {
                const std::vector<double>& vapor = water.vapor[static_cast<std::size_t>(current)];
                for (std::size_t i = first; i < last; ++i) {
                    const double f = m.land_fraction(i);
                    const double t_land = m.land_surface_sample(k, i);
                    const double t_sea = m.sea_sample(k, i);
                    now.t_air[i] = f * t_land + (1.0 - f) * t_sea;
                    now.sat_air[i] = p.condensation_humidity * saturation_mm(now.t_air[i]);
                    now.sat_sea[i] = saturation_mm(t_sea);
                    now.sat_land[i] = saturation_mm(t_land);
                    now.open_sea[i] = (1.0 - f) * (1.0 - m.sea_ice_cover(m.sea_ice_sample(k, i)));
                    now.uplift[i] = std::max(0.0, ascent_[index(k, i)]) / scale_h;
                    now.sinking[i] = std::max(0.0, -ascent_[index(k, i)]) / scale_h;
                    now.sea_gain[i] = now.open_sea[i] * now.sat_sea[i] / tau.evaporation;
                    now.sea_loss[i] = now.open_sea[i] / tau.evaporation;
                    now.air_gain[i] = now.sat_air[i] / tau.condensation;
                    now.inv_sat_air[i] = now.sat_air[i] > 0.0 ? 1.0 / now.sat_air[i] : 0.0;
                    now.inv_cover_scale[i] = 1.0 / cover_scale(now.t_air[i]);
                    if (recording) {
                        vapor_[index(k, i)] = vapor[i];
                        humidity_[index(k, i)] = vapor[i] / saturation_mm(now.t_air[i]);
                        soil_[index(k, i)] = water.soil[i] / p.soil_capacity_mm;
                    }
                }
                const double* wind = &edge_wind[static_cast<std::size_t>(k) * edges.size()];
                for (std::size_t e = first_edge; e < last_edge; ++e) {
                    now.vapor_carry[e] = wind[e] * edges[e].length;
                    now.cloud_carry[e] = wind[e] * p.cloud_wind_scale * edges[e].length;
                }
                part.sync();
                for (int s = 0; s < substeps; ++s) {
                    substep(transport, now, k, recording, water, current, first, last);
                    current = 1 - current;
                    part.sync();
                }
            }
        }
        if (first == 0) water.now = current;  // the same in every thread
    });
    const auto current = static_cast<std::size_t>(water.now);
    end_vapor_ = water.vapor[current];
    end_cloud_ = water.cloud[current];
    end_soil_ = water.soil;
}

void Precipitation::substep(const Transport& transport, const Interval& now, int k, bool recording, Water& water,
                            int current, std::size_t first, std::size_t last) {
    const PrecipitationParams& p = params_;
    const Timescales tau = timescales();
    // Rates as reciprocals: a product is several times cheaper than a
    // division in this loop.
    const double per_e = 1.0 / tau.evaporation;
    const double per_c = 1.0 / tau.condensation;
    const double per_d = 1.0 / tau.dissipation;
    const double per_p = 1.0 / tau.precipitation;
    const double per_capacity = 1.0 / p.soil_capacity_mm;
    const double rain_gain = p.autoconversion_mm * per_p;
    const double dt = now.dt;
    const auto from = static_cast<std::size_t>(current);
    const double* vapor = water.vapor[from].data();
    const double* cloud = water.cloud[from].data();
    double* vapor_next = water.vapor[1 - from].data();
    double* cloud_next = water.cloud[1 - from].data();
    double* soil = water.soil.data();
    for (std::size_t i = first; i < last; ++i) {
        // Carried in across the edges (upwind carriage plus mixing, from a
        // to b), added up edge by edge in the order of the edges.
        double vapor_change = 0.0;
        double cloud_change = 0.0;
        // (Selections, not branches: which way the wind blows and which
        // regime holds change from cell to cell, so branches mispredict.)
        for (const Transport::Link& l : transport.links[i]) {
            const double u = now.vapor_carry[l.edge];
            const double uc = now.cloud_carry[l.edge];
            const double mixing = transport.mixing[l.edge];
            const double va = vapor[l.a];
            const double vb = vapor[l.b];
            const double ca = cloud[l.a];
            const double cb = cloud[l.b];
            const double vapor_flux = u * (u > 0.0 ? va : vb) + mixing * (va - vb);
            const double cloud_flux = uc * (uc > 0.0 ? ca : cb) + mixing * (ca - cb);
            vapor_change += l.sign * vapor_flux;
            cloud_change += l.sign * cloud_flux;
        }
        // Each exchange is linear in the vapour or the cloud water within
        // its regime: solve for the end-of-step state with the regimes of
        // the start, take the fluxes at it and apply them (water is
        // conserved exactly).
        const double sat_air = now.sat_air[i];
        const double sat_sea = now.sat_sea[i];
        const double sat_land = now.sat_land[i];
        const double open_sea = now.open_sea[i];
        const double uplift = now.uplift[i];
        const double sinking = now.sinking[i];
        const double f = transport.land[i];
        const double inv_area = transport.inv_area[i];
        const double inv_sat_air = now.inv_sat_air[i];
        const double w0 = vapor[i];
        const double c0 = cloud[i];
        const double wet = soil[i] * per_capacity;
        const double vapor_in = vapor_change * inv_area;
        const bool sea_dries = w0 < sat_sea;
        const bool land_dries = w0 < sat_land;
        const bool condensing = w0 > sat_air;
        const double land_rate = land_dries ? f * wet * per_e : 0.0;
        double gain = vapor_in;  // independent of w
        double loss = 0.0;       // per mm of w
        gain += sea_dries ? now.sea_gain[i] : 0.0;
        loss += sea_dries ? now.sea_loss[i] : 0.0;
        gain += land_rate * sat_land;
        loss += land_rate;
        gain += condensing ? now.air_gain[i] : 0.0;
        loss += condensing ? per_c : 0.0;
        loss += uplift;
        const double dry0 = sat_air > 0.0 ? std::max(0.0, 1.0 - w0 * inv_sat_air) : 1.0;
        gain += c0 * (dry0 * per_d + sinking);  // dissolving cloud, at its start
        const double w = std::max(0.0, (w0 + dt * gain) / (1.0 + dt * loss));
        const double e_sea = open_sea * std::max(0.0, sat_sea - w) * per_e;
        const double e_land_per_land = wet * std::max(0.0, sat_land - w) * per_e;
        const double evap = e_sea + f * e_land_per_land;
        const double condense = std::max(0.0, w - sat_air) * per_c + w * uplift;
        const double dryness = sat_air > 0.0 ? std::max(0.0, 1.0 - w * inv_sat_air) : 1.0;
        const double sink = dryness * per_d + sinking;
        const double cloud_in = cloud_change * inv_area + condense;
        const bool raining = c0 > p.autoconversion_mm;
        const double c = std::max(0.0, (c0 + dt * (cloud_in + (raining ? rain_gain : 0.0))) /
                                           (1.0 + dt * (sink + (raining ? per_p : 0.0))));
        const double dissolve = c * sink;
        const double rain = std::max(0.0, c - p.autoconversion_mm) * per_p;
        vapor_next[i] = std::max(0.0, w0 + dt * (vapor_in + evap - condense + dissolve));
        cloud_next[i] = std::max(0.0, c0 + dt * (cloud_in - dissolve - rain));
        const double soil_next = std::clamp(soil[i] + dt * (rain - e_land_per_land), 0.0, p.soil_capacity_mm);
        soil[i] = f > 0.0 ? soil_next : soil[i];
        if (recording) {
            const std::size_t at = index(k, i);
            precip_[at] += rain * dt;
            evap_[at] += evap * dt;
            cloud_[at] += now.share * cloud_next[i];
            cover_[at] += now.share * (1.0 - std::exp(-std::max(0.0, cloud_next[i]) * now.inv_cover_scale[i]));
        }
    }
}

void Precipitation::annual_totals(const ClimateMap& m) {
    // Rates (mm per day) and annual totals; then a year of the planet → per
    // year.
    const std::size_t n = cells_;
    const int steps = samples_;
    const double sample_s = year_days_ / steps * kSecondsPerDay;
    annual_precip_.assign(n, 0.0);
    annual_evap_.assign(n, 0.0);
    annual_snow_.assign(n, 0.0);
    annual_cover_.assign(n, 0.0);
    double land_area = 0.0;
    for (int k = 0; k < steps; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            const double rain_mm = precip_[index(k, i)];
            annual_cover_[i] += cover_[index(k, i)] / steps;
            annual_precip_[i] += rain_mm / 1000.0;
            annual_evap_[i] += evap_[index(k, i)] / 1000.0;
            if (m.sample(k, i) - m.land_fraction(i) * m.params().lapse_rate_k_per_km *
                                     (m.land_height_km(i) + m.land_ice_m(i) / 1000.0) <
                0.0) {
                annual_snow_[i] += rain_mm / 1000.0;
            }
            precip_[index(k, i)] = rain_mm / sample_s * kSecondsPerDay;
            evap_[index(k, i)] = evap_[index(k, i)] / sample_s * kSecondsPerDay;
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        const double a = m.cell_area(i);
        const double f = m.land_fraction(i);
        global_precip_ += a * annual_precip_[i];
        global_evap_ += a * annual_evap_[i];
        global_cover_ += a * annual_cover_[i];
        land_precip_ += a * f * annual_precip_[i];
        sea_precip_ += a * (1.0 - f) * annual_precip_[i];
        land_area += a * f;
    }
    land_precip_ = land_area > 0.0 ? land_precip_ / land_area : 0.0;
    sea_precip_ = land_area < 1.0 ? sea_precip_ / (1.0 - land_area) : 0.0;
}

double Precipitation::saturation_mm(double temperature_c) const {
    return params_.vapor_at_0c_mm * std::exp(params_.vapor_per_k * std::clamp(temperature_c, -80.0, 60.0));
}

double Precipitation::cover_scale(double temperature_c) const {
    return params_.cloud_cover_mm * std::sqrt(saturation_mm(temperature_c) / saturation_mm(15.0));
}

double Precipitation::cloud_cover_of(double cloud_water_mm, double temperature_c) const {
    return 1.0 - std::exp(-std::max(0.0, cloud_water_mm) / cover_scale(temperature_c));
}

void Precipitation::locate(double t_days, int& k0, int& k1, double& w) const {
    double x = t_days / year_days_ * samples_ - 0.5;  // interval middles at k + 0.5
    x -= std::floor(x / samples_) * samples_;
    k0 = std::min(samples_ - 1, static_cast<int>(x));
    w = std::clamp(x - k0, 0.0, 1.0);
    k1 = (k0 + 1) % samples_;
}

double Precipitation::precipitation(double t_days, std::size_t i) const {
    int k0 = 0, k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * precipitation_sample(k0, i) + w * precipitation_sample(k1, i);
}

std::vector<double> Precipitation::precipitation_field(double t_days) const {
    int k0 = 0, k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    std::vector<double> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) {
        out[i] = (1.0 - w) * precipitation_sample(k0, i) + w * precipitation_sample(k1, i);
    }
    return out;
}

}  // namespace sphorex::procgen

namespace sphorex::procgen {

double Precipitation::cloud_cover(double t_days, std::size_t i) const {
    int k0 = 0, k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    return (1.0 - w) * cloud_cover_sample(k0, i) + w * cloud_cover_sample(k1, i);
}

std::vector<double> Precipitation::cloud_cover_field(double t_days) const {
    int k0 = 0, k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    std::vector<double> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) out[i] = (1.0 - w) * cloud_cover_sample(k0, i) + w * cloud_cover_sample(k1, i);
    return out;
}

std::vector<double> Precipitation::cloud_water_field(double t_days) const {
    int k0 = 0, k1 = 0;
    double w = 0.0;
    locate(t_days, k0, k1, w);
    std::vector<double> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) out[i] = (1.0 - w) * cloud_water_sample(k0, i) + w * cloud_water_sample(k1, i);
    return out;
}

std::vector<double> Precipitation::humidity_field(double t_days) const {
    // Snapshots are states at k·year/samples (not interval means).
    double x = t_days / year_days_ * samples_;
    x -= std::floor(x / samples_) * samples_;
    const int k0 = std::min(samples_ - 1, static_cast<int>(x));
    const int k1 = (k0 + 1) % samples_;
    const double w = std::clamp(x - k0, 0.0, 1.0);
    std::vector<double> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) out[i] = (1.0 - w) * humidity_sample(k0, i) + w * humidity_sample(k1, i);
    return out;
}

std::vector<Vec3> Precipitation::cloud_wind_field(double t_days) const {
    // Snapshots are states at k·year/samples (not interval means).
    double x = t_days / year_days_ * samples_;
    x -= std::floor(x / samples_) * samples_;
    const int k0 = std::min(samples_ - 1, static_cast<int>(x));
    const int k1 = (k0 + 1) % samples_;
    const double w = std::clamp(x - k0, 0.0, 1.0);
    std::vector<Vec3> out(cells_);
    for (std::size_t i = 0; i < cells_; ++i) out[i] = cloud_wind_sample(k0, i) * (1.0 - w) + cloud_wind_sample(k1, i) * w;
    return out;
}

}  // namespace sphorex::procgen

namespace sphorex::procgen {

CloudyClimate solve_cloudy_climate(const VoxelPlanet& planet, const StarSystem& star, const ClimateParams& climate,
                                   const PrecipitationParams& precipitation, const CloudyClimate* warm_start,
                                   std::span<const double> land_ice_m) {
    require(precipitation.feedback_passes >= 0, "feedback_passes must not be negative");
    const ClimateMap* warm_climate = warm_start ? warm_start->climate.get() : nullptr;
    const Precipitation* warm_rain = warm_start ? warm_start->precipitation.get() : nullptr;
    int passes = precipitation.feedback_passes;
    // The warm start's clouds, when they fit this climate's mesh and year.
    std::span<const double> clouds;
    if (passes > 0 && warm_climate && warm_rain && warm_rain->samples_per_year() == climate.steps_per_year &&
        warm_climate->params().grid_depth == climate.grid_depth &&
        warm_climate->mesh_depth() == std::min(climate.grid_depth, planet.grid().depth())) {
        clouds = warm_rain->cloud_cover_samples();
        --passes;
    }
    CloudyClimate out;
    out.climate = std::make_shared<const ClimateMap>(planet, star, climate, warm_climate, land_ice_m, clouds);
    out.precipitation = std::make_shared<const Precipitation>(*out.climate, star, precipitation, warm_rain);
    for (int pass = 0; pass < passes; ++pass) {
        out.climate = std::make_shared<const ClimateMap>(planet, star, climate, out.climate.get(), land_ice_m,
                                                         out.precipitation->cloud_cover_samples());
        out.precipitation = std::make_shared<const Precipitation>(*out.climate, star, precipitation,
                                                                  out.precipitation.get());
    }
    return out;
}

}  // namespace sphorex::procgen
