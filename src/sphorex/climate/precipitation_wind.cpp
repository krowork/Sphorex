// Precipitation: the pressure, the winds and the ascent they force.
#include "sphorex/climate/precipitation.hpp"
#include "detail.hpp"
#include "../parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace sphorex::climate {

namespace {

constexpr double kEarthDayHours = 23.934;

using detail::kDeg;

// The thermal wind (see circulate()).
constexpr double kGravity = 9.8;             // m/s²
constexpr double kTroposphereK = 260.0;      // mean temperature of the troposphere
constexpr double kTroposphereGradient = 0.7; // its temperature contrasts over the surface's (inversions, sea ice)
constexpr double kMaxShear = 4.5;            // m/s per km

/// Latitude bands of the zonal means that place the thermal equator.
constexpr int kBands = 36;
constexpr double kBandWidth = kPi / kBands;

double band_latitude(double b) { return -kPi / 2.0 + (b + 0.5) * kBandWidth; }

/// Zonal mean temperature (sea level) of snapshot k, per band, of land and
/// sea or of the sea alone; an empty band (coarse mesh at a pole, or all
/// land) takes the nearest filled one.
std::vector<double> zonal_means(const ClimateMap& m, int k, bool sea_only = false) {
    std::vector<double> sum(kBands, 0.0);
    std::vector<double> weight(kBands, 0.0);
    for (const MeshCellIndex i : m.cells()) {
        const int b = std::clamp(static_cast<int>((m.cell_latitude(i) + kPi / 2.0) / kBandWidth), 0, kBands - 1);
        const double w = m.cell_area(i) * (sea_only ? 1.0 - m.land_fraction(i) : 1.0);
        sum[static_cast<std::size_t>(b)] += w * (sea_only ? m.sea().sample(k, i) : m.sample(k, i));
        weight[static_cast<std::size_t>(b)] += w;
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
/// by a parabola), kept within 0.8 of the Hadley edge and 30°, times `shift`.
double thermal_equator_of(const std::vector<double>& zonal, double hadley, double shift) {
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
    return shift * std::clamp(band_latitude(peak), -limit, limit);
}

/// Share of the travelling storms at `distance` from the thermal equator
/// (radians): none within the Hadley cells (up to kStormsFrom of their
/// edge), all from kStormsFull past it, smoothly between.
constexpr double kStormsFrom = -5.0 * kDeg;
constexpr double kStormsFull = 10.0 * kDeg;
double storm_track_share(double distance, double hadley) {
    const double x = std::clamp((distance - hadley - kStormsFrom) / (kStormsFull - kStormsFrom), 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

}  // namespace

Precipitation::EdgeWind Precipitation::circulate(const ClimateMap& m, const star::StarSystem& star,
                                                 const SurfaceMesh& mesh) {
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
    itcz_.assign(static_cast<std::size_t>(steps), 0.0);
    ascent_ = {steps, n, year_days_, SampleKind::State};
    wind_ = {steps, n, year_days_, SampleKind::State};
    shear_.assign(static_cast<std::size_t>(steps) * n, 0.0);
    storm_ascent_ = {steps, n, year_days_, SampleKind::State};
    EdgeWind edge_wind;
    edge_wind.vapor.resize(static_cast<std::size_t>(steps) * edges.size());
    edge_wind.cloud.resize(static_cast<std::size_t>(steps) * edges.size());
    const double spin = 2.0 * kPi / (star.sidereal_day_hours() * 3600.0);
    east_.resize(n);
    for (MeshCellIndex i{0}; i < n; ++i) east_[i] = tangent_frame(mesh.centroid(i)).east;

    std::vector<double> height(n);
    for (MeshCellIndex i{0}; i < n; ++i) {
        height[i] = m.land_fraction(i) * (1000.0 * m.land_height_km(i) + m.land_ice_m(i));
    }
    std::vector<Vec3> height_gradient;
    mesh.gradient(height, height_gradient);
    const double sin_full = std::sin(15.0 * kDeg);
    // What the latitudes give in every snapshot: their sine and the turn of
    // the wind, clockwise in the north.
    std::vector<double> sin_lat(n), cos_turn(n), sin_turn(n);
    for (MeshCellIndex i{0}; i < n; ++i) {
        sin_lat[i] = std::sin(m.cell_latitude(i));
        const double turn = p.max_deflection_deg * kDeg * std::min(1.0, std::abs(sin_lat[i]) / sin_full);
        const double angle = sin_lat[i] >= 0.0 ? -turn : turn;
        cos_turn[i] = std::cos(angle);
        sin_turn[i] = std::sin(angle);
    }
    // How wintry each polar cap is (0 in its warmest snapshot, 1 in its
    // coldest), from the mean temperature past 70°.
    std::vector<std::array<double, 2>> wintry(static_cast<std::size_t>(steps));
    {
        std::vector<std::array<double, 2>> cap(wintry.size());
        for (int k = 0; k < steps; ++k) {
            const std::vector<double> zonal = zonal_means(m, k);
            for (int h = 0; h < 2; ++h) {
                double sum = 0.0, weight = 0.0;
                for (double lat = 71.0; lat < 90.0; lat += 2.0) {
                    const double w = std::cos(lat * kDeg);
                    sum += w * zonal_at(zonal, (h == 0 ? lat : -lat) * kDeg);
                    weight += w;
                }
                cap[static_cast<std::size_t>(k)][static_cast<std::size_t>(h)] = sum / weight;
            }
        }
        for (std::size_t h = 0; h < 2; ++h) {
            double lo = cap[0][h], hi = cap[0][h];
            for (const auto& c : cap) lo = std::min(lo, c[h]), hi = std::max(hi, c[h]);
            for (std::size_t k = 0; k < cap.size(); ++k) wintry[k][h] = hi > lo ? (hi - cap[k][h]) / (hi - lo) : 0.5;
        }
    }
    // Monsoons: land warmer than the sea of its latitude draws a thermal
    // low, colder land a high. Against the sea rather than the zonal mean,
    // which on a planet whose land fills its latitudes is the land's own;
    // and only the seasons' part of it, so that land a little warmer than
    // the sea all year has no low all year.
    std::vector<double> contrast(static_cast<std::size_t>(steps) * n, 0.0);
    for (int k = 0; k < steps; ++k) {
        const std::vector<double> sea = zonal_means(m, k, true);
        for (MeshCellIndex i{0}; i < n; ++i) {
            contrast[static_cast<std::size_t>(k) * n + i] = m.land().sample(k, i) - zonal_at(sea, m.cell_latitude(i));
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        double mean = 0.0;
        for (int k = 0; k < steps; ++k) mean += contrast[static_cast<std::size_t>(k) * n + i];
        mean /= steps;
        for (int k = 0; k < steps; ++k) contrast[static_cast<std::size_t>(k) * n + i] -= mean;
    }
    // Each thread takes its own snapshots.
    detail::in_parallel(shear_.size(), [&](const detail::Part& part) {
        const auto [first, last] = part.items(static_cast<std::size_t>(steps));
        std::vector<double> pressure(n);  // in belt units (about −1 … 1)
        std::vector<Vec3> grad;
        std::vector<double> divergence(n);
        for (int k = static_cast<int>(first); k < static_cast<int>(last); ++k) {
            const std::vector<double> zonal = zonal_means(m, k);
            const double equator = thermal_equator_of(zonal, hadley, p.belt_shift);
            itcz_[static_cast<std::size_t>(k)] = equator;

            // Pressure: belts around the thermal equator, plus the thermal lows
            // and highs of land.
            for (MeshCellIndex i{0}; i < n; ++i) {
                const double lat = m.cell_latitude(i);
                const double s = lat - equator;
                const double side = s >= 0.0 ? kPi / 2.0 - equator : kPi / 2.0 + equator;  // to the pole
                const double a = std::abs(s);
                const double x = a < hadley ? (kPi / 6.0) * a / hadley
                                            : kPi / 6.0 + (kPi / 3.0) * (a - hadley) / std::max(side - hadley, 1e-3);
                const double anomaly = contrast[static_cast<std::size_t>(k) * n + i];
                // Past the subpolar lows, the polar high: the cold cap's,
                // at its strongest in its winter and gone in its summer.
                const double high = p.polar_high * wintry[static_cast<std::size_t>(k)][lat >= 0.0 ? 0 : 1];
                const double belts = x <= kPi / 3.0 ? -std::cos(6.0 * x) : -1.0 + high * (1.0 - std::cos(6.0 * x));
                pressure[i] = belts - p.thermal_pressure_per_k * m.land_fraction(i) * anomaly;
            }
            // Wind: down the gradient, turned by the spin.
            mesh.gradient(pressure, grad);
            const double scale = p.wind_speed_ms * mesh.radius() / 6.0;
            for (MeshCellIndex i{0}; i < n; ++i) {
                const Vec3 v = grad[i] * -scale;
                Vec3 w = v * cos_turn[i] + cross(mesh.centroid(i), v) * sin_turn[i];
                const double speed = w.length();
                if (speed > 2.0 * p.wind_speed_ms) w *= 2.0 * p.wind_speed_ms / speed;
                wind_.sample(k, i) = w;
                // Thermal wind: westerly where it gets colder polewards. 1/f is
                // softened within about 15° of the equator.
                const double lat = m.cell_latitude(i);
                const double reach = 1.5 * kBandWidth;
                const double per_m = (zonal_at(zonal, lat + reach) - zonal_at(zonal, lat - reach)) / (2.0 * reach * mesh.radius());
                const double per_f = sin_lat[i] / ((sin_lat[i] * sin_lat[i] + sin_full * sin_full) * 2.0 * spin);
                const double shear = -kGravity / kTroposphereK * per_f * kTroposphereGradient * per_m * 1000.0;
                const double baroclinic = std::clamp(shear, -kMaxShear, kMaxShear);
                shear_[index(k, i)] = p.thermal_wind * baroclinic;
                // The storms grow on that shear, whatever thermal_wind draws,
                // but only past the Hadley cells, whose sinking air they do
                // not reach: the subtropics keep their deserts.
                storm_ascent_.sample(k, i) = p.storm_ascent_mm_s * 1e-3 * std::abs(baroclinic) *
                                                 storm_track_share(std::abs(lat - equator), hadley);
            }
            // Flow across the edges, divergence and the forced ascent.
            std::fill(divergence.begin(), divergence.end(), 0.0);
            for (std::size_t e = 0; e < edges.size(); ++e) {
                const SurfaceMesh::Edge& ed = edges[e];
                const double u = 0.5 * dot(wind_.sample(k, ed.a) + wind_.sample(k, ed.b), ed.direction);
                const std::size_t at = static_cast<std::size_t>(k) * edges.size() + e;
                edge_wind.vapor[at] = static_cast<float>(u);
                edge_wind.cloud[at] = static_cast<float>(
                    0.5 * dot(cloud_wind_sample(k, ed.a) + cloud_wind_sample(k, ed.b), ed.direction));
                divergence[ed.a] += u * ed.length;
                divergence[ed.b] -= u * ed.length;
            }
            for (std::size_t i = 0; i < n; ++i) {
                ascent_.sample(k, i) = -divergence[i] / mesh.area(i) * p.boundary_layer_km * 1000.0 +
                                       dot(wind_.sample(k, i), height_gradient[i]);
            }
        }
    });
    return edge_wind;
}

}  // namespace sphorex::climate
