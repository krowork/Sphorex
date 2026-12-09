#include "sphorex/procgen/rivers.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <stdexcept>
#include <tuple>

namespace sphorex::procgen {

namespace {

constexpr double kSecondsPerDay = 86400.0;

/// Share of the precipitation that evaporates (Fu's Budyko curve), for a
/// potential evaporation `pet` and a precipitation `p` (same units).
double evaporated_share(double pet, double p, double omega) {
    if (p <= 0.0) return 1.0;
    if (pet <= 0.0) return 0.0;
    const double phi = pet / p;
    const double share = 1.0 + phi - std::pow(1.0 + std::pow(phi, omega), 1.0 / omega);
    return std::clamp(share, 0.0, 1.0);
}

void check(const RiverParams& p) {
    if (!(p.melt_mm_per_degree_day >= 0.0)) throw std::invalid_argument("rivers: melt_mm_per_degree_day must be >= 0");
    if (!(p.pet_mm_per_day_per_k >= 0.0)) throw std::invalid_argument("rivers: pet_mm_per_day_per_k must be >= 0");
    if (!(p.budyko_omega > 1.0)) throw std::invalid_argument("rivers: budyko_omega must be > 1");
    if (!(p.baseflow_share >= 0.0 && p.baseflow_share <= 1.0)) throw std::invalid_argument("rivers: baseflow_share must be in [0, 1]");
    if (!(p.lake_min_depth_m >= 0.0)) throw std::invalid_argument("rivers: lake_min_depth_m must be >= 0");
    if (!(p.lake_evaporation_scale >= 0.0)) throw std::invalid_argument("rivers: lake_evaporation_scale must be >= 0");
    if (!(p.river_min_discharge_m3s >= 0.0)) throw std::invalid_argument("rivers: river_min_discharge_m3s must be >= 0");
    if (!std::isfinite(p.snow_temperature_c)) throw std::invalid_argument("rivers: snow_temperature_c must be finite");
    if (p.seasons < 1) throw std::invalid_argument("rivers: seasons must be >= 1");
}

}  // namespace

const char* to_string(WaterKind kind) {
    switch (kind) {
        case WaterKind::Sea: return "sea";
        case WaterKind::Land: return "land";
        case WaterKind::River: return "river";
        case WaterKind::Lake: return "lake";
        case WaterKind::DryLake: return "dry lake bed";
    }
    return "?";
}

const char* to_string(CellKind kind) {
    switch (kind) {
        case CellKind::Air: return "air";
        case CellKind::Rock: return "rock";
        case CellKind::Sea: return "sea water";
        case CellKind::River: return "river";
        case CellKind::Lake: return "lake";
        case CellKind::DryLake: return "dry lake bed";
    }
    return "?";
}

Rivers::Rivers(std::shared_ptr<const VoxelPlanet> planet, std::shared_ptr<const ClimateMap> climate,
               std::shared_ptr<const Precipitation> precipitation, const RiverParams& params)
    : params_(params), planet_(std::move(planet)) {
    check(params_);
    if (!planet_ || !climate || !precipitation) throw std::invalid_argument("rivers: planet, climate and precipitation are required");
    if (precipitation->cell_count() != climate->cell_count() ||
        precipitation->samples_per_year() != climate->samples_per_year()) {
        throw std::invalid_argument("rivers: the precipitation was not solved on this climate");
    }
    seasons_ = std::min(params_.seasons, climate->samples_per_year());
    year_days_ = climate->year_days();

    const auto& cols = planet_->columns();
    const double radius_km = precipitation->params().planet_radius_km;
    columns_.resize(cols.size());
    for (std::size_t c = 0; c < cols.size(); ++c) {
        ColumnState& s = columns_[c];
        s.area_km2 = cols[c].surface.tri.area(radius_km);
        s.kind = cols[c].water_shells > 0 ? WaterKind::Sea : WaterKind::Land;
        const double ice_m = s.kind == WaterKind::Sea ? 0.0 : climate->land_ice_m(climate->column_cell(c));
        s.surface_km = cols[c].terrain.elevation_km + ice_m / 1000.0;
        s.level_km = s.surface_km;
    }

    std::vector<double> input, snow_input;
    water_balance(*climate, *precipitation, input, snow_input);
    const std::vector<std::uint32_t> order = drain();
    route(order, input, snow_input);
}

void Rivers::water_balance(const ClimateMap& climate, const Precipitation& precipitation, std::vector<double>& input,
                           std::vector<double>& snow_input) {
    const std::size_t n = columns_.size();
    const int samples = climate.samples_per_year();
    const double dt_days = year_days_ / samples;
    const auto S = static_cast<std::size_t>(seasons_);

    // Per land column and season: liquid water reaching the ground (mm), and
    // of it the melt.
    std::vector<double> liquid(S * n, 0.0), melt(S * n, 0.0);
    std::vector<double> pack(n, 0.0), pack_start(n, 0.0), peak(n, 0.0);
    std::vector<double> rain_field(climate.cell_count());
    for (int year = 0; year < 2; ++year) {
        const bool record = year == 1;
        if (record) pack_start = pack;
        for (int k = 0; k < samples; ++k) {
            for (std::size_t i = 0; i < rain_field.size(); ++i) rain_field[i] = precipitation.precipitation_sample(k, i);
            const double t_mid = (k + 0.5) * dt_days;
            const std::size_t season = static_cast<std::size_t>(k) * S / static_cast<std::size_t>(samples);
            for (std::size_t c = 0; c < n; ++c) {
                ColumnState& s = columns_[c];
                if (s.kind == WaterKind::Sea) continue;
                const double p = std::max(0.0, climate.column_field(c, rain_field)) * dt_days;  // mm
                const double t = climate.surface_temperature(t_mid, c);
                double rain = 0.0;
                if (t < params_.snow_temperature_c) {
                    pack[c] += p;
                } else {
                    rain = p;
                }
                const double above = t - params_.snow_temperature_c;
                const double melted = above > 0.0 ? std::min(pack[c], params_.melt_mm_per_degree_day * above * dt_days) : 0.0;
                pack[c] -= melted;
                if (!record) continue;
                peak[c] = std::max(peak[c], pack[c]);
                s.precipitation_m += p / 1000.0;
                if (t < params_.snow_temperature_c) s.snowfall_m += p / 1000.0;
                s.pet_m += params_.pet_mm_per_day_per_k * std::max(0.0, t) * dt_days / 1000.0;
                liquid[season * n + c] += rain + melted;
                melt[season * n + c] += melted;
            }
        }
    }

    // Runoff: the Budyko share that does not evaporate, of the rain, the
    // melt and the yearly gain of snow that never melts (glacier flow).
    input.assign(S * n, 0.0);
    snow_input.assign(S * n, 0.0);
    const double season_seconds = year_days_ * kSecondsPerDay / static_cast<double>(S);
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind == WaterKind::Sea) continue;
        const double gain = std::max(0.0, pack[c] - pack_start[c]);  // mm per year
        s.peak_snow_m = peak[c] / 1000.0;
        s.permanent_snow = gain > 0.0 && pack[c] > 0.0;
        const double coefficient = 1.0 - evaporated_share(s.pet_m, s.precipitation_m, params_.budyko_omega);
        s.runoff_m = coefficient * s.precipitation_m;
        const double to_m3s = s.area_km2 * 1e6 / 1000.0 / season_seconds;  // mm over a season → m³/s
        // The baseflow spreads the year's water evenly over the seasons.
        double year_liquid = 0.0, year_melt = 0.0;
        for (std::size_t season = 0; season < S; ++season) {
            year_liquid += liquid[season * n + c];
            year_melt += melt[season * n + c];
        }
        const double b = params_.baseflow_share;
        const double glacier = gain / static_cast<double>(S);
        for (std::size_t season = 0; season < S; ++season) {
            const double water = (1.0 - b) * liquid[season * n + c] + b * year_liquid / static_cast<double>(S);
            const double melted = (1.0 - b) * melt[season * n + c] + b * year_melt / static_cast<double>(S);
            input[season * n + c] = coefficient * (water + glacier) * to_m3s;
            snow_input[season * n + c] = coefficient * (melted + glacier) * to_m3s;
        }
    }
}

std::vector<std::uint32_t> Rivers::drain() {
    const auto& cols = planet_->columns();
    const std::size_t n = cols.size();
    // Min-heap on (level, push order): ties drain first-in first-out, so flats
    // drain along the shortest way.
    using Item = std::tuple<double, std::uint64_t, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    std::vector<char> seen(n, 0);
    std::uint64_t pushes = 0;
    auto push = [&](std::uint32_t c, double level, std::uint32_t from) {
        seen[c] = 1;
        columns_[c].level_km = level;
        columns_[c].receiver = from;
        open.emplace(level, pushes++, c);
    };
    bool any_sea = false;
    for (std::size_t c = 0; c < n; ++c) {
        if (columns_[c].kind != WaterKind::Sea) continue;
        any_sea = true;
        seen[c] = 1;
    }
    for (std::size_t c = 0; c < n; ++c) {
        if (columns_[c].kind != WaterKind::Sea) continue;
        for (const std::uint32_t nb : cols[c].neighbors) {
            if (!seen[nb]) push(nb, columns_[nb].surface_km, static_cast<std::uint32_t>(c));
        }
    }
    if (!any_sea && n > 0) {
        // No sea: the lowest point of the planet is the end of all water.
        std::size_t lowest = 0;
        for (std::size_t c = 1; c < n; ++c) {
            if (columns_[c].surface_km < columns_[lowest].surface_km) lowest = c;
        }
        push(static_cast<std::uint32_t>(lowest), columns_[lowest].surface_km, kNone);
    }
    std::vector<std::uint32_t> order;
    order.reserve(n);
    while (!open.empty()) {
        const auto [level, unused, c] = open.top();
        open.pop();
        order.push_back(c);
        for (const std::uint32_t nb : cols[c].neighbors) {
            if (!seen[nb]) push(nb, std::max(columns_[nb].surface_km, level), c);
        }
    }
    return order;
}

void Rivers::route(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
                   const std::vector<double>& snow_input) {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    const double year_seconds = year_days_ * kSecondsPerDay;
    auto is_sea = [&](std::uint32_t c) { return c == kNone || columns_[c].kind == WaterKind::Sea; };
    // Depressions: columns the fill raised. They drain together through
    // their exit, the column whose water leaves them. Only the deep ones are
    // lakes that evaporate as open water (see lake_min_depth_m).
    std::vector<char> pit(n, 0), deep(n, 0);
    for (const std::uint32_t c : order) {
        const double depth_km = columns_[c].level_km - columns_[c].surface_km;
        pit[c] = depth_km > 1e-9 ? 1 : 0;
        deep[c] = pit[c] && depth_km >= params_.lake_min_depth_m / 1000.0 ? 1 : 0;
    }
    auto is_exit = [&](std::uint32_t c) { return pit[c] && (is_sea(columns_[c].receiver) || !pit[columns_[c].receiver]); };

    // Local annual supply (m³/s): runoff on land; rain minus evaporation on a
    // lake, and what a column would lose as a lake.
    std::vector<double> local(n, 0.0), lake_loss(n, 0.0), q(n, 0.0), raw(n, 0.0), snow(n, 0.0), area(n, 0.0);
    for (const std::uint32_t c : order) {
        ColumnState& s = columns_[c];
        const double to_m3s = s.area_km2 * 1e6 / year_seconds;
        const double as_lake = s.precipitation_m - params_.lake_evaporation_scale * s.pet_m;
        lake_loss[c] = std::max(0.0, -as_lake) * to_m3s;
        local[c] = (deep[c] ? as_lake : s.runoff_m) * to_m3s;
        q[c] = local[c];
        area[c] = s.area_km2;
        for (std::size_t season = 0; season < S; ++season) {
            raw[c] += input[season * n + c] / static_cast<double>(S);
            snow[c] += snow_input[season * n + c] / static_cast<double>(S);
        }
    }
    std::vector<double> raw_seasonal = input;

    // Upstream first: gather the water. A depression that loses more than it
    // gets does not spill.
    std::vector<char> closed(n, 0);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const std::uint32_t c = *it;
        if (is_exit(c) && q[c] < 0.0) closed[c] = 1;
        const std::uint32_t r = columns_[c].receiver;
        if (is_sea(r)) continue;
        // Within a depression the deficit goes on to its exit; out of it,
        // what spills.
        q[r] += pit[c] && pit[r] ? q[c] : (closed[c] ? 0.0 : std::max(0.0, q[c]));
        raw[r] += raw[c];
        snow[r] += snow[c];
        area[r] += area[c];
        for (std::size_t season = 0; season < S; ++season) raw_seasonal[season * n + r] += raw_seasonal[season * n + c];
    }

    // Downstream first: depressions (by their exit), closed basins.
    std::vector<std::uint32_t> exit_of(n, kNone);
    std::vector<std::vector<std::uint32_t>> members(n);
    for (const std::uint32_t c : order) {
        ColumnState& s = columns_[c];
        const std::uint32_t r = s.receiver;
        if (pit[c]) {
            exit_of[c] = is_exit(c) ? c : exit_of[r];
            if (closed[exit_of[c]]) members[exit_of[c]].push_back(c);
        }
        s.endorheic = s.kind != WaterKind::Sea &&
                      (r == kNone || (pit[c] && closed[exit_of[c]]) || (!is_sea(r) && columns_[r].endorheic));
    }
    // A closed lake covers as much of its basin, lowest first, as its inflow
    // keeps wet; the rest is a dry bed.
    std::vector<char> wet(n, 0);
    for (std::size_t e = 0; e < n; ++e) {
        if (!closed[e]) continue;
        std::vector<std::uint32_t>& m = members[e];
        double inflow = q[e];  // what reaches the basin floor from around it
        for (const std::uint32_t c : m) inflow -= local[c];
        std::sort(m.begin(), m.end(), [&](std::uint32_t a, std::uint32_t b) {
            return columns_[a].surface_km < columns_[b].surface_km;
        });
        double used = 0.0;
        for (const std::uint32_t c : m) {
            if (used + 0.5 * lake_loss[c] > inflow) break;
            used += lake_loss[c];
            wet[c] = 1;
        }
    }

    // Results.
    seasonal_.assign(S * n, 0.0f);
    double land_area = 0.0, exorheic_area = 0.0;
    to_sea_ = max_discharge_ = 0.0;
    river_count_ = lake_count_ = 0;
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind == WaterKind::Sea) continue;
        s.discharge = std::max(0.0, closed[c] ? 0.0 : q[c]);
        s.catchment_km2 = area[c];
        s.snow_share = raw[c] > 0.0 ? std::clamp(snow[c] / raw[c], 0.0, 1.0) : 0.0;
        for (std::size_t season = 0; season < S; ++season) {
            const double shape = raw[c] > 0.0 ? raw_seasonal[season * n + c] / raw[c] : 1.0;
            seasonal_[season * n + c] = static_cast<float>(s.discharge * shape);
        }
        if (pit[c] && closed[exit_of[c]]) {
            s.kind = wet[c] ? WaterKind::Lake : WaterKind::DryLake;
            if (wet[c]) s.runoff_m = s.precipitation_m - params_.lake_evaporation_scale * s.pet_m;
        } else if (deep[c]) {
            s.kind = WaterKind::Lake;
            s.runoff_m = s.precipitation_m - params_.lake_evaporation_scale * s.pet_m;
        } else if (s.discharge >= params_.river_min_discharge_m3s && s.discharge > 0.0) {
            s.kind = WaterKind::River;
            ++river_count_;
        }
        if (s.kind == WaterKind::Lake) {
            ++lake_count_;
            // The air cells whose floor lies under the lake's level.
            const RadialLayers& layers = planet_->grid().layers();
            const double level = planet_->radius_of(s.level_km);
            for (std::uint32_t shell = planet_->columns()[c].rock_shells;
                 shell < layers.num_shells() && layers.boundary(shell) < level - 1e-12; ++shell) {
                ++s.lake_shells;
            }
        }
        max_discharge_ = std::max(max_discharge_, s.discharge);
        if (is_sea(s.receiver) && s.receiver != kNone) to_sea_ += s.discharge;
        land_area += s.area_km2;
        if (!s.endorheic) exorheic_area += s.area_km2;
    }
    exorheic_share_ = land_area > 0.0 ? exorheic_area / land_area : 0.0;

    // Strahler order, upstream first.
    std::vector<int> best(n, 0), count(n, 0);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const std::uint32_t c = *it;
        ColumnState& s = columns_[c];
        if (s.kind != WaterKind::River) continue;
        s.strahler = best[c] == 0 ? 1 : (count[c] >= 2 ? best[c] + 1 : best[c]);
        const std::uint32_t r = s.receiver;
        if (is_sea(r)) continue;
        if (s.strahler > best[r]) {
            best[r] = s.strahler;
            count[r] = 1;
        } else if (s.strahler == best[r]) {
            ++count[r];
        }
    }
}

CellKind Rivers::cell_kind(std::size_t c, std::uint32_t shell) const {
    const Column& col = planet_->columns()[c];
    const ColumnState& s = columns_[c];
    const std::uint32_t top = col.rock_shells - 1;  // a column has at least one rock shell
    switch (s.kind) {
        case WaterKind::River:
            if (shell == top) return CellKind::River;
            break;
        case WaterKind::DryLake:
            if (shell == top) return CellKind::DryLake;
            break;
        case WaterKind::Lake:
            if (shell >= top && shell <= top + s.lake_shells) return CellKind::Lake;
            break;
        default: break;
    }
    switch (col.material(shell)) {
        case Material::Rock: return CellKind::Rock;
        case Material::Water: return CellKind::Sea;
        default: return CellKind::Air;
    }
}

double Rivers::discharge_at(double t_days, std::size_t c) const {
    const double season_days = year_days_ / seasons_;
    double x = std::fmod(t_days, year_days_);
    if (x < 0.0) x += year_days_;
    x = x / season_days - 0.5;  // in seasons, from the middle of season 0
    const double f = std::floor(x);
    const double w = x - f;
    const int s0 = ((static_cast<int>(f) % seasons_) + seasons_) % seasons_;
    const int s1 = (s0 + 1) % seasons_;
    return (1.0 - w) * discharge_m3s(s0, c) + w * discharge_m3s(s1, c);
}

}  // namespace sphorex::procgen
