#include "scene/extension.hpp"

#include <stdexcept>

namespace sphorex::viewer {

const Extension& extension() {
    static const Extension made = [] {
        Extension e = make_extension();
        if (e.materials.size() > kMostOwnLooks) {
            throw std::invalid_argument("the viewer's extension has more than " + std::to_string(kMostOwnLooks) +
                                        " materials");
        }
        return e;
    }();
    return made;
}

std::string material_name(terrain::DeepMaterial material, const OwnLooks& own) {
    if (terrain::is_own_material(material)) {
        const std::size_t n = static_cast<std::size_t>(material) - terrain::kFirstOwnMaterial;
        if (n < own.size()) return own[n].name;
    }
    return terrain::to_string(material);
}

}  // namespace sphorex::viewer
