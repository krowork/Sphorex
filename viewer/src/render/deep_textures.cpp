// The textures of the materials: see deep_textures.hpp.
#include "render/deep_textures.hpp"

#include "render/gl_calls.hpp"

#include <utility>

namespace sphorex::viewer {

DeepTextures::DeepTextures(std::vector<TextureSource> sources, bool wanted) : sources_(std::move(sources)) {
    if (wanted) load(make_material_textures(sources_));
}

void DeepTextures::want() {
    if (array_ == 0 && !making_) make();
}

void DeepTextures::set_sources(std::vector<TextureSource> sources, bool wanted) {
    if (sources == sources_) return;
    sources_ = std::move(sources);
    if (making_) {
        remake_ = true;  // once those are done
    } else if (wanted) {
        make();
    } else {
        array_ = GpuTexture();  // made when they are asked for
    }
}

void DeepTextures::make() {
    making_ = std::make_unique<Background<Texels>>(
        [sources = sources_](ProgressSpan) { return make_material_textures(sources); });
}

void DeepTextures::load(const Texels& texels) {
    array_ = GpuTexture(load_texture_array(kTextureSize, static_cast<int>(texels.size() / kTextureBytes), texels.data()));
}

void DeepTextures::update() {
    if (!making_ || !making_->done()) return;
    const auto made = std::move(making_);
    if (std::exchange(remake_, false)) {  // of a theme that is no longer
        make();
        return;
    }
    load(made->take());
}

}  // namespace sphorex::viewer
