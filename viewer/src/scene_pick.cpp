// Sphorex Viewer — picking a cell with the mouse and describing it.

#include "scene_pick.hpp"

#include "scene_colors.hpp"
#include "scene_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sphorex::viewer {

namespace {

/// Ray / sphere: does the ray (origin, unit dir) come within `radius` of `center`
/// at some t ≥ 0 no farther than `max_t`?
bool ray_hits_sphere(const Vec3& origin, const Vec3& dir, const Vec3& center, double radius,
                     double max_t) {
    const Vec3 oc = center - origin;
    const double t_closest = dot(oc, dir);
    const double d2 = oc.length_squared() - t_closest * t_closest;
    if (d2 > radius * radius) return false;
    const double half = std::sqrt(std::max(0.0, radius * radius - d2));
    return t_closest + half >= 0.0 && t_closest - half <= max_t;
}

/// Möller–Trumbore ray / triangle intersection (two-sided).
std::optional<double> ray_triangle(const Vec3& origin, const Vec3& dir, const Vec3& p0,
                                   const Vec3& p1, const Vec3& p2) {
    constexpr double kEps = 1e-12;
    const Vec3 e1 = p1 - p0;
    const Vec3 e2 = p2 - p0;
    const Vec3 h = cross(dir, e2);
    const double det = dot(e1, h);
    if (std::abs(det) < kEps) return std::nullopt;
    const double inv = 1.0 / det;
    const Vec3 s = origin - p0;
    const double u = inv * dot(s, h);
    if (u < 0.0 || u > 1.0) return std::nullopt;
    const Vec3 q = cross(s, e1);
    const double v = inv * dot(dir, q);
    if (v < 0.0 || u + v > 1.0) return std::nullopt;
    const double t = inv * dot(e2, q);
    if (t < 0.0) return std::nullopt;
    return t;
}

Vec3 vertex_at(const Scene& scene, std::size_t vertex) {
    const float* p = &scene.geometry.positions[vertex * 3];
    return {p[0], p[1], p[2]};
}

}  // namespace

std::optional<PickResult> pick(const Scene& scene, const Vec3& origin, const Vec3& dir_in) {
    const Vec3 dir = dir_in.normalized();
    std::optional<PickResult> best;
    double best_t = std::numeric_limits<double>::infinity();
    auto try_cell = [&](std::size_t i) {
        const SceneCell& c = scene.geometry.cells[i];
        if (!ray_hits_sphere(origin, dir, c.bound_center, c.bound_radius, best_t)) return;
        for (std::size_t t = c.first_triangle; t < c.first_triangle + c.triangle_count; ++t) {
            const auto hit = ray_triangle(origin, dir, vertex_at(scene, 3 * t), vertex_at(scene, 3 * t + 1),
                                          vertex_at(scene, 3 * t + 2));
            if (hit && *hit < best_t) {
                best_t = *hit;
                best = PickResult{i, origin + dir * *hit, *hit};
            }
        }
    };
    for (const CellBlock& block : scene.geometry.cell_blocks) {
        if (!ray_hits_sphere(origin, dir, block.bound_center, block.bound_radius, best_t)) continue;
        for (std::size_t i = block.first; i < block.end; ++i) try_cell(i);
    }
    return best;
}

bool verify_pick(const Scene& scene, const PickResult& hit) {
    const SceneCell& c = scene.geometry.cells[hit.cell_index];
    const VolumeCell& cell = c.cell;
    Vec3 p = c.to_cell(hit.point);
    // The hit lies on the cell boundary; move it slightly towards the
    // centroid so the lateral query is unambiguous. The side walls lie in
    // the exact great-circle planes, so this is enough sideways.
    p = p + (c.pivot - p) * 1e-3;
    // Radially the mesh is only a polyhedral approximation: every edge of a
    // cap or a wall that follows an arc is a chord, which dips below its
    // sphere. A hit on the lower edge of a side wall (seen on rough planets,
    // where the walls are exposed) can thus lie just under r_inner, in the
    // shell below, by more than the nudge above moves it. Accept the sag of
    // the tessellation and clamp the radius into the shell.
    const SphericalTri& t = cell.tri;
    const double edge = std::max({angle_between(t.a, t.b), angle_between(t.b, t.c), angle_between(t.c, t.a)});
    // Every point of a flat mesh triangle is within one segment of a vertex
    // on the sphere, so its depth below the sphere is at most r·(1 − cos θ).
    const double segment = edge / static_cast<double>(std::max(1, scene.geometry.tessellation_used));
    const double sag = cell.r_outer * (1.0 - std::cos(segment));
    const double eps = 1e-9 * cell.r_outer;
    const double r = p.length();
    if (r <= 0.0 || r < cell.r_inner - sag - eps || r > cell.r_outer + eps) return false;
    const double margin = 1e-3 * (cell.r_outer - cell.r_inner);
    p = p * (std::clamp(r, cell.r_inner + margin, cell.r_outer - margin) / r);
    const ViewSettings& s = scene.settings;
    const auto id = point_to_cell(p, s.depth, s.num_shells, s.radial_mode, s.r_min, s.radius);
    return id && *id == c.cell.id;
}

namespace {

/// Calls add(from, to, exposed) for each segment of the edges of a cell, where
/// `exposed` tells whether one of the two faces that meet there is drawn.
template <class Add>
void for_each_edge(const SceneCell& sc, int k, Add&& add) {
    const CellFaces& faces = sc.faces;
    const std::array<Vec3, 3> corners{sc.cell.tri.a, sc.cell.tri.b, sc.cell.tri.c};
    auto arc = [&](const Vec3& u, const Vec3& v, double r, bool exposed) {
        for (int s = 0; s < k; ++s) {
            const Vec3 d0 = (static_cast<double>(k - s) * u + static_cast<double>(s) * v).normalized();
            const Vec3 d1 = (static_cast<double>(k - s - 1) * u + static_cast<double>(s + 1) * v).normalized();
            add(sc.to_display(d0 * r), sc.to_display(d1 * r), exposed);
        }
    };
    for (std::size_t e = 0; e < 3; ++e) {  // as SphericalTri::edge(): the one opposite corner e
        const Vec3& u = corners[(e + 1) % 3];
        const Vec3& v = corners[(e + 2) % 3];
        arc(u, v, sc.cell.r_outer, faces.outer || faces.walls[e]);
        if (sc.cell.r_inner > 0.0) arc(u, v, sc.cell.r_inner, faces.inner || faces.walls[e]);
    }
    for (std::size_t c = 0; c < 3; ++c) {
        add(sc.to_display(corners[c] * sc.cell.r_inner), sc.to_display(corners[c] * sc.cell.r_outer),
            faces.walls[(c + 1) % 3] || faces.walls[(c + 2) % 3]);
    }
}

}  // namespace

void append_cell_edges(const SceneCell& sc, int k, std::vector<Vec3>& out) {
    for_each_edge(sc, k, [&](const Vec3& from, const Vec3& to, bool) {
        out.push_back(from);
        out.push_back(to);
    });
}

SceneEdges scene_edges(const Scene& scene) {
    // Cells that share an edge work out its ends from their own corners, which
    // may differ in the last bits: they are told apart in steps far larger.
    using Ends = std::array<std::int64_t, 6>;
    struct Segment {
        Ends ends;
        Vec3 from, to;
        std::size_t order;
        bool exposed;
    };
    const double step = 1e-7 * scene.settings.radius;
    std::vector<Segment> segments;
    for (const SceneCell& cell : scene.geometry.cells) {
        for_each_edge(cell, scene.geometry.tessellation_used, [&](const Vec3& from, const Vec3& to, bool exposed) {
            auto rounded = [&](const Vec3& p) {
                return std::array<std::int64_t, 3>{std::llround(p.x / step), std::llround(p.y / step),
                                                   std::llround(p.z / step)};
            };
            const auto [a, b] = std::minmax({rounded(from), rounded(to)});
            segments.push_back({{a[0], a[1], a[2], b[0], b[1], b[2]}, from, to, segments.size(), exposed});
        });
    }
    // Those that are the same together, the exposed first.
    std::sort(segments.begin(), segments.end(), [](const Segment& a, const Segment& b) {
        return std::tie(a.ends, b.exposed, a.order) < std::tie(b.ends, a.exposed, b.order);
    });
    segments.erase(std::unique(segments.begin(), segments.end(),
                               [](const Segment& a, const Segment& b) { return a.ends == b.ends; }),
                   segments.end());
    // Back to the order of the cells, which keeps close those that are.
    std::sort(segments.begin(), segments.end(), [](const Segment& a, const Segment& b) {
        return std::tie(b.exposed, a.order) < std::tie(a.exposed, b.order);
    });
    SceneEdges edges;
    edges.points.reserve(2 * segments.size());
    for (const Segment& s : segments) {
        edges.points.push_back(s.from);
        edges.points.push_back(s.to);
        if (s.exposed) edges.exposed += 2;
    }
    return edges;
}

namespace {

/// The lines of a cell's description.
class Description {
public:
    /// Adds a line, through a printf format.
    template <typename... Args>
    void add(const char* format, Args... args) {
        char buf[160];
        std::snprintf(buf, sizeof buf, format, args...);
        lines_.emplace_back(buf);
    }

    [[nodiscard]] std::vector<std::string> take() { return std::move(lines_); }

private:
    std::vector<std::string> lines_;
};

/// Its place in the grid and its measures.
void describe_geometry(Description& d, const SceneCell& sc, const Scene& scene) {
    const CellId id = sc.cell.id;
    const int oct = id.octant();
    const int t = id.base_triangle();
    const std::array<int, 3> axes = base_triangle_axes(t);
    const auto major = static_cast<std::size_t>(axes[0]);
    const auto middle = static_cast<std::size_t>(axes[1]);
    const auto minor = static_cast<std::size_t>(axes[2]);

    std::string path;
    for (int level = 1; level <= id.depth(); ++level) path += id.child_at_level(level) ? '1' : '0';
    if (path.empty()) path = "(root)";

    d.add("CellId      %s", id.to_string().c_str());
    d.add("raw         0x%016llx", static_cast<unsigned long long>(id.raw()));
    d.add("octant      %d  (%cx %cy %cz)", oct, (oct & 1) ? '-' : '+', (oct & 2) ? '-' : '+', (oct & 4) ? '-' : '+');
    d.add("base tri    T%d  (|%c|>=|%c|>=|%c|)  global #%d", t, kAxisName[major], kAxisName[middle],
          kAxisName[minor], id.base_index());
    d.add("kite / pair K%d / P%d", kite_index(id), pair_index(id));
    d.add("depth       n=%d  path %s", id.depth(), path.c_str());
    d.add("shell       %u of %u  [%.5f, %.5f]", id.shell(), scene.settings.num_shells, sc.cell.r_inner,
          sc.cell.r_outer);
    d.add("volume      %.6e", sc.cell.volume());
    d.add("solid angle %.6e sr", sc.cell.solid_angle());
    d.add("outer area  %.6e   inner area %.6e", sc.cell.outer_area(), sc.cell.inner_area());
    const auto ang = sc.cell.tri.angles();
    d.add("angles      a %.2f  b %.2f  c %.2f deg", ang[0] * kRadToDeg, ang[1] * kRadToDeg, ang[2] * kRadToDeg);
    d.add("centroid    (%.4f, %.4f, %.4f)", sc.pivot.x, sc.pivot.y, sc.pivot.z);
}

/// What it holds, its column and its plate.
void describe_terrain(Description& d, const SceneCell& sc, const Scene& scene) {
    const terrain::VoxelPlanet& planet = *scene.models.planet;
    const terrain::Column& col = planet.columns()[sc.column];
    const terrain::TerrainSample& ts = col.terrain;
    d.add("material    %s   (cell %.2f .. %.2f km)",
          procgen::to_string(cell_kind(scene, sc.column, sc.cell.id.shell())), planet.terrain().elevation_of(sc.cell.r_inner),
          planet.terrain().elevation_of(sc.cell.r_outer));
    d.add("column      elevation %.2f km, sea %.2f km", ts.elevation_km, planet.sea_level_km());
    d.add("            rock %u + water %u shells", col.rock_shells, planet.water_shells(col));
    d.add("plate       #%d %s", ts.plate, terrain::to_string(ts.crust));
    d.add("boundary    %s with #%d (%s), %.0f km", terrain::to_string(ts.boundary), ts.neighbor_plate,
          terrain::to_string(ts.neighbor_crust), ts.boundary_distance_km);
    d.add("rates       closing %+.2f  shear %.2f", ts.closing_rate, ts.shear_rate);
}

/// The temperature and the ice of its column, now and over the year.
void describe_climate(Description& d, const SceneCell& sc, const Scene& scene, const StormEffect& storm) {
    const ColumnIndex column{sc.column};
    const climate::ClimateMap& m = scene.models.climate.map();
    const double now = scene.color_time_days;
    const MeshCellIndex cell = m.column_cell(column);
    const bool land = m.column_is_land(column);
    const climate::ClimateMap::ColumnYear year = m.column_year(column);
    d.add("climate     lat %+.1f deg, %.1f C now, ice %.0f%%", latitude(sc.pivot) * kRadToDeg,
          m.surface_temperature(now, column) + storm.warmth_k, 100.0 * m.ice(now, column));
    d.add("            year %.1f C (%.1f .. %.1f), ice %.0f%% of it", year.mean, year.min, year.max,
          100.0 * year.ice_season);
    d.add("            %s, climate cell %.0f%% land", land ? "land" : "sea", 100.0 * m.land_fraction(cell));
    if (scene.models.biomes && scene.models.biomes->kind(column) != surface::Biome::Sea) {
        d.add("biome       %s", surface::to_string(scene.models.biomes->kind(column)));
    }
    if (!land) {
        d.add("            sea ice %.2f m now", m.sea_ice_thickness(now, column));
    } else if (scene.models.glaciation) {
        d.add("            ice sheet %.0f m, balance %+.2f m/yr", m.land_ice_m(cell),
              scene.models.glaciation->balance_m_per_year()[cell]);
    }
}

/// The rain or snow that falls on its column in the clouds shown, if any.
void describe_falling(Description& d, const SceneCell& sc, const Scene& scene) {
    if (!scene.planet_cells) return;
    const procgen::PlanetCells& cells = *scene.planet_cells;
    const procgen::CellKind falling = cells.falling(sc.column);
    if (falling == procgen::CellKind::Air) return;
    const auto [first, end] = cells.rain_shells(sc.column);
    d.add("            %s here now, %.1f mm/day, %.1f km deep",
          falling == procgen::CellKind::Snow ? "snowing" : "raining",
          cells.clouds()->genera().local_rain_mm_day(cells.cloud(sc.column)),
          scene.models.planet->terrain().boundary_elevation_km(end) - scene.models.planet->terrain().boundary_elevation_km(first));
}

/// The compass point that a wind at `position` blows from (z = spin axis).
const char* wind_origin(const Vec3& wind, const Vec3& position) {
    static constexpr const char* kCompass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const TangentFrame f = tangent_frame(position);
    const double from = std::fmod(std::atan2(-dot(wind, f.east), -dot(wind, f.north)) * kRadToDeg + 360.0, 360.0);
    return kCompass[static_cast<int>(std::lround(from / 45.0)) % 8];
}

/// The rain, the storms, the wind and the clouds over its column.
void describe_weather(Description& d, const SceneCell& sc, const Scene& scene, const StormEffect& storm) {
    const ColumnIndex column{sc.column};
    const climate::ClimateMap& m = scene.models.climate.map();
    const climate::Precipitation& pr = scene.models.climate.precipitation();
    const double now = scene.color_time_days;
    const MeshCellIndex cell = m.column_cell(column);
    const double annual = pr.annual_precipitation_m(cell);
    d.add("rain        %.1f mm/day now, %.2f m/yr (%.0f%% snow)",
          storm.rain * m.column_field(column, pr.precipitation().field(now)),
          m.column_field(column, pr.annual_precipitation_m()),
          annual > 0.0 ? 100.0 * pr.annual_snowfall_m(cell) / annual : 0.0);
    describe_falling(d, sc, scene);
    if (std::abs(storm.warmth_k) >= 0.5 || std::abs(storm.rain - 1.0) >= 0.1) {
        d.add("storm       %+.1f C, %.1f x the season's rain", storm.warmth_k, storm.rain);
    }
    const int k = pr.sample_at(now);
    const Vec3 wind = pr.wind().sample(k, cell);
    d.add("            wind %.1f m/s from %s, soil %.0f%% wet, vapour %.0f mm", wind.length(),
          wind_origin(wind, sc.pivot), 100.0 * pr.soil().sample(k, cell), pr.vapor().sample(k, cell));
    d.add("clouds      %.0f%% of the sky now, %.0f%% per year, %.2f mm water",
          100.0 * m.column_field(column, pr.cloud_cover().field(now)),
          100.0 * m.column_field(column, pr.annual_cloud_cover()), pr.cloud_water().sample(k, cell));
    if (scene.planet_cells && scene.models.clouds) {
        const procgen::PlanetCells& cells = *scene.planet_cells;
        const clouds::CloudField::Sample& sample = cells.cloud(column);
        const double sea = scene.models.planet->sea_level_km();
        auto layer = [&](std::array<std::uint32_t, 2> shells, clouds::CloudGenus genus, const char* where) {
            const auto [first, end] = shells;
            if (first >= end) return;
            d.add("            %s (%s) %s, %.1f to %.1f km over the sea", clouds::to_string(genus),
                  clouds::abbreviation(genus), where, scene.models.planet->terrain().boundary_elevation_km(first) - sea,
                  scene.models.planet->terrain().boundary_elevation_km(end) - sea);
        };
        layer(cells.high_cloud_shells(column), scene.models.clouds->genera().high_genus(sample), "high over it");
        layer(cells.cloud_shells(column), scene.models.clouds->genera().genus(sample), "over it");
    }
}

/// The fresh water of its column: runoff, snowpack, discharge and basin.
void describe_rivers(Description& d, const SceneCell& sc, const Scene& scene) {
    const surface::Rivers& rv = *scene.models.rivers;
    const std::size_t c = sc.column;
    d.add("water       %s%s, runoff %.2f of %.2f m/yr%s", surface::to_string(rv.kind(c)),
          rv.endorheic(c) ? " (closed basin)" : "", rv.runoff_m(c), rv.precipitation_m(c),
          rv.permanent_snow(c) ? ", snow all year" : "");
    if (rv.peak_snowpack_m(c) > 0.0) {
        d.add("            snowpack up to %.0f mm, %.0f%% of the year's water", 1000.0 * rv.peak_snowpack_m(c),
              rv.precipitation_m(c) > 0.0 ? 100.0 * rv.snowfall_m(c) / rv.precipitation_m(c) : 0.0);
    }
    double lo = rv.discharge_m3s(0, c), hi = lo;
    for (int season = 1; season < rv.seasons(); ++season) {
        lo = std::min(lo, rv.discharge_m3s(season, c));
        hi = std::max(hi, rv.discharge_m3s(season, c));
    }
    d.add("discharge   %.0f m3/s now, %.0f per year (%.0f..%.0f), %.0f%% snowmelt",
          rv.discharge_at(scene.color_time_days, c), rv.discharge_m3s(c), lo, hi, 100.0 * rv.snowmelt_share(c));
    d.add("            basin %.0f thousand km2, %.1f columns wide%s", rv.catchment_km2(c) / 1000.0, rv.basin_width(c),
          rv.strahler(c) > 0 ? (", Strahler order " + std::to_string(rv.strahler(c))).c_str() : "");
}

}  // namespace

std::vector<std::string> describe_cell(const SceneCell& sc, const Scene& scene) {
    Description d;
    describe_geometry(d, sc, scene);
    if (!scene.models.planet) return d.take();
    describe_terrain(d, sc, scene);
    if (scene.models.climate) {
        const StormEffect storm = scene.planet_cells
                                      ? scene.planet_cells->storm_effect(ColumnIndex{sc.column}, scene.weather)
                                      : StormEffect{};
        describe_climate(d, sc, scene, storm);
        describe_weather(d, sc, scene, storm);
    }
    if (scene.models.rivers && scene.models.rivers->kind(sc.column) != surface::WaterKind::Sea) describe_rivers(d, sc, scene);
    return d.take();
}

}  // namespace sphorex::viewer
