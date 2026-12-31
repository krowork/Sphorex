#include "piece_models.hpp"

#include "../detail.hpp"
#include "../disk_cache.hpp"
#include "../parallel.hpp"

#include "sphorex/random.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace sphorex::procgen {

using surface::Biome;
using terrain::CoverCell;
using terrain::DeepMaterial;

namespace {

/// Another when the library's designs, or how they are made cells, change: the
/// models kept before are then made again.
constexpr std::uint64_t kDesigns = 1;
/// The same models on every planet, for the cache to serve them all.
constexpr std::uint64_t kSeed = 0x5b17;

using Kept = std::vector<PieceModel>;
enum class Source : std::uint8_t { Made, MadeAndCached, Cache };

struct KeptFormat {
    static constexpr std::string_view kMagic = "sphorex deep pieces\n", kPrefix = "deep-pieces-";
    static constexpr Source kMade = Source::Made, kMadeAndCached = Source::MadeAndCached, kCached = Source::Cache;
    std::size_t count;  ///< of the models there must be
    double cell;

    void encode(detail::CacheWriter& out, const Kept& kept) const {
        std::size_t bytes = 0;
        for (const PieceModel& m : kept) bytes += 32 + 4 * m.first.size() + 5 * m.runs.size();
        out.reserve(bytes);
        for (const PieceModel& m : kept) {
            out.put(m.half);
            out.put(std::uint64_t{m.runs.size()});
            out.put(std::span<const std::uint32_t>(m.first));
            for (const PieceModel::Run& run : m.runs) {
                out.put(run.from);
                out.put(run.count);
                out.put(static_cast<std::uint8_t>(run.material));
            }
        }
    }

    [[nodiscard]] std::optional<Kept> decode(detail::CacheReader& in) const {
        Kept kept(count);
        for (PieceModel& m : kept) {
            std::uint64_t runs = 0;
            m.cell = cell;
            if (!in.get(m.half) || m.half < 0 || m.half > 10'000 || !in.get(runs) || runs > in.left()) return std::nullopt;
            const std::size_t columns = m.across() * m.across();
            if ((columns + 1) * sizeof(std::uint32_t) > in.left()) return std::nullopt;
            m.first.resize(columns + 1);
            if (!in.get(std::span<std::uint32_t>(m.first)) || m.first.front() != 0 || m.first.back() != runs ||
                !std::ranges::is_sorted(m.first)) {
                return std::nullopt;
            }
            m.runs.resize(runs);
            for (PieceModel::Run& run : m.runs) {
                std::uint8_t material = 0;
                if (!in.get(run.from) || !in.get(run.count) || !in.get(material)) return std::nullopt;
                run.material = static_cast<DeepMaterial>(material);
            }
        }
        return in.left() == 0 ? std::optional(std::move(kept)) : std::nullopt;
    }
};

}  // namespace

PieceModels::PieceModels(const PieceCatalogue& pieces, double cell_m, bool leaf_gaps)
    : pieces_(pieces), leaf_gaps_(leaf_gaps) {
    if (!(cell_m > 0.0 && cell_m < kModelledM)) return;
    model_cell_ = cell_m;
    while (model_cell_ < kFinestM) model_cell_ *= 2.0;
}

PieceModels::Key PieceModels::key_of(const GroundPiece& piece, PieceKind kind, TreeAge age, bool bare, std::uint64_t seed) {
    return {kind, piece.aged ? static_cast<std::uint8_t>(age) : static_cast<std::uint8_t>(derive_seed(seed, 7) % kShapes),
            bare};
}

PieceModels::Entry& PieceModels::entry(const Key& key) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::unique_ptr<Entry>& at = entries_[key];
    if (!at) at = std::make_unique<Entry>();
    return *at;
}

const PieceShape& PieceModels::shape_of(const Key& key, Entry& entry) const {
    std::call_once(entry.shaped, [&] {
        const GroundPiece& of = pieces_.piece(key.kind);
        // A tree without its leaves is drawn as with them.
        const std::uint64_t seed = derive_seed(derive_seed(kSeed, static_cast<std::uint64_t>(key.kind)), key.which);
        Random random(seed);
        // The rows of hedges are turned to their line from the east.
        modelling::Piece piece = of.aged   ? of.aged(random, static_cast<TreeAge>(key.which), key.bare)
                                 : key.bare ? of.bare(random)
                                            : of.design(random, 0.0);
        piece.reach = std::min(piece.reach, of.reach_m);
        piece.height = std::min(piece.height, of.height_m);
        entry.shape = std::make_shared<const PieceShape>(piece_shape(std::move(piece), seed, leaf_gaps_));
    });
    return *entry.shape;
}

const PieceModel& PieceModels::model_of(const Key& key, Entry& entry) const {
    std::call_once(entry.modelled, [&] {
        entry.model = std::make_shared<const PieceModel>(piece_model(shape_of(key, entry), model_cell_));
    });
    return *entry.model;
}

std::vector<CoverCell> PieceModels::cells(const Key& key, const DeepBall& ball, const Vec3& foot, double turn,
                                          int level) const {
    Entry& of = entry(key);
    if (model_cell_ > 0.0 && std::ldexp(ball.shell_thickness(), level) < kModelledM) {
        return model_cells(ball, model_of(key, of), foot, turn, level);
    }
    return shape_cells(ball, shape_of(key, of), foot, turn, level);
}

std::vector<PieceModels::Key> PieceModels::all_that_grow() const {
    std::vector<Key> out;
    const auto add = [&](PieceKind kind, std::optional<TreeAge> age) {
        const GroundPiece& of = pieces_.piece(kind);
        for (std::size_t i = 0; i < (of.aged ? kTreeAges : std::size_t{kShapes}); ++i) {
            if (of.aged && age && static_cast<std::size_t>(*age) != i) continue;
            out.push_back({kind, static_cast<std::uint8_t>(i), false});
            if (of.bare) out.push_back({kind, static_cast<std::uint8_t>(i), true});
        }
    };
    for (std::size_t b = 0; b < surface::kBiomeCount; ++b) {
        for (const bool great : {false, true}) {
            for (const Growth& g : pieces_.growths(static_cast<Biome>(b), great)) {
                add(g.kind, g.age);
                // What GroundCover puts in their place by the cold.
                if (g.kind == PieceKind::Spruce) add(PieceKind::SnowySpruce, g.age);
                if (g.kind == PieceKind::SnowyBoulder) add(PieceKind::MossyBoulder, {});
            }
        }
    }
    std::ranges::sort(out);
    const auto twice = std::ranges::unique(out);
    out.erase(twice.begin(), twice.end());
    return out;
}

void PieceModels::prepare(const std::filesystem::path& cache, ProgressSpan progress) const {
    if (model_cell_ <= 0.0) return;
    std::vector<Key> keys = all_that_grow();
    // The library's first: only they are kept on disk.
    const auto own = std::ranges::stable_partition(keys, [](const Key& k) { return !is_own_piece(k.kind); });
    const std::size_t library = keys.size() - own.size();
    // Each on its thread, one by one: the largest take a hundred times as long.
    const auto make = [&](std::size_t from, std::size_t to, ProgressSpan part) {
        detail::for_each_item(to - from, [&](std::size_t i) { (void)model_of(keys[from + i], entry(keys[from + i])); }, part);
    };
    const double share = static_cast<double>(library) / static_cast<double>(std::max<std::size_t>(keys.size(), 1));
    Source source{};
    const auto key = [&] {
        detail::Fnv1a h;
        h.add(kDesigns);
        h.add(model_cell_);
        h.add(std::uint64_t{leaf_gaps_ ? 1u : 0u});
        for (std::size_t i = 0; i < library; ++i) {
            h.add(std::uint64_t{static_cast<std::uint8_t>(keys[i].kind)} << 16 | std::uint64_t{keys[i].which} << 8 |
                  std::uint64_t{keys[i].bare ? 1u : 0u});
        }
        return h.value();
    };
    const auto made = [&] {
        make(0, library, progress.part(0.0, share));
        Kept kept;
        kept.reserve(library);
        for (std::size_t i = 0; i < library; ++i) kept.push_back(*entry(keys[i]).model);
        return kept;
    };
    const auto take = [&](Kept kept) {
        for (std::size_t i = 0; i < library; ++i) {
            Entry& of = entry(keys[i]);
            std::call_once(of.modelled, [&] { of.model = std::make_shared<const PieceModel>(std::move(kept[i])); });
        }
        return true;
    };
    (void)detail::load_or_make(KeptFormat{library, model_cell_}, cache, &source, key, made, take);
    make(library, keys.size(), progress.part(share, 1.0));
}

}  // namespace sphorex::procgen
