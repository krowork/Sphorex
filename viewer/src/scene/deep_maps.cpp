#include "scene/deep_maps.hpp"

#include "scene/deep_camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace sphorex::viewer {

namespace {

/// A colour at a place of a scale (0 to 1).
struct Stop {
    double at;
    Rgb colour;
};

// clang-format off
// From cold violet and blue through the pale green of 10 °C to hot red.
constexpr Stop kTemperature[] = {
    {0.0, {70, 20, 120}}, {0.19, {40, 70, 200}}, {0.375, {70, 160, 235}}, {0.5, {170, 230, 245}},
    {0.625, {120, 205, 110}}, {0.75, {245, 225, 80}}, {0.875, {245, 135, 40}}, {1.0, {185, 25, 35}}};
// From the deserts' tan through green to the wet tropics' deep blue and violet.
constexpr Stop kRain[] = {
    {0.0, {175, 135, 80}}, {0.18, {225, 210, 145}}, {0.35, {140, 200, 110}}, {0.55, {50, 160, 170}},
    {0.78, {35, 75, 200}}, {1.0, {120, 40, 175}}};
// From a clear sky's dark blue to overcast white.
constexpr Stop kClouds[] = {{0.0, {15, 35, 85}}, {0.5, {110, 130, 165}}, {1.0, {250, 250, 255}}};
// From calm blue to strong winds' red.
constexpr Stop kWind[] = {
    {0.0, {35, 45, 125}}, {0.25, {40, 120, 185}}, {0.5, {55, 180, 140}}, {0.75, {235, 210, 80}},
    {1.0, {220, 75, 50}}};
// From still dark blue to the fast cores' orange.
constexpr Stop kCurrents[] = {
    {0.0, {10, 30, 85}}, {0.3, {25, 95, 175}}, {0.6, {40, 185, 205}}, {0.85, {240, 230, 125}},
    {1.0, {245, 125, 60}}};
// clang-format on

Rgb blend(std::span<const Stop> stops, double at) {
    at = std::clamp(at, 0.0, 1.0);
    for (std::size_t k = 1; k < stops.size(); ++k) {
        if (at > stops[k].at) continue;
        const Stop& a = stops[k - 1];
        const Stop& b = stops[k];
        const double s = (at - a.at) / std::max(1e-9, b.at - a.at);
        const auto mix = [s](std::uint8_t x, std::uint8_t y) {
            return static_cast<std::uint8_t>(std::lround(x + (y - x) * s));
        };
        return {mix(a.colour.r, b.colour.r), mix(a.colour.g, b.colour.g), mix(a.colour.b, b.colour.b)};
    }
    return stops.back().colour;
}

std::span<const Stop> stops_of(ClimateLayer layer) {
    switch (layer) {
        case ClimateLayer::Temperature: return kTemperature;
        case ClimateLayer::Rain: return kRain;
        case ClimateLayer::Clouds: return kClouds;
        case ClimateLayer::Wind: return kWind;
        case ClimateLayer::Currents: return kCurrents;
        case ClimateLayer::None: break;
    }
    return kClouds;
}

constexpr const char* kNames[kClimateLayerCount] = {"off", "temperature", "rain", "clouds", "wind", "currents"};

/// How opaque each layer is drawn over the planet.
double layer_opacity(ClimateLayer layer) {
    switch (layer) {
        case ClimateLayer::Wind: return 0.68;
        case ClimateLayer::Currents: return 0.7;
        default: return 0.72;
    }
}

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The share of the sea at which the currents' map fades in, and where its
/// tracers are spawned and die.
constexpr double kSeaLand = 0.25, kLandLand = 0.55;

/// Builds the triangles within a cell of kSplit² as indices of its points,
/// row by row from its first edge.
std::vector<std::array<std::uint8_t, 3>> make_cell_triangles() {
    constexpr int n = ClimateMaps::kSplit;
    const auto at = [](int u, int v) {
        int offset = 0;
        for (int k = 0; k < v; ++k) offset += n - k + 1;
        return static_cast<std::uint8_t>(offset + u);
    };
    std::vector<std::array<std::uint8_t, 3>> out;
    for (int v = 0; v < n; ++v) {
        for (int u = 0; u < n - v; ++u) {
            out.push_back({at(u, v), at(u + 1, v), at(u, v + 1)});
            if (u + 1 < n - v) out.push_back({at(u + 1, v), at(u + 1, v + 1), at(u, v + 1)});
        }
    }
    return out;
}

template <class T>
std::vector<T> as_vector(const VertexField<T>& field) {
    return {field.begin(), field.end()};
}

}  // namespace

std::optional<ClimateLayer> layer_named(std::string_view name) {
    for (int i = 0; i < kClimateLayerCount; ++i) {
        if (name == kNames[i]) return static_cast<ClimateLayer>(i);
    }
    return std::nullopt;
}

const char* layer_name(ClimateLayer layer) { return kNames[static_cast<int>(layer)]; }

const char* layer_title(ClimateLayer layer) {
    switch (layer) {
        case ClimateLayer::Temperature: return "Air temperature";
        case ClimateLayer::Rain: return "Rain and snow";
        case ClimateLayer::Clouds: return "Cloud cover";
        case ClimateLayer::Wind: return "Wind near the ground";
        case ClimateLayer::Currents: return "Surface currents of the sea";
        case ClimateLayer::None: break;
    }
    return "";
}

ClimateLayer next_layer(ClimateLayer layer) {
    return static_cast<ClimateLayer>((static_cast<int>(layer) + 1) % kClimateLayerCount);
}

bool has_flow(ClimateLayer layer) { return layer == ClimateLayer::Wind || layer == ClimateLayer::Currents; }

double LayerScale::position(double value) const {
    const double s = std::clamp((value - least) / (most - least), 0.0, 1.0);
    return root ? std::sqrt(s) : s;
}

double LayerScale::value_at(double position) const {
    const double p = std::clamp(position, 0.0, 1.0);
    return least + (most - least) * (root ? p * p : p);
}

LayerScale layer_scale(ClimateLayer layer) {
    switch (layer) {
        case ClimateLayer::Temperature: return {-40.0, 40.0, "C", false};
        case ClimateLayer::Rain: return {0.0, 16.0, "mm/day", true};
        case ClimateLayer::Clouds: return {0.0, 100.0, "%", false};
        case ClimateLayer::Wind: return {0.0, 12.0, "m/s", false};
        case ClimateLayer::Currents: return {0.0, 0.02, "m/s", false};
        case ClimateLayer::None: break;
    }
    return {};
}

Rgb layer_colour(ClimateLayer layer, double value) {
    return blend(stops_of(layer), layer_scale(layer).position(value));
}

std::optional<ScreenPoint> project(const DeepCamera& camera, const Vec3& point, double aspect) {
    const DeepCamera::Frame f = camera.frame();
    const Vec3 d = point - camera.eye;
    const double z = dot(d, f.ahead);
    if (z <= 0.0) return std::nullopt;
    const double half = std::tan(0.5 * camera.fovy);
    return ScreenPoint{dot(d, f.right) / (z * half * aspect), dot(d, f.up) / (z * half)};
}

std::span<const std::array<std::uint8_t, 3>> ClimateMaps::cell_triangles() {
    static const std::vector<std::array<std::uint8_t, 3>> triangles = make_cell_triangles();
    return triangles;
}

ClimateMaps::ClimateMaps(climate::SurfaceClimate climate, std::uint64_t seed)
    : climate_(std::move(climate)), random_(seed ^ 0x6d61707300ULL) {
    const SurfaceMesh& mesh = climate_.map().mesh();
    cells_ = mesh.size();
    radius_m_ = climate_.map().planet_radius_km() * 1000.0;
    const std::vector<Vec3>& vertices = mesh.vertices();
    points_.reserve(cells_ * kCellPoints);
    weights_.reserve(cells_ * kCellPoints);
    for (std::size_t i = 0; i < cells_; ++i) {
        const std::array<std::uint32_t, 3>& v = mesh.cell_vertices(i);
        for (int row = 0; row <= kSplit; ++row) {
            for (int u = 0; u <= kSplit - row; ++u) {
                const std::array<double, 3> w{static_cast<double>(kSplit - u - row) / kSplit,
                                              static_cast<double>(u) / kSplit, static_cast<double>(row) / kSplit};
                points_.push_back((vertices[v[0]] * w[0] + vertices[v[1]] * w[1] + vertices[v[2]] * w[2]).normalized());
                weights_.push_back({v, w});
            }
        }
    }
    std::vector<double> land(cells_);
    for (std::size_t i = 0; i < cells_; ++i) land[i] = climate_.map().land_fraction(MeshCellIndex{i});
    land_ = as_vector(mesh.at_vertices(land));
    colours_.resize(points_.size());
    opacity_.resize(points_.size());
}

void ClimateMaps::set_layer(ClimateLayer layer) {
    if (layer == layer_) return;
    layer_ = layer;
    tracers_.clear();
    warm_ = false;
    unstepped_ = 0.0;
}

template <class T>
T ClimateMaps::at_vertices(const std::vector<T>& per_vertex, const Vec3& dir) const {
    const SurfaceMesh& mesh = climate_.map().mesh();
    const std::size_t cell = mesh.cell_at(dir);
    const std::array<double, 3> w = mesh.vertex_weights(cell, dir);
    const std::array<std::uint32_t, 3>& v = mesh.cell_vertices(cell);
    return per_vertex[v[0]] * w[0] + per_vertex[v[1]] * w[1] + per_vertex[v[2]] * w[2];
}

double ClimateMaps::value_at(const Vec3& dir) const { return value_.empty() ? 0.0 : at_vertices(value_, dir); }

Vec3 ClimateMaps::flow_at(const Vec3& dir) const {
    if (flow_.empty()) return {};
    const Vec3 v = at_vertices(flow_, dir);
    return v - dir * dot(v, dir);
}

double ClimateMaps::land_at(const Vec3& dir) const { return at_vertices(land_, dir); }

void ClimateMaps::take_fields(double t_days) {
    const SurfaceMesh& mesh = climate_.map().mesh();
    const climate::ClimateMap& map = climate_.map();
    const climate::Precipitation& precip = climate_.precipitation();
    std::vector<double> per_cell(cells_, 0.0);
    std::vector<Vec3> flow(cells_);
    for (std::size_t i = 0; i < cells_; ++i) {
        switch (layer_) {
            case ClimateLayer::Temperature: per_cell[i] = map.cell_temperature(t_days, MeshCellIndex{i}); break;
            case ClimateLayer::Rain: per_cell[i] = precip.precipitation().at(t_days, i); break;
            case ClimateLayer::Clouds: per_cell[i] = 100.0 * precip.cloud_cover().at(t_days, i); break;
            case ClimateLayer::Wind: flow[i] = precip.wind().at(t_days, i); break;
            case ClimateLayer::Currents: flow[i] = map.ocean_current(MeshCellIndex{i}); break;
            case ClimateLayer::None: break;
        }
    }
    if (has_flow(layer_)) {
        flow_ = as_vector(mesh.at_vertices(flow));
        value_.resize(flow_.size());
        const std::vector<Vec3>& vertices = mesh.vertices();
        for (std::size_t v = 0; v < flow_.size(); ++v) {
            flow_[v] -= vertices[v] * dot(flow_[v], vertices[v]);  // tangent there
            value_[v] = flow_[v].length();
        }
    } else {
        flow_.clear();
        value_ = as_vector(mesh.at_vertices(per_cell));
    }
    colour_points();
}

void ClimateMaps::colour_points() {
    const double opaque = layer_opacity(layer_);
    for (std::size_t p = 0; p < points_.size(); ++p) {
        const PointWeights& pw = weights_[p];
        double value = 0.0, land = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            value += value_[pw.vertex[k]] * pw.weight[k];
            land += land_[pw.vertex[k]] * pw.weight[k];
        }
        colours_[p] = layer_colour(layer_, value);
        const double sea = layer_ == ClimateLayer::Currents ? 1.0 - smoothstep(kSeaLand, kLandLand, land) : 1.0;
        opacity_[p] = static_cast<float>(opaque * sea);
    }
}

void ClimateMaps::update(double t_days) {
    if (layer_ == ClimateLayer::None) return;
    if (layer_ == taken_layer_ && std::abs(t_days - taken_at_) < kRefreshDays) return;
    take_fields(t_days);
    taken_layer_ = layer_;
    taken_at_ = t_days;
    if (has_flow(layer_) && !warm_) {
        warm_ = true;
        tracers_.assign(layer_ == ClimateLayer::Wind ? kWindTracers : kCurrentTracers, Tracer{});
        for (Tracer& tracer : tracers_) spawn(tracer, true);
        for (int k = 0; k < Tracer::kTrail; ++k) step_tracers();
    }
}

void ClimateMaps::spawn(Tracer& tracer, bool anywhere_in_life) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    Vec3 dir;
    for (int tries = 0; tries < 30; ++tries) {
        const double z = 2.0 * unit(random_) - 1.0;
        const double phi = 2.0 * std::numbers::pi * unit(random_);
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        dir = {r * std::cos(phi), r * std::sin(phi), z};
        if (layer_ != ClimateLayer::Currents || land_at(dir) < kSeaLand) break;
    }
    tracer.trail[0] = dir;
    tracer.length = 1;
    tracer.life = 1.5 + 2.5 * unit(random_);
    tracer.age = anywhere_in_life ? tracer.life * unit(random_) : 0.0;
    tracer.speed = flow_at(dir).length();
}

void ClimateMaps::step_tracers() {
    const double scale = layer_ == ClimateLayer::Wind ? kWindTimeScale : kCurrentTimeScale;
    const double per_metre = scale * kStepS / radius_m_;  // radians a step per m/s
    for (Tracer& tracer : tracers_) {
        tracer.age += kStepS;
        const Vec3 at = tracer.trail[0];
        const Vec3 flow = flow_at(at);
        const Vec3 next = (at + flow * per_metre).normalized();
        if (tracer.age > tracer.life ||
            (layer_ == ClimateLayer::Currents && land_at(next) > kLandLand)) {
            spawn(tracer, false);
            continue;
        }
        std::shift_right(tracer.trail.begin(), tracer.trail.end(), 1);
        tracer.trail[0] = next;
        tracer.length = std::min(tracer.length + 1, Tracer::kTrail);
        tracer.speed = flow.length();
    }
}

void ClimateMaps::advance(double seconds) {
    if (!has_flow(layer_) || !warm_) return;
    unstepped_ += std::max(0.0, seconds);
    // A slow frame does not make the tracers jump: at most a trail's steps.
    int steps = 0;
    while (unstepped_ >= kStepS && steps < Tracer::kTrail) {
        unstepped_ -= kStepS;
        step_tracers();
        ++steps;
    }
    if (steps == Tracer::kTrail) unstepped_ = 0.0;
}

}  // namespace sphorex::viewer
