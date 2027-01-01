// Tests of what is kept in a cache on disk, and what of it is removed.
#include "test_framework.hpp"

#include "../src/sphorex/disk_cache.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <string_view>

using namespace sphorex::detail;
namespace fs = std::filesystem;

namespace {

struct TemporaryDirectory {
    fs::path path;

    TemporaryDirectory() {
        std::random_device random;
        path = fs::temp_directory_path() /
               ("sphorex_disk_cache_" + std::to_string(random()) + std::to_string(random()));
        fs::create_directories(path);
    }
    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void set_age(const fs::path& path, int hours) {
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(hours));
}

/// A file of a cache of 1000 bytes, last used so many hours ago.
fs::path put(const fs::path& folder, const std::string& kind, std::uint64_t key, int hours) {
    CacheWriter out("sphorex deep " + kind + "\n");
    out.put(key);
    std::string bytes = out.bytes();
    bytes.resize(1000);
    const fs::path path = folder / cache_name("deep-" + kind + "-", key);
    CHECK(write_whole_file(path, bytes));
    set_age(path, hours);
    return path;
}

enum class From { Made, MadeAndCached, Cached };
struct NumberFormat {
    static constexpr std::string_view kMagic = "sphorex deep numbers\n", kPrefix = "deep-numbers-";
    static constexpr From kMade = From::Made, kMadeAndCached = From::MadeAndCached, kCached = From::Cached;
    void encode(CacheWriter& out, int number) const { out.put(number); }
    [[nodiscard]] std::optional<int> decode(CacheReader& in) const {
        int number = 0;
        return in.get(number) ? std::optional(number) : std::nullopt;
    }
};

}  // namespace

TEST_CASE(disk_cache_removes_what_is_unused_the_longest) {
    const TemporaryDirectory folder;
    // Of several kinds, by their use alone.
    const fs::path oldest = put(folder.path, "waters", 1, 50), old = put(folder.path, "valleys", 2, 40);
    const fs::path recent = put(folder.path, "pieces", 3, 30), last = put(folder.path, "waters", 4, 20);
    trim_cache(folder.path, last, 4000);  // they fit
    CHECK(fs::exists(oldest) && fs::exists(old) && fs::exists(recent) && fs::exists(last));
    trim_cache(folder.path, last, 2999);
    CHECK(!fs::exists(oldest) && !fs::exists(old) && fs::exists(recent) && fs::exists(last));
    // What was just kept stays, though it is the oldest and too large alone.
    trim_cache(folder.path, recent, 10);
    CHECK(fs::exists(recent) && !fs::exists(last));
    trim_cache(folder.path / "none", recent, 10);  // no such folder
}

TEST_CASE(disk_cache_removes_nothing_of_others) {
    const TemporaryDirectory folder;
    const fs::path cached = put(folder.path, "waters", 1, 10);
    const std::string bytes = *read_whole_file(cached);
    const auto other = [&](const fs::path& name, const std::string& holds) {
        CHECK(write_whole_file(folder.path / name, holds));
        set_age(folder.path / name, 99);
        return folder.path / name;
    };
    const fs::path kept[] = {
        other("notes.txt", "mine"),
        other("deep-waters-notes.bin", bytes),                    // not named by its key
        other(cache_name("deep-waters-", 2), bytes),              // by another's
        other(cache_name("deep-valleys-", 1), bytes),             // of another kind
        other(cache_name("deep-waters-", 3), "mine, not a cache's"),
        other(cache_name("deep-waters-", 4), ""),
        other("deep-edits.bin", "sphorex deep edits 1\nradius 1\n"),
        other(fs::path("within") / cache_name("deep-waters-", 1), bytes),  // in a folder in it
    };
    trim_cache(folder.path, folder.path / "none", 0);
    CHECK(!fs::exists(cached));
    for (const fs::path& path : kept) CHECK(fs::exists(path));
}

TEST_CASE(disk_cache_marks_what_it_reads_as_used) {
    const TemporaryDirectory folder;
    From from = From::Made;
    const auto get = [&](std::uint64_t key) {
        return load_or_make(NumberFormat{}, folder.path, &from, [&] { return key; }, [] { return 7; },
                            [](int number) { return number; });
    };
    CHECK(get(1) == 7 && from == From::MadeAndCached);
    CHECK(get(2) == 7 && from == From::MadeAndCached);
    const fs::path one = folder.path / cache_name("deep-numbers-", 1), two = folder.path / cache_name("deep-numbers-", 2);
    CHECK(is_cache_file(one) && is_cache_file(two));
    set_age(one, 50);
    set_age(two, 40);
    CHECK(get(1) == 7 && from == From::Cached);
    CHECK(fs::last_write_time(one) > fs::last_write_time(two));
    trim_cache(folder.path, folder.path / "none", fs::file_size(one));
    CHECK(fs::exists(one) && !fs::exists(two));
}
