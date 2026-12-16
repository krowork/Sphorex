#include "sphorex/terrain/deep_edits.hpp"
#include "../detail.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace sphorex::terrain {

namespace {

constexpr char kMagic[8] = {'S', 'P', 'X', 'E', 'D', 'I', 'T', 'S'};
constexpr std::uint32_t kVersion = 1;
constexpr const char* kInfoFile = "ball.info";
constexpr const char* kSuffix = ".edits";

constexpr detail::Require require{"DeepEdits"};

[[noreturn]] void fail(const std::filesystem::path& path, const char* what) {
    throw std::runtime_error("DeepEdits: " + path.string() + ": " + what);
}

/// What most of the cells hold, ties going to the higher byte.
std::uint8_t majority(const std::vector<std::uint8_t>& contents) {
    std::array<std::uint8_t, 256> counts{};
    std::uint8_t best = 0;
    for (const std::uint8_t c : contents) {
        ++counts[c];
        if (counts[c] > counts[best] || (counts[c] == counts[best] && c > best)) best = c;
    }
    return best;
}

std::string name_of(const ChunkKey& k) {
    char name[64];
    std::snprintf(name, sizeof name, "l%02u-d%02u-b%02u-g%08" PRIx32 "-p%016" PRIx64 "%s", unsigned{k.level},
                  unsigned{k.depth}, unsigned{k.base}, k.group, k.path, kSuffix);
    return name;
}

/// The chunk a file is of, if its name is one name_of() gives.
std::optional<ChunkKey> key_of(const std::string& name) {
    unsigned level = 0;
    unsigned depth = 0;
    unsigned base = 0;
    std::uint32_t group = 0;
    std::uint64_t path = 0;
    if (std::sscanf(name.c_str(), "l%2u-d%2u-b%2u-g%8" SCNx32 "-p%16" SCNx64, &level, &depth, &base, &group, &path) !=
        5) {
        return std::nullopt;
    }
    if (level > 255 || depth > 255 || base > 255) return std::nullopt;
    const ChunkKey key{path, group, static_cast<std::uint8_t>(base), static_cast<std::uint8_t>(depth),
                       static_cast<std::uint8_t>(level)};
    if (name_of(key) != name) return std::nullopt;
    return key;
}

void put(std::string& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFu));
}

std::uint64_t take(const std::string& in, std::size_t& at, int bytes) {
    std::uint64_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= std::uint64_t{static_cast<unsigned char>(in[at++])} << (8 * i);
    return value;
}

std::string header(const ChunkKey& key) {
    std::string out(kMagic, sizeof kMagic);
    put(out, kVersion, 4);
    put(out, key.path, 8);
    put(out, key.group, 4);
    put(out, key.base, 1);
    put(out, key.depth, 1);
    put(out, key.level, 1);
    put(out, 0, 1);
    return out;
}

using CellEdits = std::unordered_map<std::uint32_t, std::uint8_t>;

/// A chunk's file: its header, then how many cells are edited and each one,
/// its local index and contents, in order.
std::string encode(const ChunkKey& key, const CellEdits& edits) {
    std::vector<std::pair<std::uint32_t, std::uint8_t>> sorted(edits.begin(), edits.end());
    std::sort(sorted.begin(), sorted.end());
    std::string data = header(key);
    put(data, sorted.size(), 4);
    for (const auto& [local, value] : sorted) {
        put(data, local, 4);
        put(data, value, 1);
    }
    return data;
}

/// The edits in a chunk's file (at `path`), checked against the chunk and
/// its count of cells.
CellEdits decode(const ChunkKey& key, const std::string& data, std::uint32_t cells,
                 const std::filesystem::path& path) {
    const std::string expected = header(key);
    if (data.size() < expected.size() + 4 || data.compare(0, expected.size(), expected) != 0) {
        fail(path, "is not the edits of its chunk");
    }
    std::size_t at = expected.size();
    const auto count = static_cast<std::size_t>(take(data, at, 4));
    if (data.size() != at + count * 5) fail(path, "is cut short or too long");
    CellEdits out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto local = static_cast<std::uint32_t>(take(data, at, 4));
        const auto contents = static_cast<std::uint8_t>(take(data, at, 1));
        if (local >= cells) fail(path, "holds a cell out of its chunk");
        out[local] = contents;
    }
    return out;
}

std::string info_of(const DeepTerrain& terrain) {
    const DeepTerrainParams& p = terrain.params();
    char text[640];
    std::snprintf(text, sizeof text,
                  "sphorex deep edits %u\nradius %a\ndepth %d\nseed %" PRIu64
                  "\nplates %d %a %a\nsamples %a\ndetail %a %a %a\nsea %a\nrelief %a %a\nsurface %s\n",
                  kVersion, terrain.ball().radius(), terrain.ball().depth(), p.tectonics.seed,
                  p.tectonics.plate_count, p.tectonics.continental_fraction, p.tectonics.planet_radius_km,
                  p.tectonic_spacing_km, p.detail_wavelength_m, p.detail_amplitude_m, p.detail_gain, p.sea_level_m,
                  p.lowest_relief_m, p.highest_relief_m,
                  terrain.surface() ? terrain.surface()->name().c_str() : "rock");
    const DeepCaveParams& c = p.caves;
    char caves[320];
    std::snprintf(caves, sizeof caves, "caves %a %a %a %a %a %a %a %a %a\n", c.depth_m, c.wavelength_m, c.radius,
                  c.chambers, c.region_wavelength_m, c.region_threshold, c.roof_m, c.entrance_wavelength_m,
                  c.entrance_threshold);
    return std::string(text) + "waters " + (terrain.waters() ? terrain.waters()->name() : "none") + "\n" + caves;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) fail(path, "cannot be read");
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) fail(path, "cannot be read");
    return data;
}

/// Writes a file whole or not at all: to a file beside it, then renamed.
void write_file(const std::filesystem::path& path, const std::string& data) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) fail(temporary, "cannot be written");
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) fail(path, "cannot be written");
}

}  // namespace

DeepEdits::DeepEdits(const DeepTerrain& terrain, std::filesystem::path directory)
    : terrain_(terrain), directory_(std::move(directory)) {
    if (directory_.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(directory_, error);
    if (error || !std::filesystem::is_directory(directory_)) fail(directory_, "is not a directory");
    const DeepBall& ball = terrain_.ball();
    bool any = false;  // edits, of this ball or not
    for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
        if (!entry.is_regular_file()) continue;
        const std::optional<ChunkKey> key = key_of(entry.path().filename().string());
        if (!key) continue;
        any = true;
        if (!ball.is_chunk(*key)) continue;
        on_disk_.insert(*key);
        if (key->level == 0) count_touched(*key, +1);
    }
    // The edits are kept against this terrain: they would not fit another.
    // Without any, the folder is taken for this one.
    const std::filesystem::path info = directory_ / kInfoFile;
    const std::string mine = info_of(terrain_);
    const bool exists = std::filesystem::exists(info);
    if (!exists || read_file(info) != mine) {
        if (exists && any) fail(info, "is for another ball");
        write_file(info, mine);
    }
}

std::filesystem::path DeepEdits::file_of(const ChunkKey& key) const { return directory_ / name_of(key); }

DeepEdits::Overrides DeepEdits::read(const ChunkKey& key) const {
    const std::filesystem::path path = file_of(key);
    return decode(key, read_file(path), terrain_.ball().cell_count(key), path);
}

const DeepEdits::Overrides* DeepEdits::find(const ChunkKey& key) const {
    const auto found = loaded_.find(key);
    if (found != loaded_.end()) return &found->second;
    if (on_disk_.erase(key) == 0) return nullptr;
    return &loaded_.emplace(key, read(key)).first->second;
}

DeepEdits::Overrides& DeepEdits::get(const ChunkKey& key) {
    if (find(key) == nullptr) loaded_.emplace(key, Overrides{});
    return loaded_.at(key);
}

void DeepEdits::count_touched(const ChunkKey& key, int change) {
    const DeepBall& ball = terrain_.ball();
    ChunkKey k = key;
    for (;;) {
        if (change > 0) {
            ++touched_[k];
        } else {
            const auto found = touched_.find(k);
            if (--found->second == 0) touched_.erase(found);
        }
        if (k.level == kMaxChunkLevel) break;
        k = ball.parent_chunk(k);
    }
}

std::optional<std::uint8_t> DeepEdits::override_of(const ChunkCell& cell) const {
    const Overrides* overrides = find(cell.key);
    if (overrides == nullptr) return std::nullopt;
    const auto found = overrides->find(cell.local);
    if (found == overrides->end()) return std::nullopt;
    return found->second;
}

std::uint8_t DeepEdits::contents_locked(const ChunkCell& cell, DeepMaterial terrain) const {
    return override_of(cell).value_or(static_cast<std::uint8_t>(terrain));
}

void DeepEdits::store_locked(const ChunkCell& cell, std::uint8_t value, DeepMaterial terrain) {
    Overrides& overrides = get(cell.key);
    const bool had = !overrides.empty();
    if (value == static_cast<std::uint8_t>(terrain)) {
        overrides.erase(cell.local);
    } else {
        overrides[cell.local] = value;
    }
    unsaved_.insert(cell.key);
    if (cell.key.level == 0 && had != !overrides.empty()) count_touched(cell.key, had ? -1 : +1);
}

std::uint8_t DeepEdits::contents(const ChunkCell& cell) const {
    require(terrain_.ball().is_chunk_cell(cell), "contents: not a cell of a chunk of the ball");
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (const std::optional<std::uint8_t> edited = override_of(cell)) return *edited;
    }
    // The terrain's, unlocked: it may take a while.
    return static_cast<std::uint8_t>(terrain_.material(cell));
}

std::optional<std::uint8_t> DeepEdits::edit(const DeepCellId& id) const {
    const ChunkCell cell = terrain_.ball().cell_of(id);
    const std::lock_guard<std::mutex> lock(mutex_);
    return override_of(cell);
}

std::vector<CellChange> DeepEdits::set(const DeepCellId& id, std::uint8_t contents) {
    const DeepBall& ball = terrain_.ball();
    require(ball.is_cell(id), "set: not a cell of the ball");
    const std::lock_guard<std::mutex> lock(mutex_);

    std::vector<CellChange> changes;
    ChunkCell cell = ball.cell_of(id);
    const DeepMaterial terrain = terrain_.material(cell);
    if (contents_locked(cell, terrain) == contents) return changes;
    store_locked(cell, contents, terrain);
    changes.push_back({cell, contents});

    while (cell.key.level < kMaxChunkLevel) {
        const ChunkCell parent = ball.parent_cell(cell);
        std::vector<ChunkCell> cells = ball.child_cells(parent);
        cells.push_back(parent);
        const std::vector<DeepMaterial> generated = terrain_.materials(cells);
        std::vector<std::uint8_t> with;
        std::vector<std::uint8_t> without;
        for (std::size_t i = 0; i + 1 < cells.size(); ++i) {
            with.push_back(contents_locked(cells[i], generated[i]));
            without.push_back(static_cast<std::uint8_t>(generated[i]));
        }
        const DeepMaterial own = generated.back();
        const std::uint8_t most = majority(with);
        const std::uint8_t value = most == majority(without) ? static_cast<std::uint8_t>(own) : most;
        if (contents_locked(parent, own) == value) break;
        store_locked(parent, value, own);
        changes.push_back({parent, value});
        cell = parent;
    }
    return changes;
}

void DeepEdits::apply(ChunkCells& cells) const {
    const DeepBall& ball = terrain_.ball();
    require(ball.is_chunk(cells.key), "apply: not a chunk of the ball");
    const std::lock_guard<std::mutex> lock(mutex_);
    const Overrides* overrides = find(cells.key);
    if (overrides == nullptr || overrides->empty()) return;
    if (cells.is_uniform()) cells.cells.assign(ball.cell_count(cells.key), cells.uniform);
    require(cells.cells.size() == ball.cell_count(cells.key), "apply: the cells are not as many as the chunk's");
    for (const auto& [local, value] : *overrides) cells.cells[local] = value;
    cells.compact();
}

void DeepEdits::apply(ChunkHalo& halo, const ChunkGeometry& g) const {
    const DeepBall& ball = terrain_.ball();
    const ChunkKey& key = g.key;
    const auto columns = static_cast<std::uint32_t>(g.columns.size());
    const std::uint32_t layers = g.layers();
    require(ball.is_chunk(key) && (halo.above.empty() || halo.above.size() == columns) &&
                (halo.below.empty() || halo.below.size() == columns) &&
                halo.sides.size() == halo.across.size() * layers,
            "apply: the halo is not the chunk's");
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto put = [&](const ChunkKey& k, std::uint32_t local, std::uint8_t& contents) {
        if (const std::optional<std::uint8_t> edited = override_of({k, local})) contents = *edited;
    };
    const auto [band_first, band_end] = ball.band(key.depth);
    // Over and under, in the chunks of the band next to it.
    if (!halo.above.empty() && g.end_shell < band_end) {
        ChunkKey over = key;
        ++over.group;
        for (std::uint32_t j = 0; j < columns; ++j) put(over, j, halo.above[j]);
    }
    if (!halo.below.empty() && g.first_shell > band_first) {
        ChunkKey under = key;
        --under.group;
        for (std::uint32_t j = 0; j < columns; ++j) put(under, (kChunkLayers - 1) * columns + j, halo.below[j]);
    }
    for (std::size_t i = 0; i < halo.across.size(); ++i) {
        const ChunkCell& across = halo.across[i];
        for (std::uint32_t l = 0; l < layers; ++l) {
            put(across.key, across.local + l * across.key.columns(), halo.sides[i * layers + l]);
        }
    }
}

bool DeepEdits::touches(const ChunkKey& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return touched_.contains(key);
}

ChunkClassifier DeepEdits::classifier() const {
    return [this](const ChunkBounds& b) { return touches(b.key) ? ChunkFill::Mixed : terrain_.classify(b); };
}

std::size_t DeepEdits::edit_count() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const auto& [key, overrides] : loaded_) {
        if (key.level == 0) count += overrides.size();
    }
    return count;
}

std::size_t DeepEdits::unsaved() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return unsaved_.size();
}

void DeepEdits::save() {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (directory_.empty()) return;
    // In order, so that the files are written the same way every time.
    std::vector<ChunkKey> keys(unsaved_.begin(), unsaved_.end());
    std::sort(keys.begin(), keys.end());
    for (const ChunkKey& key : keys) {
        const Overrides& overrides = loaded_.at(key);
        const std::filesystem::path path = file_of(key);
        if (overrides.empty()) {
            std::error_code error;
            std::filesystem::remove(path, error);
            if (error) fail(path, "cannot be removed");
        } else {
            write_file(path, encode(key, overrides));
        }
        unsaved_.erase(key);
    }
}

}  // namespace sphorex::terrain
