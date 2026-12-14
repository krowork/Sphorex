#include "sphorex/surface/rivers.hpp"
#include "../parallel.hpp"
#include "detail.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <stdexcept>
#include <tuple>

namespace sphorex::surface {

namespace {

using detail::kSecondsPerDay;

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
    if (!(p.pet_mm_per_day_per_k >= 0.0)) throw std::invalid_argument("rivers: pet_mm_per_day_per_k must be >= 0");
    if (!(p.budyko_omega > 1.0)) throw std::invalid_argument("rivers: budyko_omega must be > 1");
    if (!(p.baseflow_share >= 0.0 && p.baseflow_share <= 1.0)) throw std::invalid_argument("rivers: baseflow_share must be in [0, 1]");
    if (!(p.lake_min_depth_m >= 0.0)) throw std::invalid_argument("rivers: lake_min_depth_m must be >= 0");
    if (!(p.lake_evaporation_scale >= 0.0)) throw std::invalid_argument("rivers: lake_evaporation_scale must be >= 0");
    if (!(p.river_min_discharge_m3s >= 0.0)) throw std::invalid_argument("rivers: river_min_discharge_m3s must be >= 0");
    if (!(p.river_min_basin_width >= 0.0)) throw std::invalid_argument("rivers: river_min_basin_width must be >= 0");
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

Rivers::Rivers(std::shared_ptr<const terrain::VoxelPlanet> planet, const clouds::CloudyClimate& climate,
               const RiverParams& params)
    : params_(params), planet_(std::move(planet)) {
    check(params_);
    if (!planet_ || !climate) throw std::invalid_argument("rivers: a planet and its climate are required");
    const climate::ClimateMap& map = climate.map();
    if (map.column_count() != planet_->columns().size() || map.planet_radius_km() != planet_->planet_radius_km()) {
        throw std::invalid_argument("rivers: the climate is of another planet");
    }
    min_discharge_ = std::ldexp(params_.river_min_discharge_m3s, kReferenceDepth - planet_->grid().depth());
    seasons_ = std::min(params_.seasons, map.samples_per_year());
    year_days_ = map.year_days();

    const auto& cols = planet_->columns();
    const double radius_km = planet_->planet_radius_km();
    columns_.resize(cols.size());
    for (std::size_t c = 0; c < cols.size(); ++c) {
        ColumnState& s = columns_[c];
        s.area_km2 = cols[c].surface.tri.area(radius_km);
        s.kind = planet_->water_shells(cols[c]) > 0 ? WaterKind::Sea : WaterKind::Land;
        const double ice_m = s.kind == WaterKind::Sea ? 0.0 : map.land_ice_m(map.column_cell(c));
        s.surface_km = cols[c].terrain.elevation_km + ice_m / 1000.0;
        s.level_km = s.surface_km;
    }

    std::vector<double> input, snow_input;
    water_balance(climate, input, snow_input);
    const std::vector<std::uint32_t> order = drain();
    route(order, input, snow_input);
}

/// Some consecutive columns on their way through the water balance, which
/// takes them a block at a time. The fields are per column of the block.
struct Rivers::Block {
    static constexpr std::size_t kColumns = detail::kBlockCells;

    Block(std::size_t samples_per_year, std::size_t seasons)
        : samples(samples_per_year), falls(samples * kColumns), temperature(samples * kColumns), pack(kColumns),
          pack_start(kColumns), peak(kColumns), liquid(seasons * kColumns), melt(seasons * kColumns) {}

    std::size_t first = 0;  ///< columns [first, end)
    std::size_t end = 0;
    std::size_t samples;
    // The weather, samples × columns.
    std::vector<double> falls;        ///< precipitation over the step (mm)
    std::vector<double> temperature;  ///< at its middle (°C)
    // The snowpack (mm of water).
    std::vector<double> pack;        ///< now
    std::vector<double> pack_start;  ///< at the start of the recorded year
    std::vector<double> peak;        ///< the most of that year
    // What reaches the ground, seasons × columns (mm).
    std::vector<double> liquid;  ///< rain and melt
    std::vector<double> melt;    ///< of it, the melt
};

void Rivers::water_balance(const clouds::CloudyClimate& climate, std::vector<double>& input,
                           std::vector<double>& snow_input) {
    const climate::ClimateMap& map = climate.map();
    const climate::Precipitation& precipitation = climate.precipitation();
    const std::size_t n = columns_.size();
    const auto samples = static_cast<std::size_t>(map.samples_per_year());
    const auto S = static_cast<std::size_t>(seasons_);
    // The rain of every step, per vertex of the climate's mesh.
    std::vector<std::vector<double>> rain_fields(samples);
    for (std::size_t k = 0; k < samples; ++k) {
        std::vector<double> field(map.cell_count());
        for (std::size_t i = 0; i < field.size(); ++i) {
            field[i] = precipitation.precipitation().sample(static_cast<int>(k), i);
        }
        rain_fields[k] = map.mesh().at_vertices(field);
    }
    input.assign(S * n, 0.0);
    snow_input.assign(S * n, 0.0);
    // No column depends on another: each thread takes its own all the way.
    detail::in_parallel(n, [&](const detail::Part& part) {
        Block block(samples, S);
        for (block.first = part.first(); block.first < part.last(); block.first = block.end) {
            block.end = std::min(block.first + Block::kColumns, part.last());
            read_weather(map, rain_fields, block);
            run_snowpack(precipitation.params(), block);
            run_off(block, input, snow_input);
        }
    });
}

void Rivers::read_weather(const climate::ClimateMap& climate, const std::vector<std::vector<double>>& rain_fields,
                          Block& block) const {
    const double dt_days = year_days_ / static_cast<double>(block.samples);
    for (std::size_t k = 0; k < block.samples; ++k) {
        const double t_mid = (static_cast<double>(k) + 0.5) * dt_days;
        const std::size_t row = k * Block::kColumns;
        for (std::size_t c = block.first; c < block.end; ++c) {
            if (columns_[c].kind == WaterKind::Sea) continue;
            const std::size_t at = row + c - block.first;
            block.falls[at] = std::max(0.0, climate.column_vertex_field(c, rain_fields[k])) * dt_days;
            block.temperature[at] = climate.surface_temperature(t_mid, c);
        }
    }
}

void Rivers::run_snowpack(const climate::PrecipitationParams& snow, Block& block) {
    for (auto* v : {&block.pack, &block.peak, &block.liquid, &block.melt}) std::fill(v->begin(), v->end(), 0.0);
    const double dt_days = year_days_ / static_cast<double>(block.samples);
    const double t_snow = snow.snow_temperature_c;
    const double melt_rate = snow.melt_mm_per_degree_day;
    // Two years of the same weather: the first builds the pack up, the second
    // is recorded.
    for (const bool record : {false, true}) {
        if (record) block.pack_start = block.pack;
        for (std::size_t k = 0; k < block.samples; ++k) {
            const std::size_t row = k * Block::kColumns;
            const std::size_t season_row = k * static_cast<std::size_t>(seasons_) / block.samples * Block::kColumns;
            for (std::size_t c = block.first; c < block.end; ++c) {
                ColumnState& s = columns_[c];
                if (s.kind == WaterKind::Sea) continue;
                const std::size_t j = c - block.first;
                const double p = block.falls[row + j];
                const double t = block.temperature[row + j];
                double& pack = block.pack[j];
                double rain = 0.0;
                if (t < t_snow) {
                    pack += p;
                } else {
                    rain = p;
                }
                const double above = t - t_snow;
                const double melted = above > 0.0 ? std::min(pack, melt_rate * above * dt_days) : 0.0;
                pack -= melted;
                if (!record) continue;
                block.peak[j] = std::max(block.peak[j], pack);
                s.precipitation_m += p / 1000.0;
                if (t < t_snow) s.snowfall_m += p / 1000.0;
                s.pet_m += params_.pet_mm_per_day_per_k * std::max(0.0, t) * dt_days / 1000.0;
                block.liquid[season_row + j] += rain + melted;
                block.melt[season_row + j] += melted;
            }
        }
    }
}

void Rivers::run_off(const Block& block, std::vector<double>& input, std::vector<double>& snow_input) {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    const double season_seconds = year_days_ * kSecondsPerDay / static_cast<double>(S);
    for (std::size_t c = block.first; c < block.end; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind == WaterKind::Sea) continue;
        const std::size_t j = c - block.first;
        const double gain = std::max(0.0, block.pack[j] - block.pack_start[j]);  // mm per year
        s.peak_snow_m = block.peak[j] / 1000.0;
        s.permanent_snow = gain > 0.0 && block.pack[j] > 0.0;
        const double coefficient = 1.0 - evaporated_share(s.pet_m, s.precipitation_m, params_.budyko_omega);
        s.runoff_m = coefficient * s.precipitation_m;
        const double to_m3s = s.area_km2 * 1e6 / 1000.0 / season_seconds;  // mm over a season → m³/s
        // The baseflow spreads the year's water evenly over the seasons.
        double year_liquid = 0.0, year_melt = 0.0;
        for (std::size_t season = 0; season < S; ++season) {
            year_liquid += block.liquid[season * Block::kColumns + j];
            year_melt += block.melt[season * Block::kColumns + j];
        }
        const double b = params_.baseflow_share;
        const double glacier = gain / static_cast<double>(S);
        for (std::size_t season = 0; season < S; ++season) {
            const double liquid = block.liquid[season * Block::kColumns + j];
            const double melt = block.melt[season * Block::kColumns + j];
            const double water = (1.0 - b) * liquid + b * year_liquid / static_cast<double>(S);
            const double melted = (1.0 - b) * melt + b * year_melt / static_cast<double>(S);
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

/// The water on its way to the sea, per column (discharges in m³/s).
struct Rivers::Flow {
    std::vector<char> pit;   ///< raised by the depression fill
    std::vector<char> deep;  ///< and by enough to be a lake (see lake_min_depth_m)
    std::vector<double> local;      ///< supply of the column itself
    std::vector<double> lake_loss;  ///< what it would lose as a lake
    std::vector<double> q;          ///< what leaves it, annual mean (< 0 = a deficit)
    std::vector<double> raw;        ///< runoff gathered, without the lakes' losses
    std::vector<double> snow;       ///< part of raw that fell as snow
    std::vector<double> raw_seasonal;  ///< raw of each season, seasons × columns
    std::vector<double> area;          ///< drained through it (km²)
    std::vector<char> closed;   ///< exit of a depression that does not spill
    std::vector<char> channel;  ///< on the course of a river, if it carries enough
    std::vector<std::uint32_t> exit_of;  ///< of its depression: where the water leaves it
    std::vector<char> wet;               ///< under the lake of a closed basin
};

bool Rivers::is_sea(std::uint32_t c) const { return c == kNone || columns_[c].kind == WaterKind::Sea; }

bool Rivers::is_exit(const Flow& flow, std::uint32_t c) const {
    const std::uint32_t r = columns_[c].receiver;
    return flow.pit[c] && (is_sea(r) || !flow.pit[r]);
}

void Rivers::route(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
                   const std::vector<double>& snow_input) {
    Flow flow = local_supply(order, input, snow_input);
    gather(order, flow);
    close_basins(order, flow);
    store_results(flow);
    order_rivers(order);
}

Rivers::Flow Rivers::local_supply(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
                                  const std::vector<double>& snow_input) const {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    const double year_seconds = year_days_ * kSecondsPerDay;
    Flow flow;
    // Depressions: columns the fill raised. They drain together through
    // their exit, the column whose water leaves them. Only the deep ones are
    // lakes that evaporate as open water (see lake_min_depth_m), shallow
    // shores included: a lake fills its whole depression.
    flow.pit.assign(n, 0);
    flow.deep.assign(n, 0);
    for (const std::uint32_t c : order) {
        flow.pit[c] = columns_[c].level_km - columns_[c].surface_km > 1e-9 ? 1 : 0;
    }
    // Downstream first, so a column's receiver knows its exit already.
    std::vector<std::uint32_t> exit_of(n, kNone);
    std::vector<double> deepest(n, 0.0);
    for (const std::uint32_t c : order) {
        if (!flow.pit[c]) continue;
        exit_of[c] = is_exit(flow, c) ? c : exit_of[columns_[c].receiver];
        double& d = deepest[exit_of[c]];
        d = std::max(d, columns_[c].level_km - columns_[c].surface_km);
    }
    for (const std::uint32_t c : order) {
        flow.deep[c] = flow.pit[c] && deepest[exit_of[c]] >= params_.lake_min_depth_m / 1000.0 ? 1 : 0;
    }
    // Local annual supply: runoff on land; rain minus evaporation on a lake,
    // and what a column would lose as a lake.
    for (std::vector<double>* v : {&flow.local, &flow.lake_loss, &flow.q, &flow.raw, &flow.snow, &flow.area}) {
        v->assign(n, 0.0);
    }
    for (const std::uint32_t c : order) {
        const ColumnState& s = columns_[c];
        const double to_m3s = s.area_km2 * 1e6 / year_seconds;
        const double as_lake = lake_balance_m(s);
        flow.lake_loss[c] = std::max(0.0, -as_lake) * to_m3s;
        flow.local[c] = (flow.deep[c] ? as_lake : s.runoff_m) * to_m3s;
        flow.q[c] = flow.local[c];
        flow.area[c] = s.area_km2;
        for (std::size_t season = 0; season < S; ++season) {
            flow.raw[c] += input[season * n + c] / static_cast<double>(S);
            flow.snow[c] += snow_input[season * n + c] / static_cast<double>(S);
        }
    }
    flow.raw_seasonal = input;
    return flow;
}

void Rivers::gather(const std::vector<std::uint32_t>& order, Flow& flow) {
    // Upstream first: gather the water. A depression that loses more than it
    // gets does not spill. A river starts where enough water comes from a
    // basin wide enough (its columns over its longest course), and `channel`
    // carries it on downstream, where the basin may narrow.
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    std::vector<double>& q = flow.q;
    flow.closed.assign(n, 0);
    flow.channel.assign(n, 0);
    std::vector<std::uint32_t> basin(n, 1), course(n, 1);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const std::uint32_t c = *it;
        if (is_exit(flow, c) && q[c] < 0.0) flow.closed[c] = 1;
        const bool closed = flow.closed[c] != 0;
        columns_[c].basin_width = static_cast<double>(basin[c]) / course[c];
        if (q[c] >= min_discharge_ && columns_[c].basin_width >= params_.river_min_basin_width) flow.channel[c] = 1;
        const std::uint32_t r = columns_[c].receiver;
        if (is_sea(r)) continue;
        if (!closed) {
            basin[r] += basin[c];
            course[r] = std::max(course[r], course[c] + 1);
            if (flow.channel[c]) flow.channel[r] = 1;
        }
        // Within a depression the deficit goes on to its exit; out of it,
        // what spills.
        q[r] += flow.pit[c] && flow.pit[r] ? q[c] : (closed ? 0.0 : std::max(0.0, q[c]));
        flow.raw[r] += flow.raw[c];
        flow.snow[r] += flow.snow[c];
        flow.area[r] += flow.area[c];
        for (std::size_t season = 0; season < S; ++season) {
            flow.raw_seasonal[season * n + r] += flow.raw_seasonal[season * n + c];
        }
    }
}

void Rivers::close_basins(const std::vector<std::uint32_t>& order, Flow& flow) {
    // Downstream first: depressions (by their exit), closed basins.
    const std::size_t n = columns_.size();
    flow.exit_of.assign(n, kNone);
    std::vector<std::vector<std::uint32_t>> members(n);
    for (const std::uint32_t c : order) {
        ColumnState& s = columns_[c];
        const std::uint32_t r = s.receiver;
        if (flow.pit[c]) {
            flow.exit_of[c] = is_exit(flow, c) ? c : flow.exit_of[r];
            if (in_closed_basin(flow, c)) members[flow.exit_of[c]].push_back(c);
        }
        s.endorheic = s.kind != WaterKind::Sea &&
                      (r == kNone || in_closed_basin(flow, c) || (!is_sea(r) && columns_[r].endorheic));
    }
    // A closed lake covers as much of its basin, lowest first, as its inflow
    // keeps wet; the rest is a dry bed, and the lake no higher than it.
    flow.wet.assign(n, 0);
    for (std::size_t c = 0; c < n; ++c) columns_[c].lake_level_km = columns_[c].level_km;
    for (std::size_t e = 0; e < n; ++e) {
        if (!flow.closed[e]) continue;
        std::vector<std::uint32_t>& m = members[e];
        double inflow = flow.q[e];  // what reaches the basin floor from around it
        for (const std::uint32_t c : m) inflow -= flow.local[c];
        std::sort(m.begin(), m.end(), [&](std::uint32_t a, std::uint32_t b) {
            return columns_[a].surface_km < columns_[b].surface_km;
        });
        double used = 0.0;
        for (const std::uint32_t c : m) {
            if (used + 0.5 * flow.lake_loss[c] > inflow) break;
            used += flow.lake_loss[c];
            flow.wet[c] = 1;
        }
        double level = columns_[e].level_km;
        for (const std::uint32_t c : m) {
            if (!flow.wet[c]) level = std::min(level, columns_[c].surface_km);
        }
        for (const std::uint32_t c : m) {
            if (flow.wet[c]) columns_[c].lake_level_km = level;
        }
    }
}

bool Rivers::in_closed_basin(const Flow& flow, std::size_t c) { return flow.pit[c] && flow.closed[flow.exit_of[c]]; }

double Rivers::lake_balance_m(const ColumnState& s) const {
    return s.precipitation_m - params_.lake_evaporation_scale * s.pet_m;
}

void Rivers::store_results(const Flow& flow) {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    seasonal_.assign(S * n, 0.0f);
    double land_area = 0.0, exorheic_area = 0.0;
    to_sea_ = max_discharge_ = 0.0;
    river_count_ = lake_count_ = 0;
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind == WaterKind::Sea) continue;
        const double raw = flow.raw[c];
        s.discharge = std::max(0.0, flow.closed[c] ? 0.0 : flow.q[c]);
        s.catchment_km2 = flow.area[c];
        s.snow_share = raw > 0.0 ? std::clamp(flow.snow[c] / raw, 0.0, 1.0) : 0.0;
        for (std::size_t season = 0; season < S; ++season) {
            const double shape = raw > 0.0 ? flow.raw_seasonal[season * n + c] / raw : 1.0;
            seasonal_[season * n + c] = static_cast<float>(s.discharge * shape);
        }
        if (in_closed_basin(flow, c)) {
            s.kind = flow.wet[c] ? WaterKind::Lake : WaterKind::DryLake;
        } else if (flow.deep[c]) {
            s.kind = WaterKind::Lake;
        } else if (flow.channel[c] && s.discharge >= min_discharge_ && s.discharge > 0.0) {
            s.kind = WaterKind::River;
            ++river_count_;
        }
        if (s.kind == WaterKind::Lake) {
            ++lake_count_;
            s.runoff_m = lake_balance_m(s);
            // The air cells whose centre lies under the lake's level, as the
            // rock of its shores (see VoxelPlanet): never above them.
            const RadialLayers& layers = planet_->grid().layers();
            const double level = planet_->terrain().radius_of(s.lake_level_km);
            for (std::uint32_t shell = planet_->columns()[c].rock_shells; shell < layers.num_shells(); ++shell) {
                const auto [ri, ro] = layers.shell_interval(shell);
                if (0.5 * (ri + ro) >= level) break;
                ++s.lake_shells;
            }
        }
        max_discharge_ = std::max(max_discharge_, s.discharge);
        if (is_sea(s.receiver) && s.receiver != kNone) to_sea_ += s.discharge;
        land_area += s.area_km2;
        if (!s.endorheic) exorheic_area += s.area_km2;
    }
    exorheic_share_ = land_area > 0.0 ? exorheic_area / land_area : 0.0;
    // Nor above the dry ground around it: the shallow shores of a lake that
    // spills lie under its level but are land, and its water would stand
    // over them as a wall (a closed lake's level already keeps under them).
    const auto& cols = planet_->columns();
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind != WaterKind::Lake) continue;
        for (const std::uint32_t nb : cols[c].neighbors) {
            const WaterKind k = columns_[nb].kind;
            if (k == WaterKind::Sea || k == WaterKind::Lake) continue;
            const std::uint32_t shore = cols[nb].rock_shells;
            s.lake_shells = std::min(s.lake_shells, shore > cols[c].rock_shells ? shore - cols[c].rock_shells : 0u);
        }
    }
}

void Rivers::order_rivers(const std::vector<std::uint32_t>& order) {
    // Upstream first: the highest order that flows into each column, and how
    // many rivers of it.
    const std::size_t n = columns_.size();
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

double Rivers::discharge_at(double t_days, std::size_t c) const {
    const auto now = detail::Moment::between_intervals(t_days, year_days_, seasons_);
    return now([&](int s) { return discharge_m3s(s, c); });
}

}  // namespace sphorex::surface
