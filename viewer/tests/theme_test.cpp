// Tests of the themes (theme.hpp): the default one, the files that change it,
// and those that come with the viewer.
#include "scene/theme.hpp"
#include "test_framework.hpp"
#include "ui/material_colors.hpp"
#include "ui/theme_picture.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <random>
#include <string>
#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

namespace fs = std::filesystem;

/// A folder of themes, gone at the end, with one in it: "mine".
struct Themes {
    fs::path folder = fs::temp_directory_path() / ("sphorex_theme_test_" + std::to_string(std::random_device{}()));  // of this process alone
    explicit Themes(const std::string& text) {
        fs::remove_all(folder);
        fs::create_directories(folder / "mine");
        std::ofstream(folder / "mine" / kThemeFile) << text;
    }
    ~Themes() {
        std::error_code none;
        fs::remove_all(folder, none);
    }
    Themes(const Themes&) = delete;
    Themes& operator=(const Themes&) = delete;
};

/// A picture of one colour but for a black half.
Texels half_black(const fs::path&) {
    Texels out(kTextureBytes, 0);
    for (std::size_t i = 0; i < out.size() / 2; i += 4) {
        out[i] = 204;
        out[i + 1] = 102;
    }
    return out;
}

const ThemeMaterial& material(const Theme& theme, const std::string& name) {
    const auto at = std::ranges::find(theme.materials, name, &ThemeMaterial::name);
    if (at == theme.materials.end()) throw std::runtime_error("no material " + name);
    return *at;
}

/// What a theme of this text is refused with; empty if it is not.
std::string refusal(const std::string& text) {
    const Themes themes(text);
    try {
        (void)load_theme("mine", themes.folder, {}, half_black);
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
    return {};
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

TEST_CASE(default_theme_has_every_material_under_a_name_of_its_own) {
    const OwnLooks own{{.name = "red lava", .color = {0.9f, 0.2f, 0.1f}, .texture = Pattern::Cracks}};
    const Theme theme = default_theme(own);
    CHECK(theme.materials.size() == terrain::kDeepMaterialCount + 1);
    std::set<std::string> names;
    for (const ThemeMaterial& m : theme.materials) {
        CHECK(m.name.find_first_of(" .=#") == std::string::npos);
        names.insert(m.name);
    }
    CHECK(names.size() == theme.materials.size());
    CHECK(material(theme, "red_lava").color[0] == 0.9f && material(theme, "red_lava").texture.pattern == Pattern::Cracks);
    // As the shader has them: each in its place, none left out.
    CHECK(material(theme, "rock").color[0] == 0.45f && material(theme, "mountain_pine_needles").color[1] == 0.31f);
    CHECK(theme.water()[2] == 0.24f);
    const auto colors = shader_colors(theme);
    CHECK(colors[color_index(terrain::DeepMaterial::Rock)].x == 0.45f);
    CHECK(colors[color_index(terrain::own_material(0))].x == 0.9f);
    CHECK(colors[color_index(terrain::own_material(1))].x == kPlainColor.x);
}

TEST_CASE(theme_changes_what_its_file_says_and_no_more) {
    const Themes themes(
        "name = My theme  # with a comment\n"
        "material.dry_leaves.color = 0.5 0.25 1\n"
        "material.rock.texture = strata\n"
        "material.water.color = 0.1 0.2 0.3\n"
        "sky.day.zenith = 0.9 0.1 0.2\n"
        "sun.low = 0 1 0\n"
        "air.tint = 1 1 1\n"
        "cloud.cumulonimbus = 0.1 0.2 0.3 0.4\n"
        "cloud.snow = 1 0 1 0.5\n"
        "light.grain = 0\n");
    const Theme theme = load_theme("mine", themes.folder, {}, half_black), base = default_theme();
    CHECK(theme.name == "My theme");
    CHECK(material(theme, "dry_leaves").color[1] == 0.25f && material(theme, "dry_leaves").color[2] == 1.0f);
    CHECK(material(theme, "rock").texture.pattern == Pattern::Strata);
    CHECK(theme.water()[0] == 0.1f && theme.sky.day_zenith.x == 0.9 && theme.sun.low.y == 1.0);
    CHECK(theme.air_tint.x == 1.0 && theme.light.grain == 0.0);
    CHECK(theme.clouds[10][3] == 0.4f && theme.clouds[kSnowLook][1] == 0.0f);
    CHECK(theme.clouds[9] == base.clouds[9] && theme.clouds[kRainLook] == base.clouds[kRainLook]);
    CHECK(theme.sky.day_horizon.x == base.sky.day_horizon.x && theme.light.sun == base.light.sun);
    CHECK(material(theme, "rock").color == material(base, "rock").color);
    // By its folder too.
    CHECK(load_theme((themes.folder / "mine").string() + "/", "nowhere", {}, half_black).name == "My theme");
}

TEST_CASE(theme_gives_a_material_the_picture_and_its_colour) {
    const Themes themes(
        "material.rock.texture = half.png\n"
        "material.sand.texture = half.png\n"
        "material.sand.color = 0.5 0.5 0.5\n");
    const Theme theme = load_theme("mine", themes.folder, {}, half_black);
    // Its mean, but where the file gives a colour.
    CHECK_NEAR(material(theme, "rock").color[0], 0.4, 1e-6);
    CHECK_NEAR(material(theme, "rock").color[1], 0.2, 1e-6);
    CHECK(material(theme, "rock").color[2] == 0.0f && material(theme, "sand").color[2] == 0.5f);
    // Read once for both.
    CHECK(material(theme, "rock").texture == material(theme, "sand").texture);
    // Twice its mean and none of it; what the picture has none of, whole.
    const Texels made = make_material_textures(theme.textures());
    const std::size_t rock = static_cast<std::size_t>(terrain::DeepMaterial::Rock) * kTextureBytes;
    CHECK(made[rock] == 255 && made[rock + kTextureBytes / 2] == 0);
    CHECK(made[rock + 2] == 128 && made[rock + 3] == 255);
}

TEST_CASE(theme_gives_a_material_its_tones) {
    const Themes themes(
        "material.rock.tones = 0.2 0.4 0.6  0.4 0.6 0.8\n"
        "material.sand.tones = 0.2 0.4 0.6  0.4 0.6 0.8\n"
        "material.sand.color = 0.5 0.5 0.5\n"
        "light.tones = 0.5\n"
        "light.patches = 0\n");
    const Theme theme = load_theme("mine", themes.folder, {}, half_black);
    CHECK(material(theme, "rock").tones.size() == 2 && material(theme, "rock").tones[1][0] == 0.4f);
    CHECK(material(theme, "grass").tones.empty());
    // Their mean, but where the file gives a colour.
    CHECK_NEAR(material(theme, "rock").color[0], 0.3, 1e-6);
    CHECK(material(theme, "sand").color[0] == 0.5f);
    CHECK(theme.light.tones == 0.5 && theme.light.patches == 0.0);
}

TEST_CASE(theme_with_a_bad_line_is_refused_saying_which) {
    CHECK(has(refusal("material.rock.tones = 1 1\n"), "the 3 numbers of each of 1 to 4 colours"));
    CHECK(has(refusal("material.rock.tones =\n"), "bad value"));
    CHECK(has(refusal("material.rock.tones = 1 1 1 1 1 1 1 1 1 1 1 1 1 1 1\n"), "bad value"));
    CHECK(has(refusal("material.rock.autumn.tones = 1 1 1\n"), "unknown name"));
    CHECK(has(refusal("material.water.tones = 1 1 1\n"), "without tones"));
    CHECK(refusal("# nothing\n\n").empty());
    CHECK(has(refusal("\nsky.day.zenit = 1 1 1\n"), "theme 'mine': line 2: sky.day.zenit: unknown name"));
    CHECK(has(refusal("material.rock.colour = 1 1 1\n"), "unknown name"));
    CHECK(has(refusal("material.rock.color = 1 1\n"), "3 numbers from 0 to 1"));
    CHECK(has(refusal("material.rock.color = 1 1 1 1\n"), "bad value"));
    CHECK(has(refusal("material.rock.color = 255 1 1\n"), "bad value"));
    CHECK(has(refusal("material.rock.color = 1,1,1\n"), "bad value"));
    CHECK(has(refusal("material.rock.color =\n"), "bad value"));
    CHECK(has(refusal("material.rock.monsoon.color = 1 1 1\n"), "unknown name"));
    CHECK(has(refusal("material.rock.autumn.texture = smooth\n"), "unknown name"));
    CHECK(has(refusal("material.water.winter.color = 1 1 1\n"), "one colour all the year"));
    CHECK(has(refusal("material.rock.winter.in_leaf = 0\n"), "not the leaves of trees that shed them"));
    CHECK(has(refusal("material.needles.winter.in_leaf = 0\n"), "not the leaves of trees that shed them"));
    CHECK(has(refusal("material.leaves.winter.in_leaf = 1.5\n"), "in_leaf"));
    CHECK(has(refusal("material.leaves.in_leaf = 0\n"), "unknown name"));
    CHECK(has(refusal("cloud.fog = 1 1 1 1\n"), "unknown name"));
    CHECK(has(refusal("light.grain = nan\n"), "bad value"));
    CHECK(has(refusal("light.grain\n"), "expected name = value"));
    CHECK(has(refusal("material.rock.texture = stone\n"), "no texture 'stone' (rock, grains"));
    CHECK(has(refusal("material.rock.texture = ../../half.png\n"), "without a folder"));
}

TEST_CASE(theme_leaves_out_the_materials_that_are_not_there) {
    const Themes themes("material.mushroom_cap.color = 0.1 0.2 0.3\nmaterial.rock.color = 0 0 0\n");
    std::vector<std::string> warnings;
    CHECK(material(load_theme("mine", themes.folder, {}, half_black, &warnings), "rock").color[0] == 0.0f);
    CHECK(warnings.size() == 1 && has(warnings[0], "mushroom_cap"));
    // With the extension that has it, it is one more.
    warnings.clear();
    const OwnLooks own{{.name = "mushroom cap"}};
    CHECK(material(load_theme("mine", themes.folder, own, half_black, &warnings), "mushroom_cap").color[2] == 0.3f);
    CHECK(warnings.empty());
}

TEST_CASE(themes_are_listed_and_one_that_is_not_there_is_refused) {
    const Themes themes("");
    fs::create_directories(themes.folder / "empty");
    CHECK(list_themes(themes.folder) == std::vector<std::string>{"mine"});
    CHECK(list_themes(themes.folder / "nowhere").empty());
    CHECK(load_theme("default", "nowhere", {}, half_black).name == "default");
    for (const std::string name : {"empty", "other", "", "./other"}) {
        std::string why;
        try {
            (void)load_theme(name, themes.folder, {}, half_black);
        } catch (const std::invalid_argument& e) {
            why = e.what();
        }
        CHECK(has(why, "no theme '" + name + "' (default, mine"));
    }
}

TEST_CASE(theme_pictures_are_read_whatever_their_size) {
    const Themes themes("");
    const auto save = [&](int width, int height) {
        // Red over blue, a pixel each at the least.
        Image image = GenImageColor(width, height, RED);
        ImageDrawRectangle(&image, 0, height / 2, width, height - height / 2, BLUE);
        const std::string path = (themes.folder / "picture.png").string();
        CHECK(ExportImage(image, path.c_str()));
        UnloadImage(image);
        return path;
    };
    for (const int size : {2, 256, 400}) {
        const Texels texels = read_theme_picture(save(size, size));
        CHECK(texels.size() == kTextureBytes);
        // The bottom row first.
        CHECK(texels[0] == BLUE.r && texels[2] == BLUE.b);
        CHECK(texels[kTextureBytes - 4] == RED.r && texels[kTextureBytes - 2] == RED.b);
    }
    for (const std::string& path : {save(64, 32), (themes.folder / "none.png").string()}) {
        bool refused = false;
        try {
            (void)read_theme_picture(path);
        } catch (const std::invalid_argument&) {
            refused = true;
        }
        CHECK(refused);
    }
}

TEST_CASE(the_viewers_themes_can_be_read) {
    const std::vector<std::string> names = list_themes(SPHOREX_THEMES);
    CHECK(std::ranges::find(names, "autumn") != names.end());
    for (const std::string& name : names) {
        std::vector<std::string> warnings;
        (void)load_theme(name, SPHOREX_THEMES, {}, read_theme_picture, &warnings);
        for (const std::string& warning : warnings) std::printf("theme '%s': %s\n", name.c_str(), warning.c_str());
        CHECK(warnings.empty());
    }
}

TEST_CASE(theme_gives_a_material_colours_for_the_seasons) {
    CHECK(!default_theme().has_seasons());
    const Themes themes("material.dry_leaves.autumn.color = 0.9 0.5 0.1\nmaterial.dry_leaves.color = 0.2 0.3 0.4\n");
    const Theme theme = load_theme("mine", themes.folder, {}, half_black);
    CHECK(theme.has_seasons() && material(theme, "dry_leaves").seasons[2].has_value());
    CHECK(!material(theme, "dry_leaves").seasons[0] && !material(theme, "rock").seasons[2]);
    // For the shader: that of all the year in the other seasons.
    const auto colors = season_colors(theme);
    CHECK(colors.size() == 4 * kShaderColors);
    const std::size_t leaves = color_index(terrain::DeepMaterial::DryLeaves);
    CHECK(colors[2 * kShaderColors + leaves].x == 0.9f);
    CHECK(colors[leaves].x == 0.2f && colors[3 * kShaderColors + leaves].z == 0.4f);
    CHECK(shader_colors(theme)[leaves].x == 0.2f);
}

TEST_CASE(theme_says_which_trees_have_their_leaves) {
    CHECK(!default_theme().has_bare_trees());
    const Themes themes("material.leaves.winter.in_leaf = 0\nmaterial.leaves.autumn.in_leaf = 0.5\n");
    const Theme theme = load_theme("mine", themes.folder, {}, half_black);
    CHECK(theme.has_bare_trees() && !theme.has_seasons());
    using terrain::DeepMaterial;
    CHECK(theme.in_leaf(DeepMaterial::Leaves, {.winter = 1.0, .none = 0.0}) == 0.0);
    CHECK_NEAR(theme.in_leaf(DeepMaterial::Leaves, {.autumn = 0.5, .winter = 0.5, .none = 0.0}), 0.25, 1e-12);
    CHECK(theme.in_leaf(DeepMaterial::Leaves, {}) == 1.0);
    CHECK(theme.in_leaf(DeepMaterial::BeechLeaves, {.winter = 1.0, .none = 0.0}) == 1.0);
    CHECK(theme.in_leaf(terrain::own_material(100), {.winter = 1.0, .none = 0.0}) == 1.0);
}

TEST_CASE(default_theme_has_a_step_for_each_ground) {
    using terrain::DeepMaterial;
    const Theme theme = default_theme({{.name = "lava"}});
    const auto on = [&](DeepMaterial m) { return theme.footing(static_cast<std::uint8_t>(m)); };
    CHECK(on(DeepMaterial::Rock) == Footing::Stone);
    CHECK(on(DeepMaterial::Sand) == Footing::Sand);
    CHECK(on(DeepMaterial::Grass) == Footing::Grass);
    CHECK(on(DeepMaterial::Forest) == Footing::Litter);
    CHECK(on(DeepMaterial::BirchLeaves) == Footing::Litter);
    CHECK(on(DeepMaterial::Snow) == Footing::Snow);
    CHECK(on(DeepMaterial::SeaIce) == Footing::SeaIce);
    CHECK(on(DeepMaterial::Water) == Footing::Water);
    // No two grounds alike.
    std::set<Footing> steps;
    const std::vector grounds{DeepMaterial::Rock,   DeepMaterial::Soil,   DeepMaterial::Sand,      DeepMaterial::Grass,
                              DeepMaterial::DryGrass, DeepMaterial::Forest, DeepMaterial::Jungle,  DeepMaterial::Taiga,
                              DeepMaterial::Tundra, DeepMaterial::Snow,   DeepMaterial::Ice,       DeepMaterial::SeaIce,
                              DeepMaterial::Silt,   DeepMaterial::Moss,   DeepMaterial::Sandstone, DeepMaterial::Clay,
                              DeepMaterial::Water};
    for (const DeepMaterial m : grounds) steps.insert(on(m));
    CHECK(steps.size() == grounds.size());
    CHECK(on(terrain::own_material(0)) == Footing::Earth && on(terrain::own_material(3)) == Footing::Earth);
}

TEST_CASE(theme_changes_the_sounds) {
    const Themes themes(
        "sound.wind = 1.5\nsound.steps = 0\nmaterial.grass.step = litter\nmaterial.lava.step = stone\n");
    const Theme theme = load_theme("mine", themes.folder, {{.name = "lava"}}, half_black);
    CHECK(theme.sounds.wind == 1.5 && theme.sounds.steps == 0.0 && theme.sounds.sea == 1.0);
    CHECK(theme.footing(static_cast<std::uint8_t>(terrain::DeepMaterial::Grass)) == Footing::Litter);
    CHECK(theme.footing(static_cast<std::uint8_t>(terrain::DeepMaterial::DryGrass)) == Footing::DryGrass);
    CHECK(theme.footing(static_cast<std::uint8_t>(terrain::own_material(0))) == Footing::Stone);
    CHECK(has(refusal("sound.wind = 3\n"), "1 number from 0 to 2"));
    CHECK(has(refusal("sound.thunder = 1\n"), "unknown name"));
    CHECK(has(refusal("material.rock.step = gravel\n"), "no step 'gravel' (grass, dry_grass"));
    CHECK(has(refusal("material.rock.winter.step = snow\n"), "unknown name"));
}
