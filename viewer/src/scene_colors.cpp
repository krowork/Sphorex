// Sphorex Viewer — the colours of the cells, of the clouds and of the rain.

#include "scene_colors.hpp"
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

Rgba plate_color(int plate, terrain::CrustType crust) {
    const double hue = std::fmod(137.508 * plate, 360.0);
    return crust == terrain::CrustType::Continental ? hsv(hue, 0.55, 0.95) : hsv(hue, 0.65, 0.6);
}

}  // namespace

int kite_index(CellId id) {
    return id.octant() * 3 + base_triangle_axes(id.base_triangle())[0];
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
        case ColorMode::RainYear:
        case ColorMode::Biome: {
            const std::uint64_t h = mix64(id.raw());
            return hsv(static_cast<double>(h % 360), 0.45 + 0.4 * static_cast<double>((h >> 16) % 100) / 100.0,
                       0.65 + 0.35 * static_cast<double>((h >> 32) % 100) / 100.0);
        }
    }
    return {};
}

Rgba planet_cell_color(const terrain::VoxelPlanet& planet, const terrain::Column& column, std::uint32_t shell,
                       ColorMode mode) {
    using terrain::Material;
    const Material material = planet.material(column, shell);
    const bool water = material == Material::Water;
    const double elevation = planet.terrain().shell_elevation_km(shell);
    const double sea = planet.sea_level_km();
    const terrain::TerrainSample& t = column.terrain;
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
            const double f = (elevation - planet.terrain().min_elevation_km()) /
                             (planet.terrain().max_elevation_km() - planet.terrain().min_elevation_km());
            return hsv(250.0 * (1.0 - f), 0.7, 0.55 + 0.45 * f);
        }
        case ColorMode::Plate: {
            const Rgba c = plate_color(t.plate, t.crust);
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Crust: {
            const Rgba c = t.crust == terrain::CrustType::Continental ? Rgba{205, 170, 110, 255}
                                                                       : Rgba{85, 95, 120, 255};
            return water ? mix(c, kWater, 0.45) : c;
        }
        case ColorMode::Boundary: {
            Rgba type{};
            switch (t.boundary) {
                case terrain::BoundaryType::Convergent: type = {235, 60, 50, 255}; break;
                case terrain::BoundaryType::Divergent: type = {60, 120, 240, 255}; break;
                case terrain::BoundaryType::Transform: type = {70, 200, 90, 255}; break;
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

Rgba biome_color(surface::Biome biome) {
    using surface::Biome;
    switch (biome) {
        case Biome::Sea: return {95, 190, 225, 255};
        case Biome::Ice: return {226, 232, 238, 255};
        case Biome::Tundra: return {148, 150, 122, 255};
        case Biome::ColdSteppe: return {178, 172, 128, 255};
        case Biome::Taiga: return {52, 92, 74, 255};
        case Biome::ColdDesert: return {196, 178, 148, 255};
        case Biome::Grassland: return {158, 178, 88, 255};
        case Biome::TemperateForest: return {74, 130, 62, 255};
        case Biome::Desert: return {232, 200, 136, 255};
        case Biome::Savanna: return {198, 174, 78, 255};
        case Biome::TropicalForest: return {24, 98, 44, 255};
    }
    return {};
}

namespace {

/// Colour of a rock cell under the biome of its column: the colours of the
/// biomes blended across their borders, with bare rock on high cold ground
/// and deep in cliffs and cuts.
Rgba biome_cell_color(const terrain::VoxelPlanet& planet, const surface::Biomes& biomes, std::size_t column,
                      std::uint32_t shell) {
    using surface::Biome;
    constexpr Rgba kRock{128, 120, 114, 255};
    constexpr double kSoilKm = 1.0;  // a cell deeper than this is rock
    const double top = planet.columns()[column].terrain.elevation_km;
    if (top - planet.terrain().shell_elevation_km(shell) > kSoilKm) return kRock;
    const surface::BiomeWeights weights = biomes.weights(column);
    double r = 0.0, g = 0.0, b = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const Rgba c = biome_color(static_cast<Biome>(i));
        r += weights[i] * c.r;
        g += weights[i] * c.g;
        b += weights[i] * c.b;
    }
    auto to8 = [](double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 255.0))); };
    // Over the tree line nothing hides the rock of the mountains.
    const double bare = weights[static_cast<std::size_t>(Biome::Tundra)] + weights[static_cast<std::size_t>(Biome::Ice)];
    const double high = std::clamp((top - planet.sea_level_km() - 2.0) / 2.0, 0.0, 1.0);
    return mix({to8(r), to8(g), to8(b), 255}, kRock, 0.8 * bare * high);
}

/// The ground under the snow, sea ice and ice sheets of the moment; ice
/// sheets are a bluer white.
Rgba under_ice(const terrain::VoxelPlanet& planet, const climate::ClimateMap& climate, std::size_t column,
               std::uint32_t shell, double t_days, Rgba ground) {
    const bool water = planet.material(planet.columns()[column], shell) == terrain::Material::Water;
    const bool sheet = !water && climate.land_ice_m(climate.column_cell(column)) > 0.0;
    const Rgba ice = water ? Rgba{215, 232, 245, 255} : sheet ? Rgba{222, 236, 250, 255} : Rgba{246, 248, 252, 255};
    return mix(ground, ice, climate.ice(t_days, column));
}

}  // namespace

Rgba river_color(double snowmelt, bool frozen) {
    if (frozen) return {214, 230, 244, 255};
    return mix(Rgba{30, 92, 190, 255}, Rgba{96, 196, 222, 255}, std::clamp(snowmelt, 0.0, 1.0));
}

std::vector<double> rain_field(const Scene& scene, ColorMode mode, double t_days) {
    if (!scene.climate) return {};
    if (mode == ColorMode::Rain) return scene.climate.precipitation().precipitation().field(t_days);
    if (mode == ColorMode::RainYear) return scene.climate.precipitation().annual_precipitation_m();
    return {};
}

Rgba climate_cell_color(const terrain::VoxelPlanet& planet, const climate::ClimateMap& climate,
                        std::size_t column, std::uint32_t shell, double t_days, ColorMode mode,
                        std::span<const double> rain, const StormEffect& storm) {
    const terrain::Column& col = planet.columns()[column];
    const double temperature = climate.surface_temperature(t_days, column) + storm.warmth_k;
    if (mode == ColorMode::Rain || mode == ColorMode::RainYear) {
        // Separate scales for land and sea (see rain_color); falling snow is white.
        if (rain.size() != climate.cell_count()) return {128, 128, 128, 255};
        const double value = climate.column_field(column, rain);
        const double x = mode == ColorMode::Rain ? value * storm.rain : value * 1000.0 / climate.year_days();  // mm per day
        const bool water = planet.material(col, shell) == terrain::Material::Water;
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
    // Ice: the terrain colours under the ice of the moment.
    return under_ice(planet, climate, column, shell, t_days, planet_cell_color(planet, col, shell, ColorMode::Terrain));
}

StormEffect storm_effect(const Scene& scene, std::size_t column) { return storm_effect(scene, column, scene.weather); }

StormEffect storm_effect(const Scene& scene, std::size_t column,
                         const std::optional<clouds::CloudField::Weather>& weather) {
    if (!weather || !scene.planet_cells || scene.planet_cells->cloud_probes().empty()) return {};
    const clouds::CloudField::Probe& at = scene.planet_cells->cloud_probes()[column];
    return {clouds::CloudField::at(at, weather->rain), clouds::CloudField::at(at, weather->warmth_k)};
}

/// Opacity (of 255) of the thickest clouds; the ground still shows through.
constexpr double kCloudOpacity = 190.0;

Rgba cloud_color(const clouds::CloudField::Sample& sample, clouds::CloudGenus genus) {
    using clouds::CloudGenus;
    // The look of each genus: its colour, how opaque its core is, and how much
    // of that its edges lose (heaps have bright cores, sheets are even).
    struct Look {
        double r, g, b, core, edges;
    };
    auto look_of = [](CloudGenus g) -> Look {
        switch (g) {
            case CloudGenus::Cirrus: return {250, 251, 255, 0.30, 0.6};
            case CloudGenus::Cirrocumulus: return {248, 249, 255, 0.35, 0.7};
            case CloudGenus::Cirrostratus: return {244, 246, 252, 0.30, 0.1};
            case CloudGenus::Altocumulus: return {242, 244, 249, 0.75, 0.7};
            case CloudGenus::Altostratus: return {206, 212, 224, 0.70, 0.15};
            case CloudGenus::Nimbostratus: return {160, 166, 178, 1.00, 0.1};
            case CloudGenus::Stratocumulus: return {222, 225, 231, 0.85, 0.5};
            case CloudGenus::Stratus: return {198, 202, 208, 0.85, 0.1};
            case CloudGenus::Cumulus: return {252, 252, 253, 1.00, 0.75};
            case CloudGenus::Cumulonimbus: return {140, 146, 158, 1.00, 0.4};
            default: return {246, 247, 252, 1.00, 0.7};
        }
    };
    const Look look = look_of(genus);
    // Thin clouds and edges let more of the ground through than the cores.
    const double thickness = std::clamp(sample.thickness * sample.puff, 0.0, 2.0) / 2.0;
    const double veil = look.core * (1.0 - look.edges * (1.0 - thickness));
    auto channel = [](double c) { return static_cast<std::uint8_t>(std::lround(c)); };
    return {channel(look.r), channel(look.g), channel(look.b),
            static_cast<std::uint8_t>(std::lround(kCloudOpacity * veil * std::clamp(sample.cover, 0.0, 1.0)))};
}

Rgba high_cloud_color(const clouds::CloudField::Sample& sample, clouds::CloudGenus genus) {
    clouds::CloudField::Sample high = sample;
    high.cover = sample.high_cover;
    high.thickness = sample.high_thickness;
    high.puff = sample.high_puff;
    return cloud_color(high, genus);
}

Rgba falling_color(double mm_per_day, bool snow) {
    const double hard = 1.0 - std::exp(-std::max(0.0, mm_per_day) / 15.0);
    const auto alpha = static_cast<std::uint8_t>(std::lround(65.0 + 95.0 * hard));
    return snow ? Rgba{238, 242, 248, alpha} : Rgba{104, 150, 255, alpha};
}

Rgba with_gloss(Rgba color, double gloss) {
    color.a = static_cast<std::uint8_t>(std::lround(255.0 * (1.0 - std::clamp(gloss, 0.0, 1.0))));
    return color;
}

double water_gloss(const Scene& scene, std::size_t column, procgen::CellKind kind, double t_days) {
    switch (kind) {
        case procgen::CellKind::Sea: return 1.0;
        case procgen::CellKind::River:
        case procgen::CellKind::Lake:
            return scene.planet_cells && scene.planet_cells->fresh_water_frozen(t_days, column) ? 0.0 : 1.0;
        default: return 0.0;
    }
}

Rgba water_cell_color(const Scene& scene, std::size_t column, procgen::CellKind kind, double t_days, Rgba fallback) {
    if (kind == procgen::CellKind::IceSheet) return {214, 230, 248, 255};
    if (kind == procgen::CellKind::SeaIce) return {236, 243, 250, 255};
    if (!is_surface_water(kind) || !scene.rivers) return fallback;
    const bool frozen = scene.planet_cells && scene.planet_cells->fresh_water_frozen(t_days, column);
    switch (kind) {
        case procgen::CellKind::River: return river_color(scene.rivers->snowmelt_share(column), frozen);
        case procgen::CellKind::Lake: return frozen ? river_color(0.0, true) : Rgba{38, 104, 178, 255};
        default: return {226, 216, 190, 255};  // salt of a dry lake bed
    }
}

Rgba planet_cell_display_color(const Scene& scene, std::size_t column, std::uint32_t shell, double t_days,
                               std::span<const double> rain) {
    return planet_cell_display_color(scene, column, shell, cell_kind(scene, column, shell), t_days, rain,
                                     scene.weather);
}

Rgba planet_cell_display_color(const Scene& scene, std::size_t column, std::uint32_t shell, procgen::CellKind kind,
                               double t_days, std::span<const double> rain,
                               const std::optional<clouds::CloudField::Weather>& weather) {
    const terrain::VoxelPlanet& planet = *scene.planet;
    const ColorMode mode = scene.settings.color_mode;
    if (mode == ColorMode::Biome && scene.biomes) {
        // The sea and its floor as in the terrain colours.
        const bool land = scene.biomes->kind(column) != surface::Biome::Sea;
        const Rgba ground = land ? biome_cell_color(planet, *scene.biomes, column, shell)
                                 : planet_cell_color(planet, planet.columns()[column], shell, ColorMode::Terrain);
        const double ice = scene.climate ? scene.climate.map().ice(t_days, column) : 0.0;
        return with_gloss(water_cell_color(scene, column, kind, t_days,
                                           under_ice(planet, scene.climate.map(), column, shell, t_days, ground)),
                          water_gloss(scene, column, kind, t_days) * (1.0 - ice));
    }
    const Rgba base = is_climate_color(mode) && scene.climate
                          ? climate_cell_color(planet, scene.climate.map(), column, shell, t_days, mode, rain,
                                               storm_effect(scene, column, weather))
                          : planet_cell_color(planet, planet.columns()[column], shell, mode);
    // Rivers, lakes and ice show over every colour mode; the sea is water
    // only in the terrain colours (in the others its colour is a measure).
    const bool sea_as_water = mode == ColorMode::Terrain || kind != procgen::CellKind::Sea;
    return with_gloss(water_cell_color(scene, column, kind, t_days, base),
                      sea_as_water ? water_gloss(scene, column, kind, t_days) : 0.0);
}

}  // namespace sphorex::viewer
