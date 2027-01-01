#include "scene/theme.hpp"

#include "scene/cell_tones.hpp"

#include <sphorex/clouds/cloud_genera.hpp>
#include <sphorex/procgen/named_values.hpp>
#include <sphorex/procgen/piece_catalogue.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace sphorex::viewer {

namespace {

namespace fs = std::filesystem;

/// What the library's materials look like, by their number.
struct Look {
    std::array<float, 3> color;
    Pattern pattern;
};
using enum Pattern;
constexpr std::array<Look, terrain::kDeepMaterialCount> kLooks{{
    {{0.00f, 0.00f, 0.00f}, Smooth},   // air
    {{0.03f, 0.17f, 0.24f}, Waves},    // water
    {{0.45f, 0.43f, 0.40f}, Rough},    // rock
    {{0.40f, 0.30f, 0.20f}, Grains},   // soil
    {{0.80f, 0.74f, 0.53f}, Ripples},  // sand
    {{0.30f, 0.52f, 0.18f}, Blades},   // grass
    {{0.62f, 0.58f, 0.30f}, Blades},   // dry grass
    {{0.17f, 0.37f, 0.12f}, Litter},   // forest floor
    {{0.10f, 0.33f, 0.10f}, Litter},   // jungle floor
    {{0.17f, 0.30f, 0.20f}, Litter},   // taiga floor
    {{0.46f, 0.47f, 0.34f}, Litter},   // tundra
    {{0.93f, 0.94f, 0.97f}, Smooth},   // snow
    {{0.72f, 0.84f, 0.93f}, Cracks},   // ice
    {{0.38f, 0.36f, 0.30f}, Grains},   // silt
    {{0.34f, 0.25f, 0.17f}, Fibres},   // bark
    {{0.74f, 0.71f, 0.63f}, Fibres},   // pale bark
    {{0.21f, 0.39f, 0.11f}, Foliage},  // leaves
    {{0.09f, 0.40f, 0.12f}, Foliage},  // jungle leaves
    {{0.45f, 0.49f, 0.19f}, Foliage},  // dry leaves
    {{0.10f, 0.27f, 0.18f}, Blades},   // needles
    {{0.33f, 0.42f, 0.20f}, Foliage},  // shrub
    {{0.27f, 0.47f, 0.25f}, Fibres},   // cactus
    {{0.36f, 0.45f, 0.16f}, Litter},   // moss
    {{0.74f, 0.44f, 0.27f}, Strata},   // sandstone
    {{0.62f, 0.36f, 0.21f}, Grains},   // clay
    {{0.05f, 0.29f, 0.14f}, Foliage},  // giant tree leaves
    {{0.29f, 0.50f, 0.11f}, Foliage},  // palm leaves
    {{0.42f, 0.57f, 0.17f}, Foliage},  // birch leaves
    {{0.32f, 0.45f, 0.27f}, Foliage},  // baobab leaves
    {{0.20f, 0.46f, 0.21f}, Foliage},  // bush leaves
    {{0.16f, 0.33f, 0.07f}, Foliage},  // banyan leaves
    {{0.80f, 0.43f, 0.56f}, Foliage},  // blossom
    {{0.43f, 0.55f, 0.36f}, Foliage},  // cecropia leaves
    {{0.16f, 0.52f, 0.17f}, Blades},   // fern fronds
    {{0.12f, 0.33f, 0.13f}, Foliage},  // beech leaves
    {{0.31f, 0.51f, 0.22f}, Foliage},  // poplar leaves
    {{0.18f, 0.35f, 0.20f}, Blades},   // pine needles
    {{0.37f, 0.50f, 0.20f}, Blades},   // larch needles
    {{0.46f, 0.51f, 0.37f}, Foliage},  // olive leaves
    {{0.51f, 0.61f, 0.27f}, Foliage},  // willow leaves
    {{0.23f, 0.43f, 0.09f}, Foliage},  // mangrove leaves
    {{0.13f, 0.31f, 0.12f}, Blades},   // mountain pine needles
    {{0.78f, 0.87f, 0.94f}, Cracks},   // sea ice
    {{0.68f, 0.65f, 0.55f}, Strata},   // limestone
    {{0.30f, 0.30f, 0.31f}, Strata},   // shale
    {{0.27f, 0.32f, 0.38f}, Strata},   // slate
    {{0.43f, 0.44f, 0.40f}, Fibres},   // schist
    {{0.55f, 0.49f, 0.47f}, Strata},   // gneiss
    {{0.86f, 0.85f, 0.82f}, Cracks},   // marble
    {{0.66f, 0.53f, 0.48f}, Grains},   // granite
    {{0.25f, 0.27f, 0.26f}, Grains},   // gabbro
    {{0.17f, 0.17f, 0.19f}, Cracks},   // basalt
    {{0.41f, 0.37f, 0.38f}, Rough},    // andesite
    {{0.67f, 0.60f, 0.48f}, Grains},   // tuff
    {{0.34f, 0.40f, 0.22f}, Grains},   // peridotite
    {{0.06f, 0.06f, 0.07f}, Cracks},   // coal
    {{0.88f, 0.76f, 0.72f}, Smooth},   // rock salt
    {{0.50f, 0.22f, 0.13f}, Grains},   // iron ore
    {{0.18f, 0.52f, 0.42f}, Grains},   // copper ore
    {{0.83f, 0.63f, 0.18f}, Grains},   // gold ore
    {{0.90f, 0.89f, 0.94f}, Cracks},   // quartz
    {{0.36f, 0.26f, 0.17f}, Grains},   // tin ore
    {{0.36f, 0.38f, 0.44f}, Cracks},   // lead ore
    {{0.62f, 0.47f, 0.22f}, Cracks},   // zinc ore
    {{0.72f, 0.75f, 0.76f}, Fibres},   // silver ore
    {{0.70f, 0.36f, 0.20f}, Grains},   // bauxite
    {{0.52f, 0.55f, 0.30f}, Grains},   // nickel ore
    {{0.14f, 0.12f, 0.15f}, Rough},    // chromite
    {{0.80f, 0.79f, 0.70f}, Rough},    // platinum ore
    {{0.29f, 0.20f, 0.27f}, Grains},   // titanium ore
    {{0.24f, 0.17f, 0.22f}, Rough},    // manganese ore
    {{0.55f, 0.42f, 0.30f}, Cracks},   // tungsten ore
    {{0.52f, 0.66f, 0.12f}, Rough},    // uranium ore
    {{0.72f, 0.62f, 0.76f}, Fibres},   // lithium ore
    {{0.24f, 0.32f, 0.62f}, Grains},   // cobalt ore
    {{0.72f, 0.40f, 0.24f}, Grains},   // rare earth ore
    {{0.90f, 0.82f, 0.20f}, Rough},    // sulfur
    {{0.60f, 0.62f, 0.48f}, Rough},    // phosphate
    {{0.19f, 0.20f, 0.22f}, Fibres},   // graphite
    {{0.88f, 0.86f, 0.78f}, Fibres},   // gypsum
    {{0.10f, 0.25f, 0.13f}, Blades},   // cypress needles
    {{0.27f, 0.45f, 0.14f}, Blades},   // stone pine needles
    {{0.17f, 0.36f, 0.20f}, Blades},   // sequoia needles
    {{0.33f, 0.47f, 0.33f}, Blades},   // dragon tree leaves
}};

constexpr std::array<float, 4> kNoLook{1.0f, 1.0f, 1.0f, 1.0f};
constexpr std::array<std::array<float, 4>, kSkyLooks> kClouds{{
    {1.00f, 1.00f, 1.00f, 0.00f},  // (no genus)
    {0.98f, 0.98f, 1.00f, 0.35f},  // cirrus
    {0.97f, 0.98f, 1.00f, 0.40f},  // cirrocumulus
    {0.96f, 0.96f, 0.99f, 0.30f},  // cirrostratus
    {0.95f, 0.96f, 0.98f, 0.80f},  // altocumulus
    {0.81f, 0.83f, 0.88f, 0.75f},  // altostratus
    {0.63f, 0.65f, 0.70f, 0.95f},  // nimbostratus
    {0.87f, 0.88f, 0.91f, 0.88f},  // stratocumulus
    {0.78f, 0.79f, 0.82f, 0.88f},  // stratus
    {0.99f, 0.99f, 0.99f, 0.92f},  // cumulus
    {0.55f, 0.57f, 0.62f, 0.95f},  // cumulonimbus
    kNoLook, kNoLook, kNoLook, kNoLook, kNoLook,
    {0.70f, 0.75f, 0.83f, 0.12f},  // rain
    {0.93f, 0.95f, 0.97f, 0.25f},  // snow
}};

constexpr std::array<std::pair<std::string_view, Pattern>, 11> kPatterns{{{"rock", Rough},
                                                                          {"grains", Grains},
                                                                          {"ripples", Ripples},
                                                                          {"blades", Blades},
                                                                          {"litter", Litter},
                                                                          {"smooth", Smooth},
                                                                          {"cracks", Cracks},
                                                                          {"fibres", Fibres},
                                                                          {"foliage", Foliage},
                                                                          {"strata", Strata},
                                                                          {"waves", Waves}}};

/// By Footing.
constexpr std::array<std::string_view, kFootingCount> kSteps{
    "grass", "dry_grass", "moss", "tundra", "litter",    "wet_litter", "needles", "earth", "clay",
    "mud",   "sand",      "snow", "stone",  "sandstone", "ice",        "sea_ice", "wood",  "water"};

/// How a material of the library sounds under a foot: each ground its own way.
Footing step_on(terrain::DeepMaterial material) {
    using enum terrain::DeepMaterial;
    switch (material) {
        case Water: return Footing::Water;
        case Rock: return Footing::Stone;
        case Sandstone: return Footing::Sandstone;
        case Sand: return Footing::Sand;
        case Clay: return Footing::Clay;
        case Silt: return Footing::Mud;
        case Grass: return Footing::Grass;
        case DryGrass: return Footing::DryGrass;
        case Moss: return Footing::Moss;
        case Tundra: return Footing::Tundra;
        case Forest: return Footing::Litter;
        case Jungle: return Footing::WetLitter;
        case Taiga:
        case Needles:
        case PineNeedles:
        case LarchNeedles:
        case CypressNeedles:
        case StonePineNeedles:
        case SequoiaNeedles:
        case MountainPineNeedles: return Footing::Needles;
        case Snow: return Footing::Snow;
        case Ice: return Footing::Ice;
        case SeaIce: return Footing::SeaIce;
        case Bark:
        case PaleBark:
        case Cactus: return Footing::Wood;
        case RockSalt:
        case Coal:
        case Gypsum:
        case Sulfur:
        case Phosphate:
        case Bauxite:
        case Tuff: return Footing::Earth;
        default:
            if (terrain::is_rock(material)) return Footing::Stone;
            return terrain::is_foliage(material) ? Footing::Litter : Footing::Earth;
    }
}

/// The place in Theme::materials of what a cell holds.
std::size_t place_of(terrain::DeepMaterial material) {
    const auto contents = static_cast<std::size_t>(material);
    return terrain::is_own_material(material) ? contents - terrain::kFirstOwnMaterial + terrain::kDeepMaterialCount
                                              : contents;
}

/// A name as a theme's file has it: without spaces.
std::string file_name_of(std::string name) {
    std::ranges::replace(name, ' ', '_');
    return name;
}

/// The numbers of a value, each from 0 to `most`; `expected`: how many, for
/// who wrote others.
std::vector<double> all_numbers(std::string_view text, double most, const std::string& expected,
                                const std::function<bool(std::size_t)>& so_many) {
    std::vector<double> out;
    const char *at = text.data(), *const end = text.data() + text.size();
    const auto bad = [&] {
        char range[32];
        std::snprintf(range, sizeof range, " from 0 to %g)", most);
        throw std::invalid_argument("bad value '" + std::string(text) + "' (" + expected + range);
    };
    while (true) {
        while (at != end && (*at == ' ' || *at == '\t')) ++at;
        if (at == end) break;
        double value = 0.0;
        const auto [after, error] = std::from_chars(at, end, value);
        if (error != std::errc{} || (after != end && *after != ' ' && *after != '\t') ||
            !(value >= 0.0 && value <= most)) {
            bad();
        }
        out.push_back(value);
        at = after;
    }
    if (!so_many(out.size())) bad();
    return out;
}
/// `count` of them, 4 at most.
std::array<double, 4> numbers(std::string_view text, std::size_t count, double most) {
    const std::vector<double> found =
        all_numbers(text, most, std::to_string(count) + (count == 1 ? " number" : " numbers"),
                    [count](std::size_t n) { return n == count; });
    std::array<double, 4> out{};
    std::ranges::copy(found, out.begin());
    return out;
}

std::array<float, 3> color_of(std::string_view text) {
    const auto v = numbers(text, 3, 1.0);
    return {static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
}

/// From one to kMostTones colours, one after another.
std::vector<std::array<float, 3>> tones_of(std::string_view text) {
    const std::vector<double> v =
        all_numbers(text, 1.0, "the 3 numbers of each of 1 to " + std::to_string(kMostTones) + " colours, all",
                    [](std::size_t n) { return n > 0 && n % 3 == 0 && n <= 3 * kMostTones; });
    std::vector<std::array<float, 3>> out(v.size() / 3);
    for (std::size_t i = 0; i < v.size(); ++i) out[i / 3][i % 3] = static_cast<float>(v[i]);
    return out;
}

/// The mean colour of a picture's texels.
std::array<float, 3> mean_color(const Texels& texels) {
    std::array<double, 3> sum{};
    for (std::size_t i = 0; i < texels.size(); ++i) {
        if (i % 4 < 3) sum[i % 4] += texels[i];
    }
    const double whole = 255.0 * static_cast<double>(texels.size() / 4);
    return {static_cast<float>(sum[0] / whole), static_cast<float>(sum[1] / whole), static_cast<float>(sum[2] / whole)};
}

/// Reads the lines of a theme's file into it.
/// Is a material, by its place in Theme::materials, the leaves of trees that
/// shed them? One's own are for what grows them to say.
bool of_trees_that_shed(std::size_t m) {
    if (m >= terrain::kDeepMaterialCount) return true;
    const procgen::PieceCatalogue pieces;
    for (std::size_t k = 0; k < procgen::kPieceKinds; ++k) {
        const procgen::GroundPiece& piece = pieces.piece(static_cast<procgen::PieceKind>(k));
        if (piece.bare && static_cast<std::size_t>(piece.crown.material) == m) return true;
    }
    return false;
}

class ThemeReader {
public:
    ThemeReader(Theme& theme, fs::path pictures, const PictureReader& read, std::vector<std::string>* warnings)
        : theme_(theme), pictures_(std::move(pictures)), read_(read), warnings_(warnings),
          colored_(theme.materials.size(), false) {}

    void set(std::string_view assignment) {
        const std::size_t eq = assignment.find('=');
        if (eq == std::string_view::npos) {
            throw std::invalid_argument("expected name = value, got '" + std::string(assignment) + "'");
        }
        const std::string_view key = procgen::assigned_name(assignment);
        // for_each_assignment() left no spaces at the end.
        std::string_view value = assignment.substr(eq + 1);
        value.remove_prefix(std::min(value.find_first_not_of(" \t"), value.size()));
        try {
            if (!set(key, value)) throw std::invalid_argument("unknown name");
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument(std::string(key) + ": " + e.what());
        }
    }

    /// A material with no colour given takes the mean of its tones or, without
    /// them, its picture's.
    void finish() {
        for (std::size_t m = 0; m < theme_.materials.size(); ++m) {
            ThemeMaterial& material = theme_.materials[m];
            if (colored_[m]) continue;
            if (!material.tones.empty()) {
                material.color = {};
                for (const auto& tone : material.tones) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        material.color[c] += tone[c] / static_cast<float>(material.tones.size());
                    }
                }
            } else if (material.texture.picture) {
                material.color = mean_color(*material.texture.picture);
            }
        }
    }

private:
    bool set(std::string_view key, std::string_view value) {
        if (key == "name") {
            theme_.name = std::string(value);
            return true;
        }
        if (key.starts_with("material.")) return set_material(key.substr(9), value);
        if (key.starts_with("cloud.")) return set_cloud(key.substr(6), value);
        const std::pair<std::string_view, Vec3*> colors[] = {
            {"sky.day.zenith", &theme_.sky.day_zenith},     {"sky.day.horizon", &theme_.sky.day_horizon},
            {"sky.night.zenith", &theme_.sky.night_zenith}, {"sky.night.horizon", &theme_.sky.night_horizon},
            {"sky.sunset", &theme_.sky.sunset},             {"sky.overcast", &theme_.sky.overcast},
            {"sun.color", &theme_.sun.color},               {"sun.low", &theme_.sun.low},
            {"sun.shafts", &theme_.sun.shafts},
        };
        for (const auto& [name, color] : colors) {
            if (key == name) return set_vector(*color, value, 1.0);
        }
        const std::pair<std::string_view, double*> volumes[] = {
            {"sound.wind", &theme_.sounds.wind},   {"sound.rain", &theme_.sounds.rain},
            {"sound.river", &theme_.sounds.river}, {"sound.coast", &theme_.sounds.coast},
            {"sound.sea", &theme_.sounds.sea},     {"sound.steps", &theme_.sounds.steps},
            {"sound.edits", &theme_.sounds.edits},
        };
        for (const auto& [name, volume] : volumes) {
            if (key != name) continue;
            *volume = numbers(value, 1, kMostVolume)[0];
            return true;
        }
        if (key == "air.tint") return set_vector(theme_.air_tint, value, 4.0);
        const std::pair<std::string_view, double*> shares[] = {
            {"light.night", &theme_.light.night},       {"light.day", &theme_.light.day},
            {"light.sun", &theme_.light.sun},           {"light.grain", &theme_.light.grain},
            {"light.tones", &theme_.light.tones},       {"light.patches", &theme_.light.patches},
            {"light.overhang", &theme_.light.overhang}, {"light.plants_on_walls", &theme_.light.plants_on_walls},
            {"light.corners", &theme_.light.corners},
        };
        for (const auto& [name, share] : shares) {
            if (key != name) continue;
            // The others are shares of what is there; the lights may be brighter.
            *share = numbers(value, 1, name.ends_with("night") || name.ends_with("day") || name.ends_with("sun") ? 2.0 : 1.0)[0];
            return true;
        }
        return false;
    }

    static bool set_vector(Vec3& out, std::string_view value, double most) {
        const auto v = numbers(value, 3, most);
        out = {v[0], v[1], v[2]};
        return true;
    }

    bool set_material(std::string_view rest, std::string_view value) {
        const std::size_t dot = rest.rfind('.');
        if (dot == std::string_view::npos) return false;
        std::string_view name = rest.substr(0, dot);
        const std::string_view what = rest.substr(dot + 1);
        if (what != "color" && what != "tones" && what != "texture" && what != "in_leaf" && what != "step") return false;
        // <material>.<season>.color, or .in_leaf
        std::size_t season = kSeasonNames.size();
        if (const std::size_t last = name.rfind('.'); last != std::string_view::npos) {
            season = static_cast<std::size_t>(std::ranges::find(kSeasonNames, name.substr(last + 1)) - kSeasonNames.begin());
            if (season == kSeasonNames.size() || what == "texture" || what == "tones" || what == "step") return false;
            name = name.substr(0, last);
            if (name == "water") throw std::invalid_argument("the water has one colour all the year");
        } else if (what == "in_leaf") {
            return false;
        }
        const auto at = std::ranges::find(theme_.materials, name, &ThemeMaterial::name);
        if (at == theme_.materials.end() || at == theme_.materials.begin()) {  // the first is the air
            if (warnings_ != nullptr) warnings_->push_back("no material '" + std::string(name) + "' here: left out");
            return true;
        }
        if (what == "in_leaf") {
            if (!of_trees_that_shed(static_cast<std::size_t>(at - theme_.materials.begin()))) {
                throw std::invalid_argument("not the leaves of trees that shed them");
            }
            at->in_leaf[season] = numbers(value, 1, 1.0)[0];
        } else if (season < kSeasonNames.size()) {
            at->seasons[season] = color_of(value);
        } else if (what == "color") {
            at->color = color_of(value);
            colored_[static_cast<std::size_t>(at - theme_.materials.begin())] = true;
        } else if (what == "tones") {
            if (name == "water") throw std::invalid_argument("the water has one colour, without tones");
            at->tones = tones_of(value);
        } else if (what == "step") {
            at->step = step_of(value);
        } else {
            at->texture = texture_of(value);
        }
        return true;
    }

    static Footing step_of(std::string_view value) {
        const auto at = std::ranges::find(kSteps, value);
        if (at != kSteps.end()) return static_cast<Footing>(at - kSteps.begin());
        std::string names;
        for (const std::string_view name : kSteps) names += (names.empty() ? "" : ", ") + std::string(name);
        throw std::invalid_argument("no step '" + std::string(value) + "' (" + names + ")");
    }

    [[nodiscard]] TextureSource texture_of(std::string_view value) {
        for (const auto& [name, pattern] : kPatterns) {
            if (value == name) return {.pattern = pattern, .picture = nullptr};
        }
        if (!value.ends_with(".png")) {
            std::string names;
            for (const auto& [name, pattern] : kPatterns) names += std::string(name) + ", ";
            throw std::invalid_argument("no texture '" + std::string(value) + "' (" + names + "or a .png of the theme)");
        }
        // Within the theme's folder, so that it is whole wherever it is taken.
        if (value.find_first_of("/\\:") != std::string_view::npos) {
            throw std::invalid_argument("'" + std::string(value) + "' must be the name of a file in " +
                                        std::string(kThemeTextures) + "/, without a folder");
        }
        // One picture may be of several materials.
        const std::string file(value);
        for (const auto& [name, picture] : read_already_) {
            if (name == file) return {.pattern = Smooth, .picture = picture};
        }
        Texels texels = read_(pictures_ / file);
        if (texels.size() != kTextureBytes) throw std::invalid_argument("'" + file + "' is not a texture");
        read_already_.emplace_back(file, std::make_shared<const Texels>(std::move(texels)));
        return {.pattern = Smooth, .picture = read_already_.back().second};
    }

    bool set_cloud(std::string_view name, std::string_view value) {
        if (name == "inside") return set_vector(theme_.cloud_inside, value, 2.0);
        std::size_t look = 0;
        if (name == "rain") look = kRainLook;
        if (name == "snow") look = kSnowLook;
        for (int g = 1; g < clouds::kCloudGenusCount; ++g) {
            if (name == clouds::to_string(static_cast<clouds::CloudGenus>(g))) look = static_cast<std::size_t>(g);
        }
        if (look == 0) return false;
        const auto v = numbers(value, 4, 1.0);
        for (std::size_t c = 0; c < 4; ++c) theme_.clouds[look][c] = static_cast<float>(v[c]);
        return true;
    }

    Theme& theme_;
    fs::path pictures_;
    const PictureReader& read_;
    std::vector<std::string>* warnings_;
    std::vector<bool> colored_;  ///< whose colour the file gives
    std::vector<std::pair<std::string, std::shared_ptr<const Texels>>> read_already_;
};

}  // namespace

std::vector<TextureSource> Theme::textures() const {
    std::vector<TextureSource> out;
    out.reserve(materials.size());
    for (std::size_t m = 0; m < materials.size(); ++m) {
        out.push_back(materials[m].texture);
    }
    return out;
}

bool Theme::has_seasons() const {
    return std::ranges::any_of(materials, [](const ThemeMaterial& material) {
        return std::ranges::any_of(material.seasons, [](const auto& color) { return color.has_value(); });
    });
}

bool Theme::has_bare_trees() const {
    return std::ranges::any_of(materials, [](const ThemeMaterial& material) {
        return std::ranges::any_of(material.in_leaf, [](double share) { return share < 1.0; });
    });
}

double Theme::in_leaf(terrain::DeepMaterial leaves, const SeasonShares& shares) const {
    const std::size_t m = place_of(leaves);
    if (m >= materials.size()) return 1.0;
    const std::array<double, 4>& in = materials[m].in_leaf;
    return shares.none + shares.spring * in[0] + shares.summer * in[1] + shares.autumn * in[2] + shares.winter * in[3];
}

Footing Theme::footing(std::uint8_t contents) const {
    const std::size_t m = place_of(static_cast<terrain::DeepMaterial>(contents));
    return m < materials.size() ? materials[m].step : Footing::Earth;
}

Theme default_theme(const OwnLooks& own) {
    Theme theme;
    theme.clouds = kClouds;
    theme.materials.reserve(kLooks.size() + own.size());
    for (std::size_t m = 0; m < kLooks.size(); ++m) {
        theme.materials.push_back({.name = file_name_of(terrain::to_string(static_cast<terrain::DeepMaterial>(m))),
                                   .color = kLooks[m].color,
                                   .texture = {.pattern = kLooks[m].pattern, .picture = nullptr},
                                   .tones = {},
                                   .seasons = {},
                                   .in_leaf = {1.0, 1.0, 1.0, 1.0},
                                   .step = step_on(static_cast<terrain::DeepMaterial>(m))});
    }
    for (const MaterialLook& look : own) {
        theme.materials.push_back({.name = file_name_of(look.name),
                                   .color = look.color,
                                   .texture = {.pattern = look.texture, .picture = nullptr},
                                   .tones = {},
                                   .seasons = {},
                                   .in_leaf = {1.0, 1.0, 1.0, 1.0},
                                   .step = Footing::Earth});
    }
    return theme;
}

Theme load_theme(const std::string& name, const fs::path& folder, const OwnLooks& own, const PictureReader& read,
                 std::vector<std::string>* warnings) {
    Theme theme = default_theme(own);
    if (name == kDefaultTheme) return theme;
    const bool path = name.find_first_of("/\\") != std::string::npos;
    const fs::path home = path ? fs::path(name) : folder / name;
    std::ifstream in;
    if (!name.empty()) in.open(home / kThemeFile);
    if (!in.is_open()) {
        std::string there(kDefaultTheme);
        for (const std::string& other : list_themes(folder)) there += ", " + other;
        throw std::invalid_argument("no theme '" + name + "' (" + there + ", or the path of a folder with a " +
                                    std::string(kThemeFile) + ")");
    }
    theme.name = name;
    ThemeReader reader(theme, home / kThemeTextures, read, warnings);
    try {
        procgen::for_each_assignment(in, [&](std::string_view assignment) { reader.set(assignment); });
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument("theme '" + name + "': " + e.what());
    }
    reader.finish();
    return theme;
}

std::vector<std::string> list_themes(const fs::path& folder) {
    std::vector<std::string> out;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code none;
        if (fs::is_regular_file(it->path() / kThemeFile, none)) out.push_back(it->path().filename().string());
    }
    std::erase(out, kDefaultTheme);
    std::ranges::sort(out);
    return out;
}

}  // namespace sphorex::viewer
