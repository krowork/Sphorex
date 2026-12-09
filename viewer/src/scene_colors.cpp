// Sphorex viewer — cell colours and the names of the view settings.

#include "scene.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace sphorex::viewer {

namespace {

Rgba hsv(double h_deg, double s, double v) {
    const double h = std::fmod(std::fmod(h_deg, 360.0) + 360.0, 360.0) / 60.0;
    const double c = v * s;
    const double x = c * (1.0 - std::abs(std::fmod(h, 2.0) - 1.0));
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
        case 0: r = c; g = x; break;
        case 1: r = x; g = c; break;
        case 2: g = c; b = x; break;
        case 3: g = x; b = c; break;
        case 4: r = x; b = c; break;
        default: r = c; b = x; break;
    }
    const double m = v - c;
    auto to8 = [](double f) { return static_cast<std::uint8_t>(std::clamp(f, 0.0, 1.0) * 255.0 + 0.5); };
    return {to8(r + m), to8(g + m), to8(b + m), 255};
}

std::uint64_t mix64(std::uint64_t x) {
    // SplitMix64 finaliser: good bit diffusion for a stable per-cell colour.
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

double octant_hue(int octant) { return 45.0 * octant + 10.0; }

Rgba mix(Rgba a, Rgba b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto m = [t](std::uint8_t x, std::uint8_t y) {
        return static_cast<std::uint8_t>(std::lround(x + (y - x) * t));
    };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}

/// Piecewise-linear colour ramp over (value, colour) stops sorted by value.
Rgba ramp(double v, std::initializer_list<std::pair<double, Rgba>> stops) {
    const auto* prev = stops.begin();
    if (v <= prev->first) return prev->second;
    for (const auto* it = stops.begin() + 1; it != stops.end(); ++it) {
        if (v <= it->first) return mix(prev->second, it->second, (v - prev->first) / (it->first - prev->first));
        prev = it;
    }
    return prev->second;
}

Rgba plate_color(int plate, procgen::CrustType crust) {
    const double hue = std::fmod(137.508 * plate, 360.0);
    return crust == procgen::CrustType::Continental ? hsv(hue, 0.55, 0.95) : hsv(hue, 0.65, 0.6);
}

}  // namespace

const char* to_string(ColorMode mode) {
    switch (mode) {
        case ColorMode::Octant: return "octant";
        case ColorMode::BaseTriangle: return "base triangle";
        case ColorMode::Kite: return "kites (shared hypotenuse)";
        case ColorMode::Pair: return "pairs (shared leg C-M)";
        case ColorMode::Shell: return "radial shell";
        case ColorMode::Bisection: return "last bisection bit";
        case ColorMode::Random: return "random per cell";
        case ColorMode::Terrain: return "planet: terrain";
        case ColorMode::Elevation: return "planet: elevation";
        case ColorMode::Plate: return "planet: plates";
        case ColorMode::Crust: return "planet: crust type";
        case ColorMode::Boundary: return "planet: plate boundaries";
        case ColorMode::Temperature: return "climate: temperature";
        case ColorMode::Ice: return "climate: ice and snow";
        case ColorMode::Rain: return "climate: precipitation now";
        case ColorMode::RainYear: return "climate: precipitation per year";
    }
    return "?";
}

const char* to_string(HemisphereCut cut) {
    switch (cut) {
        case HemisphereCut::None: return "none";
        case HemisphereCut::PositiveX: return "hide x>0";
        case HemisphereCut::PositiveY: return "hide y>0";
        case HemisphereCut::PositiveZ: return "hide z>0";
    }
    return "?";
}

const char* to_string(RadialMode mode) {
    return mode == RadialMode::Linear ? "linear" : "constant volume";
}

int kite_index(CellId id) {
    return id.octant() * 3 + kMajorAxis[static_cast<std::size_t>(id.base_triangle())];
}

int pair_index(CellId id) { return id.octant() * 3 + id.base_triangle() / 2; }

Rgba cell_color(CellId id, ColorMode mode, std::uint32_t num_shells) {
    const int oct = id.octant();
    const int t = id.base_triangle();
    switch (mode) {
        case ColorMode::Octant:
            return hsv(octant_hue(oct), 0.55, 0.95);
        case ColorMode::BaseTriangle:
            // Neighbouring triangles alternate in value so all 48 are distinct.
            return hsv(octant_hue(oct) + 6.0 * t, 0.35 + 0.08 * t, (t % 2) ? 0.70 : 0.98);
        case ColorMode::Kite: {
            const int k = kite_index(id) % 3;
            return hsv(octant_hue(oct) + 15.0 * k, 0.75 - 0.2 * k, 0.65 + 0.15 * k);
        }
        case ColorMode::Pair: {
            const int k = pair_index(id) % 3;
            return hsv(octant_hue(oct) + 15.0 * k, 0.75 - 0.2 * k, 0.65 + 0.15 * k);
        }
        case ColorMode::Shell: {
            const double f = num_shells > 1
                                 ? static_cast<double>(id.shell()) / static_cast<double>(num_shells - 1)
                                 : 1.0;
            return hsv(260.0 - 220.0 * f, 0.65, 0.55 + 0.45 * f);
        }
        case ColorMode::Bisection: {
            const int bit = id.depth() > 0 ? static_cast<int>(id.path() & 1u) : (t & 1);
            return hsv(octant_hue(oct), 0.5, bit ? 0.55 : 0.98);
        }
        case ColorMode::Random:
        case ColorMode::Terrain:
        case ColorMode::Elevation:
        case ColorMode::Plate:
        case ColorMode::Crust:
        case ColorMode::Boundary:
        case ColorMode::Temperature:
        case ColorMode::Ice:
        case ColorMode::Rain:
        case ColorMode::RainYear: {
            const std::uint64_t h = mix64(id.raw());
            return hsv(static_cast<double>(h % 360), 0.45 + 0.4 * static_cast<double>((h >> 16) % 100) / 100.0,
                       0.65 + 0.35 * static_cast<double>((h >> 32) % 100) / 100.0);
        }
    }
    return {};
}

Rgba planet_cell_color(const procgen::VoxelPlanet& planet, const procgen::Column& column, std::uint32_t shell,
                       ColorMode mode) {
    using procgen::Material;
    const Material material = column.material(shell);
    const bool water = material == Material::Water;
    const auto [ri, ro] = planet.grid().layers().shell_interval(shell);
    const double elevation = planet.elevation_of(0.5 * (ri + ro));
    const double sea = planet.sea_level_km();
    const procgen::TerrainSample& t = column.terrain;
    constexpr Rgba kWater{40, 110, 200, 255};

    switch (mode) {
        case ColorMode::Terrain: {
            if (water) {
                const double depth = sea - t.elevation_km;
                return ramp(depth, {{0.0, {95, 190, 225, 255}}, {1.0, {45, 120, 200, 255}},
                                    {4.5, {22, 55, 140, 255}}, {9.0, {8, 18, 60, 255}}});
            }
            const double h = elevation - sea;
            if (h < 0.0) {  // sea floor (visible with the water hidden)
                return ramp(-h, {{0.0, {200, 185, 140, 255}}, {2.0, {130, 125, 115, 255}},
                                 {6.0, {70, 70, 80, 255}}, {10.0, {40, 40, 55, 255}}});
            }
            return ramp(h, {{0.0, {80, 150, 70, 255}}, {1.0, {120, 160, 80, 255}}, {2.5, {170, 150, 95, 255}},
                            {4.0, {130, 100, 75, 255}}, {5.0, {165, 160, 155, 255}}, {6.0, {245, 245, 250, 255}}});
        }
        case ColorMode::Elevation: {
            if (water) return mix(kWater, {255, 255, 255, 255}, 0.25);
            const double f = (elevation - planet.min_elevation_km()) /
                             (planet.max_elevation_km() - planet.min_elevation_km());
            return hsv(250.0 * (1.0 - f), 0.7, 0.55 + 0.45 * f);
        }
        case ColorMode::Plate: {
            const Rgba c = plate_color(t.plate, t.crust);
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Crust: {
            const Rgba c = t.crust == procgen::CrustType::Continental ? Rgba{205, 170, 110, 255}
                                                                       : Rgba{85, 95, 120, 255};
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Boundary: {
            Rgba type{};
            switch (t.boundary) {
                case procgen::BoundaryType::Convergent: type = {235, 60, 50, 255}; break;
                case procgen::BoundaryType::Divergent: type = {60, 120, 240, 255}; break;
                case procgen::BoundaryType::Transform: type = {70, 200, 90, 255}; break;
            }
            const Rgba c = mix({150, 150, 155, 255}, type, std::exp(-t.boundary_distance_km / 400.0));
            return water ? mix(c, kWater, 0.3) : c;
        }
        default:
            return cell_color(column.surface.id.with_shell(shell), mode, planet.grid().layers().num_shells());
    }
}

Rgba rain_color(double mm_per_day, bool water, bool snow) {
    if (snow) return kSnowColor;
    if (water) return ramp(mm_per_day, {{0.0, {22, 34, 62, 255}}, {2.0, {35, 70, 125, 255}}, {8.0, {85, 145, 215, 255}}});
    return ramp(mm_per_day, {{0.0, {238, 220, 172, 255}},
                             {0.4, {220, 184, 104, 255}},
                             {1.0, {178, 190, 92, 255}},
                             {2.0, {104, 162, 76, 255}},
                             {4.0, {42, 118, 66, 255}},
                             {8.0, {16, 74, 58, 255}}});
}

Rgba river_color(double snowmelt, bool frozen) {
    if (frozen) return {214, 230, 244, 255};
    return mix(Rgba{30, 92, 190, 255}, Rgba{96, 196, 222, 255}, std::clamp(snowmelt, 0.0, 1.0));
}

std::vector<double> rain_field(const Scene& scene, ColorMode mode, double t_days) {
    if (!scene.precipitation) return {};
    if (mode == ColorMode::Rain) return scene.precipitation->precipitation_field(t_days);
    if (mode == ColorMode::RainYear) return scene.precipitation->annual_precipitation_m();
    return {};
}

Rgba climate_cell_color(const procgen::VoxelPlanet& planet, const procgen::ClimateMap& climate,
                        std::size_t column, std::uint32_t shell, double t_days, ColorMode mode,
                        std::span<const double> rain) {
    const procgen::Column& col = planet.columns()[column];
    const double temperature = climate.surface_temperature(t_days, column);
    if (mode == ColorMode::Rain || mode == ColorMode::RainYear) {
        // Separate scales for land and sea (see rain_color); falling snow is white.
        if (rain.size() != climate.cell_count()) return {128, 128, 128, 255};
        const double value = climate.column_field(column, rain);
        const double x = mode == ColorMode::Rain ? value : value * 1000.0 / 365.0;  // mm per day
        const bool water = col.material(shell) == procgen::Material::Water;
        return rain_color(x, water, mode == ColorMode::Rain && temperature < 0.0 && x > 0.1);
    }
    if (mode == ColorMode::Temperature) {
        return ramp(temperature, {{-50.0, {60, 20, 110, 255}},
                                  {-30.0, {45, 75, 195, 255}},
                                  {-10.0, {120, 180, 235, 255}},
                                  {0.0, {235, 240, 245, 255}},
                                  {10.0, {250, 215, 120, 255}},
                                  {20.0, {245, 150, 60, 255}},
                                  {30.0, {215, 60, 40, 255}},
                                  {45.0, {120, 15, 30, 255}}});
    }
    // Ice: the terrain colours under the snow, sea ice and ice sheets of the
    // moment; ice sheets are a bluer white.
    const bool water = col.material(shell) == procgen::Material::Water;
    const Rgba ground = planet_cell_color(planet, col, shell, ColorMode::Terrain);
    const bool sheet = !water && climate.land_ice_m(climate.column_cell(column)) > 0.0;
    const Rgba ice = water ? Rgba{215, 232, 245, 255} : sheet ? Rgba{222, 236, 250, 255} : Rgba{246, 248, 252, 255};
    return mix(ground, ice, climate.ice(t_days, column));
}

}  // namespace sphorex::viewer
