#include "scene/soundscape.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace sphorex::viewer {

namespace {

/// The nearest places looked at are this far (m).
constexpr double kNearestM = 1.0;
/// The places kept of each kind (else the land, which is all around, would
/// leave no room for a river), and how far apart they are, by their distance.
constexpr std::ptrdiff_t kMostOfAKind = 32;
constexpr double kApart = 0.25;
/// A river's water stands over the sea's by this at least (m), or it is the sea's.
constexpr double kOverSeaM = 0.05;
/// The middle of a river is looked for this far past its nearest place (m).
constexpr double kMiddleM = 15.0;
/// Water that runs slower than this is a lake's (m/s).
constexpr double kStillM_S = 0.02;

/// At these distances a sound is half as loud as beside it (m).
constexpr double kRiverHalfM = 14.0;
constexpr double kCoastHalfM = 45.0;
constexpr double kSeaHalfM = 40.0;
/// A river runs this fast in a gorge (m/s; DeepWaters::flow()).
constexpr double kTorrentM_S = 2.2;
constexpr double kGentleM_S = 0.4;
/// The wind of a storm (m/s), as loud as it gets.
constexpr double kStormM_S = 20.0;
constexpr double kHeavyRainMmDay = 60.0;
/// Over the ground, the rain is not heard hitting it from this high (m).
constexpr double kRainHeardM = 250.0;
/// This deep in a cave there is no wind nor rain left (m).
constexpr double kCaveM = 12.0;
constexpr double kAirScaleM = 8'500.0;

/// Off the ground for less than this, it did not jump nor fall: a step down.
constexpr double kLandingS = 0.25;
/// Moves faster than this are not steps (m/s): the eye was put elsewhere.
constexpr double kMostWalkM_S = 400.0;
constexpr double kStandingM_S = 0.2;

/// How loud something `distance` away is, that is half as loud at `half`;
/// down to nothing at the reach.
double fades(double distance, double half) {
    const double x = distance / half;
    const double edge = std::clamp(2.0 * (1.0 - distance / WaterAround::kReachM), 0.0, 1.0);
    return edge / (1.0 + x * std::sqrt(x));
}

/// From which side it comes: from none in particular close by.
double pan_of(const HeardWater& water, const Vec3& right) {
    return dot(water.towards, right) * std::clamp(water.distance_m / 8.0, 0.0, 1.0);
}

}  // namespace

WaterAround::Place WaterAround::place(const DeepWorld& world, const Vec3& dir) {
    const terrain::DeepTerrain& terrain = world.terrain();
    const double ground = terrain.elevation(dir, 0);
    const double water = terrain.water_level(dir, 0);
    Place out;
    out.at = dir * (terrain.sea_radius() + std::max({0.0, ground, water}));
    if (water > std::max(ground, kOverSeaM)) {
        out.kind = WaterKind::Lake;
        if (const auto& waters = terrain.waters()) {
            const double cell = world.ball().shell_thickness();
            std::vector<std::uint32_t> near;
            waters->near(dir, 0.0, cell, near);
            out.speed_m_s = waters->flow(dir, cell, near).length();
            if (out.speed_m_s > kStillM_S) out.kind = WaterKind::River;
        }
    } else if (ground < 0.0) {
        out.kind = world.frozen_sea(dir) ? WaterKind::Ice : WaterKind::Sea;
    }
    return out;
}

void WaterAround::look(const DeepWorld& world, const Vec3& eye, int places) {
    std::erase_if(places_, [&](const Place& p) { return (p.at - eye).length() > kReachM; });
    const Vec3 up = eye.normalized();
    if (std::abs(world.height_over_ground(eye)) > kReachM && eye.length() - world.terrain().sea_radius() > kReachM) return;
    const Vec3 a = cross(up, std::abs(up.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}).normalized();
    const Vec3 b = cross(up, a);
    for (int i = 0; i < places; ++i) {
        // As many in each doubling of the distance; and the place of the eye.
        const double far = i == 0 ? 0.0 : kNearestM * std::pow(kReachM / kNearestM, random_.unit());
        const double angle = random_.uniform(0.0, 2.0 * std::numbers::pi);
        const Vec3 at = eye + (a * std::cos(angle) + b * std::sin(angle)) * far;
        remember(place(world, at.normalized()), eye);
    }
}

void WaterAround::remember(const Place& place, const Vec3& eye) {
    if (place.kind == WaterKind::Lake || place.kind == WaterKind::Ice) return;
    const double far = (place.at - eye).length();
    if (far > kReachM) return;
    for (Place& p : places_) {
        if (p.kind != place.kind || (p.at - place.at).length() > std::max(1.0, kApart * far)) continue;
        // One of the two is enough: the nearer.
        if (far < (p.at - eye).length()) p = place;
        return;
    }
    if (std::ranges::count(places_, place.kind, &Place::kind) < kMostOfAKind) {
        places_.push_back(place);
        return;
    }
    const auto farthest = std::ranges::max_element(places_, {}, [&](const Place& p) {
        return p.kind == place.kind ? (p.at - eye).length_squared() : -1.0;
    });
    if (far < (farthest->at - eye).length()) *farthest = place;
}

std::optional<HeardWater> WaterAround::nearest(WaterKind kind, const Vec3& eye) const {
    std::optional<HeardWater> out;
    for (const Place& p : places_) {
        if (p.kind != kind) continue;
        const Vec3 way = p.at - eye;
        const double far = way.length();
        if (out && far >= out->distance_m) continue;
        out = HeardWater{far, far > 0.0 ? way * (1.0 / far) : Vec3{}, p.speed_m_s};
    }
    if (!out) return out;
    // By its banks a river runs slowly: it sounds as its middle does.
    for (const Place& p : places_) {
        if (p.kind == kind && (p.at - eye).length() < 2.0 * out->distance_m + kMiddleM) {
            out->speed_m_s = std::max(out->speed_m_s, p.speed_m_s);
        }
    }
    return out;
}

std::optional<HeardWater> WaterAround::coast(const Vec3& eye) const {
    const std::optional<HeardWater> water = nearest(WaterKind::Sea, eye), land = nearest(WaterKind::Land, eye);
    if (!water || !land) return std::nullopt;
    return water->distance_m > land->distance_m ? water : land;
}

SoundMix sound_mix(const Surroundings& around) {
    SoundMix mix;
    const double air = std::exp(-std::max(0.0, around.over_sea_m) / kAirScaleM);
    // Out of the air there is nothing to hear.
    const double heard = std::clamp((air - 0.05) / 0.25, 0.0, 1.0);
    const double open = std::clamp(1.0 + around.over_ground_m / kCaveM, 0.0, 1.0);
    const bool cave = around.over_ground_m < -1.0;

    mix.wind = heard * open * std::clamp(std::pow(around.wind_m_s / kStormM_S, 0.8), 0.06, 1.0);
    if (around.rain_mm_day > 0.0) {
        const double hard = std::clamp(std::sqrt(around.rain_mm_day / kHeavyRainMmDay), 0.2, 1.0);
        const double high = std::clamp(1.0 - around.over_ground_m / kRainHeardM, 0.15, 1.0);
        mix.rain = heard * open * hard * high * (around.roofed ? 0.6 : 1.0);
    }
    if (around.river) {
        const HeardWater& river = *around.river;
        mix.river_rush = std::clamp((river.speed_m_s - kGentleM_S) / (kTorrentM_S - kGentleM_S), 0.0, 1.0);
        mix.river = heard * (0.45 + 0.55 * mix.river_rush) * fades(river.distance_m, kRiverHalfM * (1.0 + 2.0 * mix.river_rush));
        mix.river_pan = pan_of(river, around.right);
    }
    // The wind raises the waves.
    const double waves = 0.55 + 0.45 * std::clamp(around.wind_m_s / kStormM_S, 0.0, 1.0);
    if (around.coast) {
        mix.coast = heard * waves * fades(around.coast->distance_m, kCoastHalfM);
        mix.coast_pan = pan_of(*around.coast, around.right);
    }
    if (around.sea) mix.sea = heard * waves * fades(around.sea->distance_m, kSeaHalfM);
    if (cave) {
        mix.river *= open;
        mix.coast *= open;
        mix.sea *= open;
    }
    if (around.under_water) {
        mix.wind = 0.0;
        mix.rain *= 0.5;
    }
    mix.muffled = around.under_water ? 1.0 : cave ? 0.5 : around.roofed && around.rain_mm_day > 0.0 ? 0.12 : 0.0;
    return mix;
}

std::optional<Footfall> Footsteps::step(const DeepWorld& world, const DeepCamera& camera, const DeepWalker& walker,
                                        const Theme& theme, double dt) {
    if (!walker.walking() || !(dt > 0.0)) {
        *this = Footsteps{};
        return std::nullopt;
    }
    const Vec3 up = camera.eye.normalized();
    const Vec3 moved = last_ ? camera.eye - *last_ : Vec3{};
    last_ = camera.eye;
    const double speed = (moved - up * dot(moved, up)).length() / dt;
    const Vec3 feet = camera.eye - up * DeepWalker::kEyeHeight;

    // The foot that comes down, this hard.
    const auto foot = [&](double strength) -> std::optional<Footfall> {
        walked_ = 0.0;
        left_ = !left_;
        // One leg goes a little farther than the other, and each as it may.
        next_ = (left_ ? 1.03 : 0.97) * random_.uniform(0.9, 1.1);
        strength *= random_.uniform(0.75, 1.2);
        // A little under the feet, and the water they stand in.
        std::uint8_t on = world.contents(feet - up * 0.05);
        if (world.in_water(feet + up * 0.15)) on = static_cast<std::uint8_t>(terrain::DeepMaterial::Water);
        return Footfall{theme.footing(on), std::clamp(strength, 0.0, 1.0), left_ ? -0.18 : 0.18};
    };

    if (!walker.grounded()) {
        in_air_s_ += dt;
        // Down a small step the legs go on: the foot comes down after it.
        if (speed <= kMostWalkM_S) walked_ += speed * dt / stride_m(speed);
        falling_ = std::max(0.0, -walker.fall());
        return std::nullopt;
    }
    const bool lands = in_air_s_ > kLandingS;
    in_air_s_ = 0.0;
    if (lands) return foot(0.45 + 0.06 * falling_);
    if (speed < kStandingM_S || speed > kMostWalkM_S) {
        walked_ = 0.5;  // the first foot comes down soon
        return std::nullopt;
    }
    walked_ += speed * dt / stride_m(speed);
    if (walked_ < next_) return std::nullopt;
    return foot(0.3 + 0.05 * std::min(speed, 8.0));
}

}  // namespace sphorex::viewer
