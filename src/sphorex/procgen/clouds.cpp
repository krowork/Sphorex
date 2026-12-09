#include "sphorex/procgen/clouds.hpp"
#include "detail.hpp"
#include "parallel.hpp"

#include "sphorex/grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>

namespace sphorex::procgen {

namespace {

constexpr std::uint64_t kCloudStream = 0xC10D5ull;
constexpr int kQuantileSamples = 4096;
/// Longest step when following the wind back (hours): a fraction of a cell
/// of the default climate mesh.
constexpr double kTraceStepHours = 2.0;

constexpr detail::Require require{"clouds"};

/// Uniform in [-1, 1) from a hash.
double unit(std::uint64_t h) { return static_cast<double>(h >> 11) * 0x1.0p-52 - 1.0; }

/// A vector with components uniform in [-1, 1), advancing the hash state.
Vec3 random_vector(std::uint64_t& h) {
    const double x = unit(h = mix64(h));
    const double y = unit(h = mix64(h));
    const double z = unit(h = mix64(h));
    return {x, y, z};
}

/// Weights (summing to 1) of the vertices of the cell `t` at a direction in
/// it: linear along the sphere's chords, and on an edge only of its two ends,
/// so a field of the vertices is continuous from cell to cell.
std::array<double, 3> vertex_weights(const Vec3& dir, const SphericalTri& t) {
    std::array<double, 3> w{std::max(0.0, dot(dir, cross(t.b, t.c))), std::max(0.0, dot(dir, cross(t.c, t.a))),
                            std::max(0.0, dot(dir, cross(t.a, t.b)))};
    const double sum = w[0] + w[1] + w[2];
    for (double& x : w) x /= sum;
    return w;
}

}  // namespace

CloudField::CloudField(std::shared_ptr<const ClimateMap> climate, std::shared_ptr<const Precipitation> precipitation,
                       const CloudParams& params, std::uint64_t seed)
    : climate_(std::move(climate)), precipitation_(std::move(precipitation)), params_(params),
      seed_(derive_seed(seed, kCloudStream)), noise_(seed_) {
    require(climate_ != nullptr && precipitation_ != nullptr, "no climate or precipitation");
    require(climate_->cell_count() == precipitation_->cell_count(), "the precipitation is not on the climate's mesh");
    require(params.scale_km > 0.0, "scale_km must be positive");
    require(params.octaves >= 1 && params.octaves <= 12, "octaves must be in [1, 12]");
    require(params.lifetime_hours > 0.0, "lifetime_hours must be positive");
    require(params.softness > 0.0 && params.softness <= 1.0, "softness must be in (0, 1]");
    require(params.water_content_g_m3 > 0.0, "water_content_g_m3 must be positive");
    require(params.tropopause_km > 0.0, "tropopause_km must be positive");

    const double radius_km = precipitation_->params().planet_radius_km;
    radius_m_ = radius_km * 1000.0;
    frequency_ = radius_km / params.scale_km;
    find_vertices();

    // Distribution of the pattern: random points at random weather times.
    quantile_.resize(kQuantileSamples);
    std::uint64_t h = mix64(seed_ ^ 0x5EEDull);
    for (int s = 0; s < kQuantileSamples; ++s) {
        Vec3 dir;
        do {
            dir = random_vector(h);
        } while (dir.length_squared() > 1.0 || dir.length_squared() < 1e-6);
        const double weather = 100.0 * (0.5 + 0.5 * unit(h = mix64(h)));
        quantile_[static_cast<std::size_t>(s)] = pattern({dir.normalized(), dir.normalized()}, weather);
    }
    std::sort(quantile_.begin(), quantile_.end());
    spread_ = std::max(1e-6, 0.5 * (threshold(0.16) - threshold(0.84)));
}

void CloudField::find_vertices() {
    // Every corner of every cell, joined with the corners it meets across the
    // cell's edges: the corners left standing for a group are the vertices.
    const SurfaceMesh& mesh = climate_->mesh();
    const std::size_t n = mesh.size();
    auto corner = [&](std::size_t i, std::size_t v) {
        const SphericalTri& t = mesh.tri(i);
        return v == 0 ? t.a : v == 1 ? t.b : t.c;
    };
    std::vector<std::size_t> parent(3 * n);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    auto root = [&](std::size_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t e = 0; e < 3; ++e) {
            const std::size_t other = mesh.neighbors(i)[e];
            for (std::size_t v = 0; v < 3; ++v) {
                if (v == e) continue;  // opposite the edge
                std::size_t same = 0;
                for (std::size_t u = 1; u < 3; ++u) {
                    if ((corner(other, u) - corner(i, v)).length_squared() <
                        (corner(other, same) - corner(i, v)).length_squared()) {
                        same = u;
                    }
                }
                const std::size_t a = root(3 * i + v);
                const std::size_t b = root(3 * other + same);
                parent[std::max(a, b)] = std::min(a, b);
            }
        }
    }
    cell_vertices_.resize(n);
    for (std::size_t x = 0; x < 3 * n; ++x) {
        const std::size_t r = root(x);  // r ≤ x: numbered already unless it is x
        if (r == x) {
            cell_vertices_[x / 3][x % 3] = static_cast<std::uint32_t>(vertices_.size());
            vertices_.push_back(corner(x / 3, x % 3).normalized());
        } else {
            cell_vertices_[x / 3][x % 3] = cell_vertices_[r / 3][r % 3];
        }
    }
    vertex_area_.assign(vertices_.size(), 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (const std::uint32_t v : cell_vertices_[i]) vertex_area_[v] += mesh.area(i);
    }
}

template <class T>
std::vector<T> CloudField::at_vertices(const std::vector<T>& per_cell) const {
    const SurfaceMesh& mesh = climate_->mesh();
    std::vector<T> out(vertices_.size());
    for (std::size_t i = 0; i < per_cell.size(); ++i) {
        for (const std::uint32_t v : cell_vertices_[i]) out[v] += per_cell[i] * (mesh.area(i) / vertex_area_[v]);
    }
    return out;
}

CloudField::Probe CloudField::probe(const Vec3& dir_in) const {
    Probe pr;
    pr.dir = dir_in.normalized();
    const CellId id = locate_surface(pr.dir, climate_->mesh_depth());
    const std::size_t i = surface_index(id);  // the mesh's cells are surface_cells(mesh_depth())
    pr.vertex = cell_vertices_[i];
    pr.weight = vertex_weights(pr.dir, climate_->mesh().tri(i));
    return pr;
}

CloudField::Frame CloudField::frame(double t_days, double weather_days) const {
    Frame f;
    f.t_days = t_days;
    f.weather_days = weather_days;
    f.cover = at_vertices(precipitation_->cloud_cover_field(t_days));
    f.rain = at_vertices(precipitation_->precipitation_field(t_days));
    f.wind = at_vertices(precipitation_->cloud_wind_field(t_days));
    f.cloud_water = at_vertices(precipitation_->cloud_water_field(t_days));
    f.humidity = at_vertices(precipitation_->humidity_field(t_days));
    f.origin = trace_origins(t_days, weather_days);
    return f;
}

std::array<double, 2> CloudField::ages(double weather_days) const {
    const double x = weather_days * 24.0 / params_.lifetime_hours;
    const double y = x + 0.5;
    return {x - std::floor(x), y - std::floor(y)};
}

std::vector<CloudField::Origins> CloudField::trace_origins(double t_days, double weather_days) const {
    const SurfaceMesh& mesh = climate_->mesh();
    // One path back in time per vertex: it passes the birth of the younger
    // pattern on its way to that of the older one.
    const std::array<double, 2> age = ages(weather_days);
    const std::size_t young = age[0] <= age[1] ? 0 : 1;
    struct Step {
        double seconds = 0.0;
        std::vector<Vec3> wind;  ///< per vertex, at the middle of the step
    };
    std::vector<Step> steps;
    double back_hours = 0.0;
    auto add_steps = [&](double until_hours) {
        const double span = until_hours - back_hours;
        const int count = static_cast<int>(std::ceil(span / kTraceStepHours));
        for (int s = 0; s < count; ++s) {
            const double middle = back_hours + (s + 0.5) * span / count;
            steps.push_back({span / count * 3600.0,
                             at_vertices(precipitation_->cloud_wind_field(t_days - middle / 24.0))});
        }
        back_hours = until_hours;
    };
    add_steps(age[young] * params_.lifetime_hours);
    const std::size_t young_steps = steps.size();
    add_steps(age[1 - young] * params_.lifetime_hours);

    auto wind_at = [&](const Vec3& dir, const std::vector<Vec3>& wind) {
        const std::size_t i = surface_index(locate_surface(dir, climate_->mesh_depth()));
        const std::array<double, 3> w = vertex_weights(dir, mesh.tri(i));
        const std::array<std::uint32_t, 3>& v = cell_vertices_[i];
        return wind[v[0]] * w[0] + wind[v[1]] * w[1] + wind[v[2]] * w[2];
    };
    std::vector<Origins> out(vertices_.size());
    detail::in_parallel(vertices_.size(), [&](const detail::Part& part) {
        for (std::size_t v = part.first(); v < part.last(); ++v) {
            Vec3 at = vertices_[v];
            out[v][young] = at;
            for (std::size_t s = 0; s < steps.size(); ++s) {
                // Midpoint rule.
                const double reach = steps[s].seconds / radius_m_;
                const Vec3 half = (at - wind_at(at, steps[s].wind) * (0.5 * reach)).normalized();
                at = (at - wind_at(half, steps[s].wind) * reach).normalized();
                if (s + 1 == young_steps) out[v][young] = at;
            }
            out[v][1 - young] = at;
        }
    });
    return out;
}

CloudField::Origins CloudField::origins(const Probe& pr, const Frame& f) const {
    Origins out;
    for (std::size_t j = 0; j < 2; ++j) {
        Vec3 at;
        for (std::size_t v = 0; v < 3; ++v) at += f.origin[pr.vertex[v]][j] * pr.weight[v];
        out[j] = at.normalized();
    }
    return out;
}

double CloudField::pattern(const Origins& origins, double weather_days) const {
    const double x = weather_days * 24.0 / params_.lifetime_hours;
    const std::array<double, 2> age = ages(weather_days);
    double sum = 0.0;
    double sum_w2 = 0.0;
    for (int j = 0; j < 2; ++j) {
        const auto at = static_cast<std::size_t>(j);
        const double cycle = std::floor(x + 0.5 * j);
        const double weight = 1.0 - std::abs(2.0 * age[at] - 1.0);
        if (weight <= 0.0) continue;
        // Each pattern elsewhere in the noise.
        std::uint64_t h = mix64(seed_ ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(cycle) * 2 + j));
        const Vec3 offset = random_vector(h) * 500.0;
        sum += weight * noise_.fbm(origins[at] * frequency_ + offset, params_.octaves);
        sum_w2 += weight * weight;
    }
    return sum_w2 > 0.0 ? sum / std::sqrt(sum_w2) : 0.0;
}

double CloudField::threshold(double cover) const {
    if (quantile_.empty()) return 0.0;
    if (cover <= 0.0) return std::numeric_limits<double>::infinity();
    if (cover >= 1.0) return -std::numeric_limits<double>::infinity();
    const double x = (1.0 - cover) * static_cast<double>(quantile_.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(x), quantile_.size() - 2);
    const double w = x - static_cast<double>(i);
    return (1.0 - w) * quantile_[i] + w * quantile_[i + 1];
}

CloudField::Sample CloudField::sample(const Probe& pr, const Frame& f) const {
    Sample s;
    Vec3 wind;
    for (std::size_t e = 0; e < 3; ++e) {
        const std::size_t i = pr.vertex[e];
        s.cell_cover += pr.weight[e] * f.cover[i];
        s.rain_mm_day += pr.weight[e] * f.rain[i];
        s.cloud_water_mm += pr.weight[e] * f.cloud_water[i];
        s.humidity += pr.weight[e] * f.humidity[i];
        wind += f.wind[i] * pr.weight[e];
    }
    s.wind = wind - pr.dir * dot(wind, pr.dir);
    if (s.cell_cover <= 1e-4) return s;
    const double thr = threshold(s.cell_cover);
    const double soft = params_.softness * spread_;
    const double n = pattern(origins(pr, f), f.weather_days);
    if (std::isinf(thr)) {
        s.cover = thr < 0.0 ? 1.0 : 0.0;
    } else {
        s.cover = detail::smoothstep(thr - soft, thr + soft, n);
    }
    return s;
}

double CloudField::cloud_base_km(const Sample& sample) const {
    // The gap to the dew point, from W*(T) = W0·exp(a·T): W = W*(T_dew).
    const double a = precipitation_->params().vapor_per_k;
    if (a <= 0.0) return 0.0;  // saturation does not change with the temperature
    const double humidity = std::clamp(sample.humidity, 0.01, 1.0);
    return kCondensationKmPerK * (-std::log(humidity) / a);
}

double CloudField::cloud_depth_km(const Sample& sample) const {
    // The water of the sky gathered under the share of it the clouds cover.
    const double in_cloud_mm = std::max(0.0, sample.cloud_water_mm) / std::max(sample.cell_cover, 0.05);
    return std::clamp(sample.cover, 0.0, 1.0) * in_cloud_mm / params_.water_content_g_m3;
}

double CloudField::cover(const Vec3& dir, double t_days) const {
    return sample(probe(dir), frame(t_days)).cover;
}

}  // namespace sphorex::procgen
