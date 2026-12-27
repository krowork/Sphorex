#include "ui/theme_picture.hpp"

#include <raylib.h>

#include <memory>
#include <stdexcept>
#include <string>

namespace sphorex::viewer {

Texels read_theme_picture(const std::filesystem::path& path) {
    const std::string name = path.string();
    if (!FileExists(name.c_str())) throw std::invalid_argument("no picture " + name);
    Image image = LoadImage(name.c_str());
    const auto unload = [](Image* i) { UnloadImage(*i); };
    const std::unique_ptr<Image, decltype(unload)> unloaded(&image, unload);
    if (image.data == nullptr) throw std::invalid_argument("cannot read the picture " + name);
    if (image.width != image.height) {
        throw std::invalid_argument("the picture " + name + " is not square (" + std::to_string(image.width) + " x " +
                                    std::to_string(image.height) + ")");
    }
    ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (image.width < kTextureSize) ImageResizeNN(&image, kTextureSize, kTextureSize);
    if (image.width > kTextureSize) ImageResize(&image, kTextureSize, kTextureSize);
    // The first row of a texture is its lowest on a wall.
    ImageFlipVertical(&image);
    const auto* const bytes = static_cast<const unsigned char*>(image.data);
    return Texels(bytes, bytes + kTextureBytes);
}

}  // namespace sphorex::viewer
