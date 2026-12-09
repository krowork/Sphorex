#include "sphorex/procgen/precipitation.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

constexpr double kSecondsPerDay = 86400.0;
constexpr double kEarthDayHours = 23.934;
constexpr double kDeg = kPi / 180.0;

void require(bool ok, const char* what) {
    if (!ok) throw std::invalid_argument(std::string("precipitation: ") + what);
}

double arc(const Vec3& a, const Vec3& b) { return std::acos(std::clamp(dot(a, b), -1.0, 1.0)); }

/// One edge of the mesh, shared by cells a and b.
struct Edge {
    std::uint32_t a = 0, b = 0;
    double length_m = 0.0;    ///< along the edge
    double distance_m = 0.0;  ///< between the centres
    Vec3 direction;           ///< from a's centre to b's
};

}  // namespace

Precipitation::Precipitation(const ClimateMap& m, const StarSystem& star, const PrecipitationParams& params,
                             const Precipitation* warm_start)
    : params_(params), cells_(m.cell_count()), samples_(m.samples_per_year()), year_days_(m.year_days()) {
    const PrecipitationParams& p = params_;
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

    const std::size_t n = cells_;
    const int steps = samples_;
    const double radius = p.planet_radius_km * 1000.0;

    // 1) Mesh geometry, in metres: the cells of the climate (sorted by id,
    //    as ClimateMap's), their centres and areas, and every edge once.
    const std::vector<SurfaceCell> surface = surface_cells(m.mesh_depth());
    require(surface.size() == n, "the climate mesh does not match its depth");
    std::vector<Vec3> centre(n);
    std::vector<double> area(n);
    std::vector<Edge> edges;
    edges.reserve(n * 3 / 2);
    for (std::size_t i = 0; i < n; ++i) {
        centre[i] = surface[i].tri.centroid().normalized();
        area[i] = surface[i].tri.area() * radius * radius;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const std::array<double, 3> length = surface[i].tri.edge_lengths();
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t j = m.cell_neighbors(i)[e];
            if (j <= i) continue;
            edges.push_back({static_cast<std::uint32_t>(i), j, length[e] * radius, arc(centre[i], centre[j]) * radius,
                             (centre[j] - centre[i]).normalized()});
        }
    }
    // Gradient of a cell field (Green's theorem over the cell's edges),
    // tangent to the sphere at the centre.
    auto gradient = [&](const std::vector<double>& s, std::vector<Vec3>& g) {
        g.assign(n, Vec3{});
        for (const Edge& e : edges) {
            const Vec3 step = e.direction * (e.length_m * (s[e.b] - s[e.a]) / 2.0);
            g[e.a] += step;  // outward from a
            g[e.b] += step;  // outward from b is −direction, times −(s_b − s_a)
        }
        for (std::size_t i = 0; i < n; ++i) {
            g[i] /= area[i];
            g[i] -= centre[i] * dot(g[i], centre[i]);
        }
    };

    // 2) Circulation of every snapshot.
    hadley_deg_ = std::clamp(p.hadley_edge_deg * std::sqrt(star.sidereal_day_hours() / kEarthDayHours), 15.0, 60.0);
    const double hadley = hadley_deg_ * kDeg;
    const std::size_t total = static_cast<std::size_t>(steps) * n;
    itcz_.assign(static_cast<std::size_t>(steps), 0.0);
    pressure_.assign(total, 0.0);
    ascent_.assign(total, 0.0);
    wind_.assign(total, Vec3{});
    std::vector<double> edge_wind(static_cast<std::size_t>(steps) * edges.size());

    constexpr int kBands = 36;
    const double band_width = kPi / kBands;
    std::vector<double> height(n);
    for (std::size_t i = 0; i < n; ++i) {
        height[i] = m.land_fraction(i) * (1000.0 * m.land_height_km(i) + m.land_ice_m(i));
    }
    std::vector<Vec3> height_gradient;
    gradient(height, height_gradient);
    const double sin_full = std::sin(15.0 * kDeg);
    std::vector<double> pressure(n);
    std::vector<Vec3> grad;
    std::vector<double> divergence(n);
    for (int k = 0; k < steps; ++k) {
        // Zonal mean temperature (sea level) and the thermal equator.
        std::vector<double> sum(kBands, 0.0);
        std::vector<double> weight(kBands, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            const int b = std::clamp(static_cast<int>((m.cell_latitude(i) + kPi / 2.0) / band_width), 0, kBands - 1);
            sum[static_cast<std::size_t>(b)] += m.cell_area(i) * m.sample(k, i);
            weight[static_cast<std::size_t>(b)] += m.cell_area(i);
        }
        std::vector<double> zonal(kBands);
        for (int b = 0; b < kBands; ++b) {
            if (weight[static_cast<std::size_t>(b)] > 0.0) {
                zonal[static_cast<std::size_t>(b)] = sum[static_cast<std::size_t>(b)] / weight[static_cast<std::size_t>(b)];
                continue;
            }
            // Empty band (coarse mesh at a pole): the nearest filled one.
            for (int d = 1; d < kBands; ++d) {
                const int c = b + (b < kBands / 2 ? d : -d);
                if (c >= 0 && c < kBands && weight[static_cast<std::size_t>(c)] > 0.0) {
                    zonal[static_cast<std::size_t>(b)] = sum[static_cast<std::size_t>(c)] / weight[static_cast<std::size_t>(c)];
                    break;
                }
            }
        }
        auto band_latitude = [&](double b) { return -kPi / 2.0 + (b + 0.5) * band_width; };
        auto zonal_at = [&](double latitude) {
            const double x = std::clamp((latitude + kPi / 2.0) / band_width - 0.5, 0.0, kBands - 1.0);
            const int b0 = std::min(static_cast<int>(x), kBands - 2);
            const double w = x - b0;
            return (1.0 - w) * zonal[static_cast<std::size_t>(b0)] + w * zonal[static_cast<std::size_t>(b0 + 1)];
        };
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
        const double equator = std::clamp(band_latitude(peak), -limit, limit);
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
            const double anomaly = m.sample(k, i) - zonal_at(lat);
            pressure[i] = -std::cos(6.0 * x) - p.thermal_pressure_per_k * m.land_fraction(i) * anomaly;
            pressure_[index(k, i)] = pressure[i];
        }
        // Wind: down the gradient, turned by the spin.
        gradient(pressure, grad);
        const double scale = p.wind_speed_ms * radius / 6.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double sin_lat = std::sin(m.cell_latitude(i));
            const double turn = p.max_deflection_deg * kDeg * std::min(1.0, std::abs(sin_lat) / sin_full);
            const double angle = sin_lat >= 0.0 ? -turn : turn;  // clockwise in the north
            const Vec3 v = grad[i] * -scale;
            Vec3 w = v * std::cos(angle) + cross(centre[i], v) * std::sin(angle);
            const double speed = w.length();
            if (speed > 2.0 * p.wind_speed_ms) w *= 2.0 * p.wind_speed_ms / speed;
            wind_[index(k, i)] = w;
        }
        // Flow across the edges, divergence and the forced ascent.
        std::fill(divergence.begin(), divergence.end(), 0.0);
        for (std::size_t e = 0; e < edges.size(); ++e) {
            const Edge& ed = edges[e];
            const double u = 0.5 * dot(wind_[index(k, ed.a)] + wind_[index(k, ed.b)], ed.direction);
            edge_wind[static_cast<std::size_t>(k) * edges.size() + e] = u;
            divergence[ed.a] += u * ed.length_m;
            divergence[ed.b] -= u * ed.length_m;
        }
        for (std::size_t i = 0; i < n; ++i) {
            ascent_[index(k, i)] = -divergence[i] / area[i] * p.boundary_layer_km * 1000.0 +
                                   dot(wind_[index(k, i)], height_gradient[i]);
        }
    }

    // 3) Time step: stable for the advection and mixing of every snapshot
    //    (the clouds' wind may be the faster). The exchanges within a cell
    //    are taken at their end-of-step state (implicit), so they need only
    //    be no faster than a few time steps for accuracy.
    const double sample_s = year_days_ / steps * kSecondsPerDay;
    constexpr double kSecondsPerHour = 3600.0;
    const double tau_e = p.evaporation_days * kSecondsPerDay;
    const double tau_c = p.condensation_hours * kSecondsPerHour;
    const double tau_d = p.cloud_dissipation_hours * kSecondsPerHour;
    const double tau_p = p.precipitation_hours * kSecondsPerHour;
    const double scale_h = p.moisture_scale_km * 1000.0;
    const double carry = std::max(1.0, p.cloud_wind_scale);
    double rate_max = 1.0 / std::min({tau_e, tau_c, tau_d, tau_p}) / 3.0;
    {
        std::vector<double> out(n);
        for (int k = 0; k < steps; ++k) {
            std::fill(out.begin(), out.end(), 0.0);
            for (std::size_t e = 0; e < edges.size(); ++e) {
                const Edge& ed = edges[e];
                const double u = std::abs(edge_wind[static_cast<std::size_t>(k) * edges.size() + e]);
                const double flow = carry * u * ed.length_m + p.mixing_m2_per_s * ed.length_m / ed.distance_m;
                out[ed.a] += flow;
                out[ed.b] += flow;
            }
            for (std::size_t i = 0; i < n; ++i) {
                rate_max = std::max(rate_max, out[i] / area[i]);
            }
        }
    }
    const int substeps = std::max(1, static_cast<int>(std::ceil(sample_s * rate_max / 0.5)));
    const double dt = sample_s / substeps;

    // 4) The water cycle: spin-up, then one recorded year. Vapour and
    //    cloud water are carried across the edges (upwind) and mixed; in
    //    each cell vapour evaporates in, condenses into cloud, and cloud
    //    evaporates back or rains out.
    std::vector<double> vapor(n);
    std::vector<double> cloud(n, 0.0);
    std::vector<double> soil(n, 0.5 * p.soil_capacity_mm);
    const bool warm = warm_start && warm_start->cells_ == n && !warm_start->end_vapor_.empty();
    if (warm) {
        vapor = warm_start->end_vapor_;
        cloud = warm_start->end_cloud_;
        soil = warm_start->end_soil_;
    } else {
        for (std::size_t i = 0; i < n; ++i) vapor[i] = p.condensation_humidity * saturation_mm(m.sample(0, i));
    }
    // A warm start is the end of a similar year: record the next one directly.
    const int years = warm ? 1 : p.spinup_years + 1;
    vapor_.assign(total, 0.0);
    cloud_.assign(total, 0.0);
    cover_.assign(total, 0.0);
    precip_.assign(total, 0.0);
    evap_.assign(total, 0.0);
    soil_.assign(total, 0.0);
    std::vector<double> vapor_change(n), cloud_change(n);
    std::vector<double> sat_air(n), sat_sea(n), sat_land(n), open_sea(n), uplift(n), sinking(n), t_air(n);
    const double share = 1.0 / substeps;  // of the interval, per sub-step
    for (int year = 0; year < years; ++year) {
        const bool recording = year == years - 1;
        for (int k = 0; k < steps; ++k) {
            for (std::size_t i = 0; i < n; ++i) {
                const double f = m.land_fraction(i);
                const double t_land = m.land_surface_sample(k, i);
                const double t_sea = m.sea_sample(k, i);
                t_air[i] = f * t_land + (1.0 - f) * t_sea;
                sat_air[i] = p.condensation_humidity * saturation_mm(t_air[i]);
                sat_sea[i] = saturation_mm(t_sea);
                sat_land[i] = saturation_mm(t_land);
                open_sea[i] = (1.0 - f) * (1.0 - m.sea_ice_cover(m.sea_ice_sample(k, i)));
                uplift[i] = std::max(0.0, ascent_[index(k, i)]) / scale_h;
                sinking[i] = std::max(0.0, -ascent_[index(k, i)]) / scale_h;
                if (recording) {
                    vapor_[index(k, i)] = vapor[i];
                    soil_[index(k, i)] = soil[i] / p.soil_capacity_mm;
                }
            }
            const double* u_edge = &edge_wind[static_cast<std::size_t>(k) * edges.size()];
            for (int s = 0; s < substeps; ++s) {
                std::fill(vapor_change.begin(), vapor_change.end(), 0.0);
                std::fill(cloud_change.begin(), cloud_change.end(), 0.0);
                for (std::size_t e = 0; e < edges.size(); ++e) {
                    const Edge& ed = edges[e];
                    const double u = u_edge[e];
                    const double uc = u * p.cloud_wind_scale;
                    const double mixing = p.mixing_m2_per_s * ed.length_m / ed.distance_m;
                    // From a to b: upwind carriage plus mixing.
                    const double vapor_flux =
                        u * ed.length_m * (u > 0.0 ? vapor[ed.a] : vapor[ed.b]) + mixing * (vapor[ed.a] - vapor[ed.b]);
                    const double cloud_flux =
                        uc * ed.length_m * (uc > 0.0 ? cloud[ed.a] : cloud[ed.b]) + mixing * (cloud[ed.a] - cloud[ed.b]);
                    vapor_change[ed.a] -= vapor_flux;
                    vapor_change[ed.b] += vapor_flux;
                    cloud_change[ed.a] -= cloud_flux;
                    cloud_change[ed.b] += cloud_flux;
                }
                for (std::size_t i = 0; i < n; ++i) {
                    // Each exchange is linear in the vapour or the cloud
                    // water within its regime: solve for the end-of-step
                    // state with the regimes of the start, take the fluxes
                    // at it and apply them (water is conserved exactly).
                    const double f = m.land_fraction(i);
                    const double w0 = vapor[i];
                    const double c0 = cloud[i];
                    const double wet = soil[i] / p.soil_capacity_mm;
                    const double vapor_in = vapor_change[i] / area[i];
                    double gain = vapor_in;  // independent of w
                    double loss = 0.0;       // per mm of w
                    if (w0 < sat_sea[i]) {
                        gain += open_sea[i] * sat_sea[i] / tau_e;
                        loss += open_sea[i] / tau_e;
                    }
                    if (w0 < sat_land[i]) {
                        gain += f * wet * sat_land[i] / tau_e;
                        loss += f * wet / tau_e;
                    }
                    if (w0 > sat_air[i]) {
                        gain += sat_air[i] / tau_c;
                        loss += 1.0 / tau_c;
                    }
                    loss += uplift[i];
                    const double dry0 = sat_air[i] > 0.0 ? std::max(0.0, 1.0 - w0 / sat_air[i]) : 1.0;
                    gain += c0 * (dry0 / tau_d + sinking[i]);  // dissolving cloud, at its start
                    const double w = std::max(0.0, (w0 + dt * gain) / (1.0 + dt * loss));
                    const double e_sea = open_sea[i] * std::max(0.0, sat_sea[i] - w) / tau_e;
                    const double e_land_per_land = wet * std::max(0.0, sat_land[i] - w) / tau_e;
                    const double evap = e_sea + f * e_land_per_land;
                    const double condense = std::max(0.0, w - sat_air[i]) / tau_c + w * uplift[i];
                    const double dryness = sat_air[i] > 0.0 ? std::max(0.0, 1.0 - w / sat_air[i]) : 1.0;
                    const double sink = dryness / tau_d + sinking[i];
                    const double cloud_in = cloud_change[i] / area[i] + condense;
                    const bool raining = c0 > p.autoconversion_mm;
                    const double c = std::max(0.0, (c0 + dt * (cloud_in + (raining ? p.autoconversion_mm / tau_p : 0.0))) /
                                                       (1.0 + dt * (sink + (raining ? 1.0 / tau_p : 0.0))));
                    const double dissolve = c * sink;
                    const double rain = std::max(0.0, c - p.autoconversion_mm) / tau_p;
                    vapor[i] = std::max(0.0, w0 + dt * (vapor_in + evap - condense + dissolve));
                    cloud[i] = std::max(0.0, c0 + dt * (cloud_in - dissolve - rain));
                    if (f > 0.0) soil[i] = std::clamp(soil[i] + dt * (rain - e_land_per_land), 0.0, p.soil_capacity_mm);
                    if (recording) {
                        const std::size_t at = index(k, i);
                        precip_[at] += rain * dt;
                        evap_[at] += evap * dt;
                        cloud_[at] += share * cloud[i];
                        cover_[at] += share * cloud_cover_of(cloud[i], t_air[i]);
                    }
                }
            }
        }
    }
    end_vapor_ = vapor;
    end_cloud_ = cloud;
    end_soil_ = soil;

    // 5) Rates (mm per day) and annual totals.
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
    // A year of the planet → per year.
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

double Precipitation::cloud_cover_of(double cloud_water_mm, double temperature_c) const {
    const double scale = params_.cloud_cover_mm * std::sqrt(saturation_mm(temperature_c) / saturation_mm(15.0));
    return 1.0 - std::exp(-std::max(0.0, cloud_water_mm) / scale);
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
