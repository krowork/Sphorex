// Sphorex — things kept in a cache on disk, each in a file named by a key of
// what it is made from (not part of the public headers).
#pragma once

#include "whole_files.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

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

/// What the files of a cache may take in all: those of some five planets like
/// the Earth, of 450 MB each.
inline constexpr std::uintmax_t kCacheBytes = std::uintmax_t{2} << 30;

/// The name of the file of a key.
inline std::string cache_name(std::string_view prefix, std::uint64_t key) {
    char digits[17];
    std::snprintf(digits, sizeof digits, "%016llx", static_cast<unsigned long long>(key));
    return std::string(prefix) + digits + ".bin";
}

/// Is a file one of a cache's, of any kind and version? The folder is the
/// user's to choose and may hold others: it must begin as they do ("sphorex
/// deep …", a line, and its key) and be named by the key it holds.
inline bool is_cache_file(const std::filesystem::path& path) {
    constexpr std::string_view kStart = "sphorex deep ";
    const std::string name = path.filename().string();
    if (!name.starts_with("deep-") || !name.ends_with(".bin")) return false;
    std::ifstream in(path, std::ios::binary);
    std::string start(64, '\0');
    in.read(start.data(), static_cast<std::streamsize>(start.size()));
    start.resize(static_cast<std::size_t>(in.gcount()));
    const std::size_t line = start.find('\n');
    std::uint64_t key = 0;
    if (!start.starts_with(kStart) || line == std::string::npos || start.size() < line + 1 + sizeof key) return false;
    std::memcpy(&key, start.data() + line + 1, sizeof key);
    std::string prefix = "deep-" + start.substr(kStart.size(), line - kStart.size()) + "-";
    return name == cache_name(prefix, key);
}

/// Marks a file of a cache as used now, by its time: what goes by it
/// (trim_cache()) is the last use, not when it was made. Nothing if it cannot.
inline void mark_used(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), error);
}

/// Removes the files of a cache unused for the longest, until the rest take
/// `most` bytes or less. Never `kept`, however large, nor what is not a
/// cache's (is_cache_file()). One that cannot be removed stays.
inline void trim_cache(const std::filesystem::path& folder, const std::filesystem::path& kept, std::uintmax_t most) {
    struct File {
        std::filesystem::path path;
        std::uintmax_t bytes = 0;
        std::filesystem::file_time_type used;
    };
    std::vector<File> files;
    std::uintmax_t total = 0;
    std::error_code error;
    for (std::filesystem::directory_iterator at(folder, error), end; !error && at != end; at.increment(error)) {
        std::error_code unread;
        if (!at->is_regular_file(unread) || at->is_symlink(unread) || !is_cache_file(at->path())) continue;
        File file{at->path(), at->file_size(unread), {}};
        if (!unread) file.used = at->last_write_time(unread);
        if (unread) continue;  // gone meanwhile
        total += file.bytes;
        if (file.path.filename() != kept.filename()) files.push_back(std::move(file));
    }
    std::ranges::sort(files, {}, &File::used);
    for (const File& file : files) {
        if (total <= most) return;
        if (std::filesystem::remove(file.path, error)) total -= file.bytes;
    }
}

/// What `build` makes of the data kept in `folder`, or of what `make` gives,
/// which is then kept there. With no folder nothing is kept, nor is the key
/// asked for. A file that is not whole, not of the key, or that `build`
/// refuses (std::invalid_argument) is made again and written over; one that
/// cannot be written only leaves the data uncached. Once one is written, those
/// of the folder unused for the longest go if all take more than kCacheBytes.
/// `source`, if any, is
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
    const std::filesystem::path path = folder / cache_name(Format::kPrefix, key);
    if (const std::optional<std::string> file = read_whole_file(path); file && file->starts_with(Format::kMagic)) {
        CacheReader in(std::string_view(*file).substr(Format::kMagic.size()));
        std::uint64_t found = 0;
        if (in.get(found) && found == key) {
            if (auto data = format.decode(in)) {
                try {
                    auto built = build(std::move(*data));
                    tell(Format::kCached);
                    mark_used(path);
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
        if (write_whole_file(path, out.bytes())) {
            tell(Format::kMadeAndCached);
            trim_cache(folder, path, kCacheBytes);
        }
    }
    return build(std::move(data));
}

}  // namespace sphorex::detail
