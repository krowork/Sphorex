// The seasons on the GPU: see deep_seasons.hpp.
#include "render/deep_seasons.hpp"

#include "render/deep_renderer_shared.hpp"
#include "render/gl_calls.hpp"
#include "ui/material_colors.hpp"

#include <rlgl.h>

#include <vector>

namespace sphorex::viewer {

namespace {

using deep_render::kSeasonColorsSlot;
using deep_render::kSeasonHeightsSlot;
using deep_render::kSeasonWavesSlot;

/// A picture of the size of a SeasonMap, blended between its texels.
GpuTexture map_texture(const void* texels, int format) {
    GpuTexture texture(rlLoadTexture(texels, SeasonMap::kWidth, SeasonMap::kHeight, format, 1));
    rlTextureParameters(texture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(texture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
    return texture;
}

}  // namespace

void DeepSeasons::set_theme(const Theme& theme) {
    colors_ = GpuTexture();
    if (!theme.has_seasons()) return;
    const std::vector<Vector3> colors = season_colors(theme);
    colors_ = GpuTexture(rlLoadTexture(colors.data(), static_cast<int>(kShaderColors),
                                       static_cast<int>(kSeasonNames.size()), PIXELFORMAT_UNCOMPRESSED_R32G32B32, 1));
}

void DeepSeasons::set_map(const SeasonMap& map) {
    waves_ = map_texture(map.texels.data(), PIXELFORMAT_UNCOMPRESSED_R32G32B32A32);
    heights_ = map_texture(map.heights.data(), PIXELFORMAT_UNCOMPRESSED_R32);
    lapse_ = map.lapse_k_per_km / 1000.0;
    year_days_ = map.year_days;
    snow_ = map.snow;
}

void DeepSeasons::forget_map() {
    waves_ = GpuTexture();
    heights_ = GpuTexture();
}

DeepSeasons::Uniforms DeepSeasons::Uniforms::of(const Program& program) {
    program.set_sampler("seasonColors", kSeasonColorsSlot);
    program.set_sampler("seasonWaves", kSeasonWavesSlot);
    program.set_sampler("seasonHeights", kSeasonHeightsSlot);
    const auto at = [&](const char* name) { return program.location(name); };
    return {.seasonal = at("seasonal"), .year_turn = at("yearTurn"), .lapse = at("lapse"), .snowy = at("snowy"),
            .snow_rule = at("snowRule")};
}

void DeepSeasons::set(const Program& program, const Uniforms& at, double t_days, bool snow) const {
    program.set(at.seasonal, colors_ != 0 && waves_ != 0 ? 1 : 0);
    const auto [cosine, sine] = year_turn(t_days, year_days_);
    program.set(at.year_turn, Vector2{static_cast<float>(cosine), static_cast<float>(sine)});
    program.set(at.lapse, lapse_);
    program.set(at.snowy, snow && waves_ != 0 ? 1 : 0);
    program.set(at.snow_rule, Vec3{snow_.snow_temperature_c, snow_.melt_mm_per_degree_day, year_days_});
}

void DeepSeasons::bind() const {
    bind_texture(kSeasonColorsSlot, colors_, false);
    bind_texture(kSeasonWavesSlot, waves_, false);
    bind_texture(kSeasonHeightsSlot, heights_, false);
}

void DeepSeasons::unbind() {
    bind_texture(kSeasonColorsSlot, 0, false);
    bind_texture(kSeasonWavesSlot, 0, false);
    bind_texture(kSeasonHeightsSlot, 0, false);
}

}  // namespace sphorex::viewer
