// Sphorex Viewer — the seasons of a deep planet on the GPU: the colours a
// theme gives them and the planet's map of them, for the ground and the snow
// (shaders/deep.frag).
#pragma once

#include "render/gpu_object.hpp"
#include "render/shader_program.hpp"
#include "scene/seasons.hpp"
#include "scene/theme.hpp"

namespace sphorex::viewer {

class DeepSeasons {
public:
    explicit DeepSeasons(const Theme& theme) { set_theme(theme); }

    /// The colours this theme gives them, if any.
    void set_theme(const Theme& theme);
    /// Those of the planet.
    void set_map(const SeasonMap& map);
    /// The map is of another planet.
    void forget_map();
    /// Does the theme, or the `snow` if it is to be seen, need set_map() yet?
    [[nodiscard]] bool wants_map(bool snow) const { return (colors_ != 0 || snow) && waves_ == 0; }

    /// Where a program's uniforms of them are.
    struct Uniforms {
        int seasonal = -1, year_turn = -1, lapse = -1, snowy = -1, snow_rule = -1;
        /// Has its samplers look at their texture slots too
        /// (deep_render::kSeasonColorsSlot and the next).
        [[nodiscard]] static Uniforms of(const Program& program);
    };
    /// Sets them for this time, with the `snow` if it is to be seen.
    void set(const Program& program, const Uniforms& at, double t_days, bool snow) const;
    /// The textures at their slots, for what is drawn until unbind().
    void bind() const;
    static void unbind();

private:
    GpuTexture colors_;  ///< by material and season (0: the theme has none)
    // The planet's map (0: none yet): the waves of the temperature and the
    // heights of the relief.
    GpuTexture waves_, heights_;
    double lapse_ = 0.0;  ///< K/m
    double year_days_ = 1.0;
    climate::SnowParams snow_;
};

}  // namespace sphorex::viewer
