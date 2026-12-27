// What the files of the caches must be named by and begin with, worked out
// here again from the public headers: were a key to change by mistake,
// everyone's caches would be made again.
#pragma once

#include <sphorex/math_geo.hpp>
#include <sphorex/terrain.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace sphorex_test {

/// FNV-1a over the bytes of numbers.
struct KeyBytes {
    std::uint64_t value = 0xcbf29ce484222325ull;

    template <class T>
        requires std::is_arithmetic_v<T>
    void add(T v) {
        unsigned char bytes[sizeof v];
        std::memcpy(bytes, &v, sizeof v);
        for (const unsigned char b : bytes) value = (value ^ b) * 0x100000001b3ull;
    }
    void add(const sphorex::Vec3& v) {
        add(v.x);
        add(v.y);
        add(v.z);
    }
    void add_volcanoes(const sphorex::terrain::TectonicPlanet& planet) {
        for (const sphorex::terrain::Volcano& v : planet.volcanoes()) {
            add(v.center);
            add(v.top_km);
            add(v.width_km);
        }
    }
};

/// The places whose ground goes into a key.
inline std::vector<sphorex::Vec3> key_places(int count) {
    std::vector<sphorex::Vec3> out;
    for (int i = 0; i < count; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(1.0 - z * z), a = 2.399963229728653 * i;
        out.push_back({r * std::cos(a), r * std::sin(a), z});
    }
    return out;
}

/// Whether a cache has the file of a key, which begins with `magic` and it.
inline bool holds_key(const std::filesystem::path& cache, const std::string& prefix, std::string_view magic,
                      std::uint64_t key) {
    char digits[17];
    std::snprintf(digits, sizeof digits, "%016llx", static_cast<unsigned long long>(key));
    std::ifstream in(cache / (prefix + digits + ".bin"), std::ios::binary);
    std::string start(magic.size() + sizeof key, '\0');
    if (!in.read(start.data(), static_cast<std::streamsize>(start.size()))) return false;
    return start.starts_with(magic) && std::memcmp(start.data() + magic.size(), &key, sizeof key) == 0;
}

}  // namespace sphorex_test
