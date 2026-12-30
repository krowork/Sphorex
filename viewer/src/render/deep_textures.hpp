// Sphorex Viewer — the textures of a deep planet's materials on the GPU, made
// on a thread of their own as a theme or the view asks for them.
#pragma once

#include "render/gpu_object.hpp"
#include "scene/background.hpp"
#include "scene/material_textures.hpp"

#include <memory>
#include <vector>

namespace sphorex::viewer {

class DeepTextures {
public:
    /// Those of a theme (Theme::textures()); `wanted`, they are made at once,
    /// to be there from the first frame.
    DeepTextures(std::vector<TextureSource> sources, bool wanted);

    /// Has them made, if they are not yet.
    void want();
    /// Those of another theme from now on: if they are others and `wanted`,
    /// the last stay until they are made.
    void set_sources(std::vector<TextureSource> sources, bool wanted);
    /// Before each frame is drawn: sends those made meanwhile to the GPU, if
    /// they are done.
    void update();

    /// An array of them, by material (0: none yet).
    [[nodiscard]] unsigned int array() const noexcept { return array_; }

private:
    void make();
    void load(const Texels& texels);

    std::vector<TextureSource> sources_;
    GpuTexture array_;  ///< kept once made
    std::unique_ptr<Background<Texels>> making_;
    bool remake_ = false;  ///< those being made are of another theme
};

}  // namespace sphorex::viewer
