// Sphorex Viewer — what a deep planet looks and sounds like: the colours and
// the textures of its materials, the colours of its sky, its clouds, its sun
// and its light, how loud its sounds are and how its ground sounds under a
// foot. default_theme() is the viewer's own; a theme is a folder with a file
// of those that change, `name = value` (docs/themes.md), and may bring
// pictures for the textures. It changes only the picture and the
// sounds, not the planet.
// Free of any windowing dependency: who loads one gives what reads a picture.
#pragma once

#include "scene/atmosphere.hpp"
#include "scene/extension.hpp"
#include "scene/material_textures.hpp"
#include "scene/seasons.hpp"
#include "scene/sound_synth.hpp"

#include <sphorex/terrain/deep_material.hpp>
#include <sphorex/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sphorex::viewer {

/// What a material looks like in a theme.
struct ThemeMaterial {
    std::string name;  ///< as its file has it: "dry_leaves"
    std::array<float, 3> color{};  ///< red, green and blue, in [0, 1]
    TextureSource texture;
    /// Those its cells take near the eye, each one of them, over their mean
    /// (cell_tones.hpp); none: some that go with its texture.
    std::vector<std::array<float, 3>> tones;
    /// Its colours in spring, summer, autumn and winter (seasons.hpp), where
    /// they are others than `color`, that of all the year.
    std::array<std::optional<std::array<float, 3>>, 4> seasons;
    /// Of leaves: the share of their trees that have them in each, the others
    /// being bare (procgen::TreeLeaves).
    std::array<double, 4> in_leaf{1.0, 1.0, 1.0, 1.0};
    /// How it sounds under a foot.
    Footing step = Footing::Earth;
};
/// The names of the seasons in a theme's file, in that order.
inline constexpr std::array<std::string_view, 4> kSeasonNames{"spring", "summer", "autumn", "winter"};

/// What the clouds are drawn with, by their contents less 32: of each genus
/// (clouds::CloudGenus), then rain and snow (deep.frag's skyLook).
inline constexpr std::size_t kSkyLooks = 18;
inline constexpr std::size_t kRainLook = 16, kSnowLook = 17;

/// How the ground is lit: shares of a material's colour.
struct ThemeLight {
    double night = 0.25;     ///< the light of the sky at night
    double day = 0.45;       ///< and by day
    double sun = 0.8;        ///< of the sun, on what faces it
    double grain = 0.2;      ///< how much lighter a cell may be than another of its material
    double tones = 1.0;      ///< how far its tones are from its colour (0: none; cell_tones.hpp)
    double patches = 1.0;    ///< and the wide patches
    double overhang = 0.6;   ///< what is left to a face that looks down
    double corners = 0.2;    ///< what is left of the sky's in the most closed corner (1: no darker)
    double plants_on_walls = 0.35;  ///< on the walls of a layer of plants, over the soil
};

/// The colours of the sun.
struct ThemeSun {
    Vec3 color{1.0, 1.0, 1.0};    ///< of its disc and the glow around it, high
    Vec3 low{1.0, 0.55, 0.25};    ///< of all its light in the air, near the horizon
    Vec3 shafts{1.0, 0.97, 0.9};  ///< of its shafts through the air, high
};

struct Theme {
    std::string name = "default";
    /// The library's (terrain::DeepMaterial) by their number, then those of
    /// one's own that have a look (extension.hpp).
    std::vector<ThemeMaterial> materials;
    std::array<std::array<float, 4>, kSkyLooks> clouds{};  ///< colour and opacity
    Vec3 cloud_inside{1.0, 1.0, 1.03};  ///< the tint of the cloud the eye is in
    SkyPalette sky;
    ThemeSun sun;
    ThemeLight light;
    SoundVolumes sounds;
    /// How much of the red, the green and the blue the air takes, over their mean.
    Vec3 air_tint{0.75, 0.95, 1.30};

    /// Of terrain::DeepMaterial::Water, seen deep.
    [[nodiscard]] const std::array<float, 3>& water() const {
        return materials[static_cast<std::size_t>(terrain::DeepMaterial::Water)].color;
    }
    /// Has some material colours of its own in some season?
    [[nodiscard]] bool has_seasons() const;
    /// Has some trees bare in some season?
    [[nodiscard]] bool has_bare_trees() const;
    /// The share of the trees of a material that have their leaves.
    [[nodiscard]] double in_leaf(terrain::DeepMaterial leaves, const SeasonShares& shares) const;
    /// How what a cell holds sounds under a foot; as earth, one's own without
    /// a look.
    [[nodiscard]] Footing footing(std::uint8_t contents) const;
    /// The textures of the materials, for make_material_textures().
    [[nodiscard]] std::vector<TextureSource> textures() const;
};

/// The name of the viewer's own look, which no folder is needed for.
inline constexpr std::string_view kDefaultTheme = "default";
/// The file of a theme, in its folder, and the folder there of its pictures.
inline constexpr std::string_view kThemeFile = "theme.params";
inline constexpr std::string_view kThemeTextures = "textures";

/// The viewer's own look, with that of the materials of one's own.
[[nodiscard]] Theme default_theme(const OwnLooks& own = {});

/// Reads a picture as the texels of a texture: kTextureSize² of 4 bytes, the
/// bottom row first. Throws std::invalid_argument if it cannot.
using PictureReader = std::function<Texels(const std::filesystem::path&)>;

/// The theme of a name: default_theme(), or that with what the folder of that
/// name in `folder` changes; a name with a slash is the path of the theme's
/// own folder. Throws std::invalid_argument, naming the theme and the line,
/// for one that is not there or a line that cannot be read. A material that
/// is not known may be of another extension: its line is left out, and told
/// in `warnings`.
[[nodiscard]] Theme load_theme(const std::string& name, const std::filesystem::path& folder, const OwnLooks& own,
                               const PictureReader& read, std::vector<std::string>* warnings = nullptr);

/// The names of the themes in a folder, in order, without the default one.
[[nodiscard]] std::vector<std::string> list_themes(const std::filesystem::path& folder);

}  // namespace sphorex::viewer
