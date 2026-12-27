// Sphorex — things kept in a cache on disk, each in a file named by a key of
// what it is made from (not part of the public headers).
#pragma once

#include "whole_files.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace sphorex::detail {

/// Puts values one after another, in the machine's own bytes (a cache is for
/// the machine that made it).
class CacheWriter {
public:
    explicit CacheWriter(std::string_view start) : out_(start) {}
    void reserve(std::size_t more) { out_.reserve(out_.size() + more); }
    template <class T>
        requires std::is_arithmetic_v<T>
    void put(T v) {
        out_.append(reinterpret_cast<const char*>(&v), sizeof v);
    }
    template <class T>
        requires std::is_arithmetic_v<T>
    void put(std::span<const T> values) {
        out_.append(reinterpret_cast<const char*>(values.data()), values.size_bytes());
    }
    [[nodiscard]] const std::string& bytes() const { return out_; }

private:
    std::string out_;
};

/// Reads them back; false once any is missing.
class CacheReader {
public:
    explicit CacheReader(std::string_view data) : data_(data) {}
    template <class T>
        requires std::is_arithmetic_v<T>
    bool get(T& v) {
        return get(std::span<T>(&v, 1));
    }
    template <class T>
        requires std::is_arithmetic_v<T>
    bool get(std::span<T> values) {
        if (data_.size() < values.size_bytes()) return false;
        if (!values.empty()) std::memcpy(values.data(), data_.data(), values.size_bytes());
        data_.remove_prefix(values.size_bytes());
        return true;
    }
    /// Bytes not read yet: no count in a sound file is of more.
    [[nodiscard]] std::size_t left() const { return data_.size(); }

private:
    std::string_view data_;
};

/// What `build` makes of the data kept in `folder`, or of what `make` gives,
/// which is then kept there. With no folder nothing is kept, nor is the key
/// asked for. A file that is not whole, not of the key, or that `build`
/// refuses (std::invalid_argument) is made again and written over; one that
/// cannot be written only leaves the data uncached. `source`, if any, is
/// told which it was.
///
/// The Format says what a file is: its kMagic (what it begins with, before
/// the key), its kPrefix (what its name does), encode(CacheWriter&, data),
/// decode(CacheReader&) → an optional of the data, and the Source values
/// kMade, kMadeAndCached and kCached.
template <class Format, class Source, class KeyOf, class Make, class Build>
auto load_or_make(const Format& format, const std::filesystem::path& folder, Source* source, KeyOf&& key_of,
                  Make&& make, Build&& build) -> decltype(build(make())) {
    const auto tell = [&](Source s) {
        if (source != nullptr) *source = s;
    };
    tell(Format::kMade);
    if (folder.empty()) return build(make());

    const std::uint64_t key = key_of();
    char digits[17];
    std::snprintf(digits, sizeof digits, "%016llx", static_cast<unsigned long long>(key));
    const std::filesystem::path path = folder / (std::string(Format::kPrefix) + digits + ".bin");
    if (const std::optional<std::string> file = read_whole_file(path); file && file->starts_with(Format::kMagic)) {
        CacheReader in(std::string_view(*file).substr(Format::kMagic.size()));
        std::uint64_t found = 0;
        if (in.get(found) && found == key) {
            if (auto data = format.decode(in)) {
                try {
                    auto built = build(std::move(*data));
                    tell(Format::kCached);
                    return built;
                } catch (const std::invalid_argument&) {
                    // Not sound after all: made again, and written over.
                }
            }
        }
    }
    auto data = make();
    {
        CacheWriter out(Format::kMagic);
        out.put(key);
        format.encode(out, data);
        if (write_whole_file(path, out.bytes())) tell(Format::kMadeAndCached);
    }
    return build(std::move(data));
}

}  // namespace sphorex::detail
