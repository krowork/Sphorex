#include "scene/minimap.hpp"

#include "scene/deep_camera.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace sphorex::viewer {

namespace {

using Color = MinimapColors::Color;

/// Of the materials of one's own without a look (as material_colors.hpp).
constexpr Color kPlain{0.60f, 0.60f, 0.62f};
/// Water hides its bed over about this depth, and is darkest over about this
/// one, by this much (m).
constexpr double kClearM = 2.5;
constexpr double kDarkM = 1'500.0;
constexpr double kDarkest = 0.55;
/// The slopes are shaded as if this many times steeper; in larger pixels,
/// where the relief is flatter, more: as this power of their size.
constexpr double kSteeper = 1.2;
constexpr double kSteeperPower = 0.25;
/// The light, from the north-west and this high: its parts to the east, to
/// the north and up.
constexpr Vec3 kLight{-0.5, 0.5, 0.7071067811865476};
/// What is in the shade, and what the light adds on level ground: so that
/// the slopes that face it are not over the brightest, white snow either.
constexpr double kShade = 0.30;
constexpr double kLit = 0.50;
/// The snow slides off slopes steeper than the first (the cosine), and lies
/// whole from the second on (as in deep.frag).
constexpr double kSnowSlope = 0.45, kSnowFlat = 0.75;

Color mix(const Color& a, const Color& b, double share) {
    const auto s = static_cast<float>(share);
    return {a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, a[2] + (b[2] - a[2]) * s};
}

long season_step(const MinimapAsk& ask) {
    return ask.seasons ? std::lround(std::floor(ask.t_days / ask.seasons->year_days * Minimap::kSeasonSteps)) : 0;
}

/// Does `row` for each of the rows from `first` to before `end`, some at once
/// on the threads of `pool` (null: one after another), until `stop` is set.
/// Returns once all are done.
template <class Row>
void for_rows(int first, int end, WorkPool* pool, const std::atomic<bool>& stop, const Row& row) {
    std::atomic<int> next{first};
    const auto one = [&] {
        if (stop.load(std::memory_order_relaxed)) return false;
        const int j = next.fetch_add(1);
        if (j >= end) return false;
        row(j);
        return true;
    };
    const std::optional<WorkPool::Id> helping = pool ? std::optional(pool->add(0, one)) : std::nullopt;
    while (one()) {}
    if (helping) pool->remove(*helping);  // waits for the rows they are at
}

/// The colours of the ground of an ask.
class Ground {
public:
    explicit Ground(const MinimapAsk& ask)
        : ask_(ask), turn_(ask.seasons ? year_turn(ask.t_days, ask.seasons->year_days) : std::array{1.0, 0.0}) {}

    /// Dry, or the bed of some water, which no snow lies on.
    [[nodiscard]] Color operator()(const Vec3& dir, double elevation_m, const Vec3& normal, bool dry) const {
        const auto top = static_cast<std::size_t>(ask_.terrain->layers(dir, elevation_m, normal).top);
        const MinimapColors& colors = *ask_.colors;
        if (!ask_.seasons) return colors.all_year[top];
        const SeasonMap& map = *ask_.seasons;
        const SeasonWave wave = map.at(dir);
        const SeasonShares s = season_shares(wave, elevation_m, map.lapse_k_per_km, turn_);
        const std::array<double, 4> shares{s.spring, s.summer, s.autumn, s.winter};
        Color out{};
        for (std::size_t c = 0; c < 3; ++c) {
            double sum = s.none * colors.all_year[top][c];
            for (std::size_t i = 0; i < 4; ++i) sum += shares[i] * colors.seasons[i][top][c];
            out[c] = static_cast<float>(sum);
        }
        if (!ask_.snow || !dry || top >= terrain::kFirstOwnMaterial) return out;
        const double pack = snowpack_mm(wave, elevation_m, map.lapse_k_per_km, map.snow, map.year_days, turn_);
        const double lies = std::clamp((dot(normal, dir) - kSnowSlope) / (kSnowFlat - kSnowSlope), 0.0, 1.0);
        return mix(out, colors.all_year[static_cast<std::size_t>(terrain::DeepMaterial::Snow)],
                   snow_cover(pack) * lies * lies * (3.0 - 2.0 * lies));
    }

private:
    const MinimapAsk& ask_;
    std::array<double, 2> turn_;
};

}  // namespace

MinimapColors::MinimapColors(const Theme& theme) {
    all_year.fill(kPlain);
    for (auto& season : seasons) season.fill(kPlain);
    for (std::size_t m = 0; m < theme.materials.size(); ++m) {
        const std::size_t number =
            m < terrain::kDeepMaterialCount ? m : m - terrain::kDeepMaterialCount + terrain::kFirstOwnMaterial;
        if (number >= all_year.size()) break;
        const ThemeMaterial& material = theme.materials[m];
        all_year[number] = material.color;
        for (std::size_t i = 0; i < 4; ++i) seasons[i][number] = material.seasons[i].value_or(material.color);
    }
}

std::optional<std::array<double, 2>> MinimapImage::at(const Vec3& dir) const {
    const double facing = dot(dir, place);
    if (facing <= 0.0) return std::nullopt;
    const double scale = 0.5 / (facing * half);
    return std::array{0.5 + scale * dot(dir, east), 0.5 - scale * dot(dir, north)};
}

MinimapImage paint_minimap(const MinimapAsk& ask, const std::atomic<bool>& stop, WorkPool* pool) {
    constexpr int n = MinimapImage::kSide;
    const terrain::DeepTerrain& terrain = *ask.terrain;
    const double sea_radius = terrain.sea_radius();
    const DeepCamera::Frame local = DeepCamera{ask.place}.local();
    MinimapImage out{.place = ask.place,
                     .east = local.right,
                     .north = local.ahead,
                     .half = ask.half_m / sea_radius,
                     .texels = std::vector<std::uint8_t>(std::size_t{4} * n * n, 0)};
    // The detail of cells no larger than a pixel.
    const double pixel_m = 2.0 * ask.half_m / n;
    const int level = std::clamp(static_cast<int>(std::floor(std::log2(pixel_m / terrain.ball().shell_thickness()))), 0,
                                 kMaxChunkLevel);

    struct Sample {
        Vec3 dir;
        double ground = 0.0, water = 0.0;  ///< over the sea level (m)
        [[nodiscard]] double top() const { return std::max(ground, water); }
    };
    std::vector<Sample> samples(std::size_t{1} * n * n);
    const auto row_of = [&](int j) { return &samples[static_cast<std::size_t>(j) * n]; };
    for_rows(0, n, pool, stop, [&](int j) {
        Sample* const row = row_of(j);
        const double y = out.half * (1.0 - 2.0 * (j + 0.5) / n);
        for (int i = 0; i < n; ++i) {
            const double x = out.half * (2.0 * (i + 0.5) / n - 1.0);
            Sample& s = row[i];
            s.dir = (ask.place + out.east * x + out.north * y).normalized();
            s.ground = terrain.elevation(s.dir, level);
            s.water = terrain.waters() ? std::max(0.0, terrain.water_level(s.dir, level)) : 0.0;
        }
    });

    const Ground ground_color(ask);
    const Color water_color = ask.colors->all_year[static_cast<std::size_t>(terrain::DeepMaterial::Water)];
    const Color ice_color = ask.colors->all_year[static_cast<std::size_t>(terrain::DeepMaterial::SeaIce)];
    const double steeper = kSteeper * std::pow(std::max(1.0, pixel_m), kSteeperPower);
    for_rows(1, n - 1, pool, stop, [&](int j) {
        const Sample *const above = row_of(j - 1), *const row = row_of(j), *const below = row_of(j + 1);
        for (int k = 1; k < n - 1; ++k) {
            const Sample& s = row[k];
            const auto normal_of = [&](auto height, double times) {
                const double to_east = (height(row[k + 1]) - height(row[k - 1])) / (2.0 * pixel_m);
                const double to_north = (height(above[k]) - height(below[k])) / (2.0 * pixel_m);
                return Vec3{-times * to_east, -times * to_north, 1.0}.normalized();
            };
            const Vec3 slope = normal_of([](const Sample& at) { return at.ground; }, 1.0);
            const Vec3 normal = (out.east * slope.x + out.north * slope.y + s.dir * slope.z).normalized();
            const double depth = s.water - s.ground;
            Color color = ground_color(s.dir, s.ground, normal, depth <= 0.0);
            if (depth > 0.0) {
                const double dark = 1.0 - kDarkest * (1.0 - std::exp(-depth / kDarkM));
                color = mix(color, mix({}, water_color, dark), 1.0 - std::exp(-depth / kClearM));
                if (s.water <= 0.0 && terrain.sea_ice()) {
                    color = mix(color, ice_color, std::clamp(terrain.sea_ice()->cover(s.dir), 0.0, 1.0));
                }
            }
            // As level ground, 1.
            const double light =
                std::max(0.0, dot(normal_of([](const Sample& at) { return at.top(); }, steeper), kLight)) / kLight.z;
            std::uint8_t* const texel = &out.texels[4 * static_cast<std::size_t>(j * n + k)];
            for (std::size_t c = 0; c < 3; ++c) {
                texel[c] = static_cast<std::uint8_t>(
                    std::lround(255.0 * std::clamp((kShade + kLit * light) * static_cast<double>(color[c]), 0.0, 1.0)));
            }
            texel[3] = 255;
        }
    });
    return out;
}

Minimap::Minimap()
    : pool_({.threads = kHelpers, .background = true}),
      painter_([this](const MinimapAsk& ask) { return paint_minimap(ask, stop_, &pool_); }) {}

Minimap::~Minimap() { stop_ = true; }

double Minimap::radius_from(double distance_m, double shown_m) {
    // Half a step either way, and some more to leave what is shown.
    if (shown_m > 0.0 && distance_m > shown_m / 1.7 && distance_m < shown_m * 1.7) return shown_m;
    return kSurfaceM * std::exp2(std::max(0.0, std::round(std::log2(distance_m / kSurfaceM))));
}

bool Minimap::does(const MinimapAsk& now, double radius_m) const {
    return asked_ > 0 && now.terrain == last_.terrain && now.colors == last_.colors && now.seasons == last_.seasons &&
           now.snow == last_.snow && season_step(now) == season_step(last_) && last_.half_m == kReach * radius_m &&
           (!now.terrain->sea_ice() || now.terrain->sea_ice()->version() == ice_) &&
           (now.place - last_.place).length() * now.terrain->sea_radius() <= kMoved * radius_m;
}

void Minimap::show(MinimapAsk now, double radius_m) {
    radius_m_ = radius_m;
    if (!does(now, radius_m)) {
        now.half_m = kReach * radius_m;
        ice_ = now.terrain->sea_ice() ? now.terrain->sea_ice()->version() : 0;
        last_ = std::move(now);
        painter_.ask(++asked_, last_);
    }
    if (auto done = painter_.take(made_)) {
        made_ = done->number;
        image_ = std::move(done->result);
    }
}

}  // namespace sphorex::viewer
