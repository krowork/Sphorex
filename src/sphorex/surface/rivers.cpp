#include "sphorex/surface/rivers.hpp"
#include "../parallel.hpp"
#include "detail.hpp"
#include "drainage.hpp"

#include <algorithm>
#include <cmath>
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

Rivers::Rivers(std::shared_ptr<const terrain::VoxelPlanet> planet, const climate::SurfaceClimate& climate,
               const RiverParams& params, std::optional<climate::SnowParams> snow)
    : params_(params), planet_(std::move(planet)) {
    check(params_);
    if (!planet_ || !climate) throw std::invalid_argument("rivers: a planet and its climate are required");
    snow_ = snow.value_or(climate.precipitation().params().snow);
    climate::check(snow_);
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
    for (ColumnIndex c{0}; c < cols.size(); ++c) {
        ColumnState& s = columns_[c];
        s.area_km2 = cols[c].surface.tri.area(radius_km);
        s.kind = planet_->water_shells(cols[c]) > 0 ? WaterKind::Sea : WaterKind::Land;
        const double ice_m = s.kind == WaterKind::Sea ? 0.0 : map.land_ice_m(map.column_cell(c));
        s.surface_km = cols[c].terrain.elevation_km + ice_m / 1000.0;
        s.level_km = s.surface_km;
    }

    std::vector<double> input, snow_input;
    water_balance(climate, input, snow_input);
    route(input, snow_input);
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

void Rivers::water_balance(const climate::SurfaceClimate& climate, std::vector<double>& input,
                           std::vector<double>& snow_input) {
    const climate::ClimateMap& map = climate.map();
    const climate::Precipitation& precipitation = climate.precipitation();
    const std::size_t n = columns_.size();
    const auto samples = static_cast<std::size_t>(map.samples_per_year());
    const auto S = static_cast<std::size_t>(seasons_);
    // The rain of every step, per vertex of the climate's mesh.
    std::vector<VertexField<double>> rain_fields(samples);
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
            run_snowpack(block);
            run_off(block, input, snow_input);
        }
    });
}

void Rivers::read_weather(const climate::ClimateMap& climate, const std::vector<VertexField<double>>& rain_fields,
                          Block& block) const {
    const double dt_days = year_days_ / static_cast<double>(block.samples);
    for (std::size_t k = 0; k < block.samples; ++k) {
        const double t_mid = (static_cast<double>(k) + 0.5) * dt_days;
        const std::size_t row = k * Block::kColumns;
        for (ColumnIndex c{block.first}; c < block.end; ++c) {
            if (columns_[c].kind == WaterKind::Sea) continue;
            const std::size_t at = row + c - block.first;
            block.falls[at] = std::max(0.0, climate.column_vertex_field(c, rain_fields[k])) * dt_days;
            block.temperature[at] = climate.surface_temperature(t_mid, c);
        }
    }
}

void Rivers::run_snowpack(Block& block) {
    for (auto* v : {&block.pack, &block.peak, &block.liquid, &block.melt}) std::fill(v->begin(), v->end(), 0.0);
    const double dt_days = year_days_ / static_cast<double>(block.samples);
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
                const bool snows = snow_.snows(t);
                if (snows) {
                    pack += p;
                } else {
                    rain = p;
                }
                const double melted = std::min(pack, snow_.melt_mm(t, dt_days));
                pack -= melted;
                if (!record) continue;
                block.peak[j] = std::max(block.peak[j], pack);
                s.precipitation_m += p / 1000.0;
                if (snows) s.snowfall_m += p / 1000.0;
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
        s.land_runoff_m = s.runoff_m;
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

bool Rivers::is_sea(std::uint32_t c) const { return c == kNone || columns_[c].kind == WaterKind::Sea; }

/// The runoff gathered downstream, without the lakes' losses (m³/s).
struct Rivers::Gathered {
    std::vector<double> raw;           ///< annual mean
    std::vector<double> snow;          ///< part of raw that fell as snow
    std::vector<double> raw_seasonal;  ///< raw of each season, seasons × columns
    std::vector<double> area;          ///< drained through it (km²)
};

void Rivers::route(const std::vector<double>& input, const std::vector<double>& snow_input) {
    const auto& cols = planet_->columns();
    const std::size_t n = columns_.size();
    const double year_seconds = year_days_ * kSecondsPerDay;
    detail::DrainageGraph graph;
    graph.degree = 3;
    graph.neighbors.reserve(3 * n);
    graph.sea.resize(n);
    graph.surface_km.resize(n);
    graph.runoff_m3s.resize(n);
    graph.lake_m3s.resize(n);
    for (std::size_t c = 0; c < n; ++c) {
        const ColumnState& s = columns_[c];
        for (const std::uint32_t nb : cols[c].neighbors) graph.neighbors.push_back(nb);
        graph.sea[c] = s.kind == WaterKind::Sea ? 1 : 0;
        graph.surface_km[c] = s.surface_km;
        const double to_m3s = s.area_km2 * 1e6 / year_seconds;
        graph.runoff_m3s[c] = s.runoff_m * to_m3s;
        graph.lake_m3s[c] = lake_balance_m(s) * to_m3s;
    }
    const detail::Drainage drainage = detail::drain(
        graph, {.lake_min_depth_km = params_.lake_min_depth_m / 1000.0,
                .min_discharge = min_discharge_,
                .min_basin_width = params_.river_min_basin_width});
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        s.receiver = drainage.receiver[c];
        s.level_km = drainage.level_km[c];
        s.lake_level_km = drainage.lake_level_km[c];
        s.basin_width = drainage.basin_width[c];
        s.endorheic = drainage.endorheic[c] != 0;
    }
    store_results(drainage, gather_raw(drainage.order, input, snow_input));
    order_rivers(drainage.order);
}


Rivers::Gathered Rivers::gather_raw(const std::vector<std::uint32_t>& order, const std::vector<double>& input,
                                    const std::vector<double>& snow_input) const {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    Gathered g;
    g.raw.assign(n, 0.0);
    g.snow.assign(n, 0.0);
    g.area.assign(n, 0.0);
    for (const std::uint32_t c : order) {
        g.area[c] = columns_[c].area_km2;
        for (std::size_t season = 0; season < S; ++season) {
            g.raw[c] += input[season * n + c] / static_cast<double>(S);
            g.snow[c] += snow_input[season * n + c] / static_cast<double>(S);
        }
    }
    g.raw_seasonal = input;
    // Upstream first.
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const std::uint32_t c = *it;
        const std::uint32_t r = columns_[c].receiver;
        if (is_sea(r)) continue;
        g.raw[r] += g.raw[c];
        g.snow[r] += g.snow[c];
        g.area[r] += g.area[c];
        for (std::size_t season = 0; season < S; ++season) {
            g.raw_seasonal[season * n + r] += g.raw_seasonal[season * n + c];
        }
    }
    return g;
}

double Rivers::lake_balance_m(const ColumnState& s) const {
    return s.precipitation_m - params_.lake_evaporation_scale * s.pet_m;
}

void Rivers::store_results(const detail::Drainage& drainage, const Gathered& g) {
    const std::size_t n = columns_.size();
    const auto S = static_cast<std::size_t>(seasons_);
    seasonal_.assign(S * n, 0.0f);
    double land_area = 0.0, exorheic_area = 0.0;
    to_sea_ = max_discharge_ = 0.0;
    river_count_ = lake_count_ = 0;
    for (std::size_t c = 0; c < n; ++c) {
        ColumnState& s = columns_[c];
        if (s.kind == WaterKind::Sea) continue;
        const double raw = g.raw[c];
        s.discharge = drainage.discharge[c];
        s.catchment_km2 = g.area[c];
        s.snow_share = raw > 0.0 ? std::clamp(g.snow[c] / raw, 0.0, 1.0) : 0.0;
        for (std::size_t season = 0; season < S; ++season) {
            const double shape = raw > 0.0 ? g.raw_seasonal[season * n + c] / raw : 1.0;
            seasonal_[season * n + c] = static_cast<float>(s.discharge * shape);
        }
        s.kind = drainage.kind[c];
        if (s.kind == WaterKind::River) ++river_count_;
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
