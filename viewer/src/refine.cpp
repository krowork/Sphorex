// Sphorex Viewer — cells finer than the planet's, near the eye (refine.hpp).
#include "refine.hpp"

#include "view_settings.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace sphorex::viewer {

std::shared_ptr<const RefineSource> RefineSource::of(const Scene& scene, double bottom) {
    const SceneGeometry& geometry = scene.geometry;
    if (!scene.models.planet || !clouds_fit(scene.settings) || scene.models.planet->grid().depth() < kDetailPatchDepth) {
        return nullptr;
    }
    const terrain::VoxelPlanet& planet = *scene.models.planet;
    const std::size_t columns = planet.columns().size();
    auto source = std::make_shared<RefineSource>();
    source->planet = scene.models.planet;
    source->bottom = bottom;
    source->ground.assign(columns, 0);
    source->water.assign(columns, 0);
    source->ground_color.assign(columns, kNoColor);
    source->water_color.assign(columns, kNoColor);
    // The top cell of each column's ground and of its water.
    for (std::size_t i = 0; i < geometry.cells.size(); ++i) {
        const SceneCell& cell = geometry.cells[i];
        if (cell.column >= columns) continue;
        const bool water = i >= geometry.first_water_cell;
        const auto top = static_cast<std::uint16_t>(cell.cell.id.shell() + 1);
        std::uint16_t& shells = (water ? source->water : source->ground)[cell.column];
        if (top > shells) {
            shells = top;
            (water ? source->water_color : source->ground_color)[cell.column] = static_cast<std::uint32_t>(i);
        }
    }
    source->near_water = source->water;
    source->near_water_color = source->water_color;
    for (std::size_t c = 0; c < columns; ++c) {
        if (source->water[c] > 0) continue;
        for (const std::uint32_t n : planet.columns()[c].neighbors) {
            if (source->water[n] > source->near_water[c]) {
                source->near_water[c] = source->water[n];
                source->near_water_color[c] = source->water_color[n];
            }
        }
    }
    return source;
}

int finer_rock(const terrain::VoxelPlanet& planet, std::size_t column, const SphericalTri& cell) {
    return static_cast<int>(planet.terrain().rock_shells_at(cell.centroid())) -
           static_cast<int>(planet.columns()[column].rock_shells);
}

namespace {

/// Writes triangles into RefinedFaces.
class Writer {
public:
    explicit Writer(RefinedFaces& out) : out_(out) {}

    /// Wound counter-clockwise seen from where `outward` points.
    void triangle(std::array<std::pair<Vec3, Vec3>, 3> v, const Vec3& outward, std::uint32_t color,
                  double water_shells) {
        if (dot(cross(v[1].first - v[0].first, v[2].first - v[0].first), outward) < 0.0) std::swap(v[1], v[2]);
        for (const auto& [p, n] : v) {
            for (const double x : {p.x, p.y, p.z}) out_.positions.push_back(static_cast<float>(x));
            for (const double x : {n.x, n.y, n.z}) out_.normals.push_back(static_cast<float>(x));
            out_.colors.push_back(color);
            out_.water_shells.push_back(static_cast<float>(water_shells));
        }
    }
    /// The top of a cell, at radius `r`.
    void cap(const SphericalTri& t, double r, std::uint32_t color, double water_shells) {
        const Vec3 a = t.a.normalized(), b = t.b.normalized(), c = t.c.normalized();
        triangle({{{a * r, a}, {b * r, b}, {c * r, c}}}, t.vertex_centroid(), color, water_shells);
    }
    /// A wall along the edge from `u0` to `v0`, from radius `below` up to
    /// `top`, facing out of the cell whose edge it is, towards `inside`.
    void wall(const Vec3& u0, const Vec3& v0, const Vec3& inside, double below, double top, std::uint32_t color,
              double water_shells) {
        const Vec3 u = u0.normalized(), v = v0.normalized();
        Vec3 normal = cross(u, v).normalized();
        if (dot(normal, inside) > 0.0) normal = -normal;
        triangle({{{u * below, normal}, {v * below, normal}, {v * top, normal}}}, normal, color, water_shells);
        triangle({{{u * below, normal}, {v * top, normal}, {u * top, normal}}}, normal, color, water_shells);
    }

private:
    RefinedFaces& out_;
};

constexpr std::size_t kOutside = static_cast<std::size_t>(-1);

}  // namespace

RefinedFaces refine_patch(const RefineSource& source, std::size_t patch, int extra) {
    const terrain::VoxelPlanet& planet = *source.planet;
    const RadialLayers& layers = planet.grid().layers();
    const int depth = planet.grid().depth() + extra;
    const int below = depth - kDetailPatchDepth;  // a patch holds 2^below cells
    const std::size_t first = patch << below;
    const std::size_t count = std::size_t{1} << below;

    struct Cell {
        SphericalTri tri;
        std::uint32_t ground = 0, water = 0;  // shells up to their tops (0: none)
        std::uint32_t ground_color = RefineSource::kNoColor, water_color = RefineSource::kNoColor;
        std::array<std::size_t, 3> across{};  // within the patch, else kOutside
    };
    std::vector<Cell> cells(count);
    const std::uint32_t shells = layers.num_shells();
    for (std::size_t i = 0; i < count; ++i) {
        Cell& cell = cells[i];
        const CellId id = surface_cell_id(first + i, depth);
        cell.tri = surface_triangle(id);
        const std::size_t c = (first + i) >> extra;  // the planet's column it lies in
        const std::array<CellId, 3> across = edge_neighbors(id);
        for (std::size_t e = 0; e < 3; ++e) {
            const std::size_t n = surface_index(across[e]);
            cell.across[e] = n >> below == patch ? n - first : kOutside;
        }
        if (source.ground[c] > 0) {
            // What lies on the column's rock lies on the cell's too.
            const int ground = static_cast<int>(source.ground[c]) + finer_rock(planet, c, cell.tri);
            cell.ground = static_cast<std::uint32_t>(std::clamp(ground, 1, static_cast<int>(shells)));
            cell.ground_color = source.ground_color[c];
        }
        const bool own = source.water[c] > 0;
        const std::uint32_t water = own ? source.water[c] : source.near_water[c];
        if (water > cell.ground) {
            cell.water = water;
            cell.water_color = own ? source.water_color[c] : source.near_water_color[c];
        }
    }

    RefinedFaces out;
    Writer writer(out);
    for (const bool is_water : {false, true}) {
        if (is_water) out.first_water = out.vertices();
        for (const Cell& cell : cells) {
            const std::uint32_t top_shells = is_water ? cell.water : cell.ground;
            if (top_shells == 0) continue;
            const double top = layers.boundary(top_shells);
            const std::uint32_t color = is_water ? cell.water_color : cell.ground_color;
            const double water_shells =
                is_water ? std::min<double>(top_shells - cell.ground, SceneCell::kMaxWaterShells) : 0.0;
            writer.cap(cell.tri, top, color, water_shells);
            for (int e = 0; e < 3; ++e) {
                const std::size_t n = cell.across[static_cast<std::size_t>(e)];
                double low = 0.0;
                if (n == kOutside) {
                    if (is_water) continue;  // as high as the water across
                    low = source.bottom;
                } else {
                    const Cell& next = cells[n];
                    const std::uint32_t under = is_water ? std::max(next.ground, next.water) : next.ground;
                    low = under == 0 ? layers.r_min() : layers.boundary(under);
                }
                if (low >= top) continue;
                const auto [u, v] = cell.tri.edge(e);
                writer.wall(u, v, cell.tri.vertex_centroid(), low, top, color, water_shells);
            }
        }
    }
    return out;
}

}  // namespace sphorex::viewer
