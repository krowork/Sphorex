#include "render/screenshot.hpp"

#include <raylib.h>

#include <cstdio>

namespace sphorex::viewer {

bool save_screenshot(const std::string& path) {
    Image image = LoadImageFromScreen();
    const bool saved = image.data != nullptr && ExportImage(image, path.c_str());
    UnloadImage(image);
    if (saved) std::printf("screenshot: %s\n", path.c_str());
    else std::fprintf(stderr, "screenshot: cannot write %s\n", path.c_str());
    return saved;
}

}  // namespace sphorex::viewer
