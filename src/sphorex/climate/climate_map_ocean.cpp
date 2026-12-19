// ClimateMap: the wind-driven currents of its seas and the cold water the
// wind brings up at their coasts.
#include "sphorex/climate/climate_map.hpp"
#include "detail.hpp"

#include "sphorex/grid.hpp"
#include "sphorex/math_geo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace sphorex::climate {

namespace {

using detail::kDeg;

constexpr double kEarthDayHours = 23.934;
constexpr double kSeaWaterDensity = 1025.0;  // kg/m³
/// The wind's stress on the sea: ρ_air · C_d · |u| · u.
constexpr double kAirDensity = 1.2;      // kg/m³
constexpr double kDragCoefficient = 1.3e-3;

/// Without winds, the mean winds of the pressure belts (Precipitation's,
/// for its default hadley_edge_deg and max_deflection_deg): the stress of
/// their peak on the sea (N/m²), the trades and the polar easterlies weaker
/// than the westerlies, as on the Earth.
constexpr double kHadleyEdgeDeg = 30.0;
constexpr double kTurnDeg = 70.0;
constexpr double kWindStress = 0.1;
constexpr double kTradesShare = 0.7;
constexpr double kPolarShare = 0.3;
/// The friction of the gyres (Stommel's): the width of their western
/// boundary currents (km). The mesh's cells are wider, so the currents are
/// as wide as one of them.
constexpr double kBoundaryKm = 200.0;
/// A flow that meets no coast (around a planet of sea) is damped over this
/// distance (km) instead.
constexpr double kOpenSeaKm = 3000.0;
/// The most a gyre carries (m³/s): 150 Sv, about the Antarctic circumpolar current.
constexpr double kMostTransport = 150e6;
/// Cells at least this much sea take part in the currents.
constexpr double kWetShare = 0.5;
/// The Ekman transport is not worked out closer to the equator than this,
/// where the spin has no hold.
constexpr double kEkmanFromDeg = 3.0;

/// Wind stress of the belts at a latitude (N/m², towards the east and the pole).
std::pair<double, double> belt_stress(double latitude, double hadley) {
    const double a = std::abs(latitude);
    // The latitude stretched so that the belts fall at 0, ±hadley, ±60° and
    // ±90° (as Precipitation's pressure −cos 6x).
    const double x = a < hadley ? (kPi / 6.0) * a / hadley
                                : kPi / 6.0 + (kPi / 3.0) * (a - hadley) / std::max(kPi / 2.0 - hadley, 1e-3);
    const double share = x < kPi / 6.0 ? kTradesShare : x < kPi / 3.0 ? 1.0 : kPolarShare;
    // Down the pressure gradient (towards the equator in the trades), turned by the spin.
    const double down = -kWindStress * share * std::sin(6.0 * x);
    return {down * std::sin(kTurnDeg * kDeg), down * std::cos(kTurnDeg * kDeg)};
}

}  // namespace

void ClimateMap::build_ocean(const YearlyField<Vec3>* wind) {
    const ClimateParams& p = params_;
    const SurfaceMesh& mesh = *mesh_;
    const std::size_t n = cells_.size();
    const int steps = p.steps_per_year;
    ocean_flow_.assign(n, {0.0, 0.0, 0.0});
    upwelling_ = {steps, n, year_days_, SampleKind::State};
    current_.assign(n, Vec3{});
    if (p.ocean_currents <= 0.0 && p.upwelling <= 0.0) return;

    const double radius = planet_radius_km_ * 1000.0;
    const double spin = 2.0 * kPi / (star_.sidereal_day_hours() * 3600.0);
    const double hadley = std::clamp(kHadleyEdgeDeg * std::sqrt(star_.sidereal_day_hours() / kEarthDayHours), 15.0, 60.0) * kDeg;
    std::vector<char> wet(n);
    for (std::size_t i = 0; i < n; ++i) wet[i] = 1.0 - cells_[i].land >= kWetShare;

    // The wind's stress on the sea, every snapshot, and over the year.
    std::vector<Vec3> stress(static_cast<std::size_t>(steps) * n);
    std::vector<Vec3> mean_stress(n);
    for (std::size_t i = 0; i < n; ++i) {
        const TangentFrame frame = tangent_frame(mesh.centroid(i));
        const double lat = cells_[i].latitude;
        const auto [east, pole] = belt_stress(lat, hadley);
        const Vec3 belts = frame.east * east + frame.north * (lat >= 0.0 ? pole : -pole);
        for (int k = 0; k < steps; ++k) {
            Vec3 tau = belts;
            if (wind) {
                const Vec3& u = wind->sample(k, i);
                tau = u * (kAirDensity * kDragCoefficient * u.length());
            }
            stress[static_cast<std::size_t>(k) * n + i] = tau;
            mean_stress[i] += tau * (1.0 / steps);
        }
    }

    if (p.ocean_currents > 0.0) {
        // Stommel's gyres: r ∇²ψ + β ∂ψ/∂x = curl τ / ρ for the transport ψ
        // (m³/s) of the wind-driven layer, ψ = 0 on the coasts. β ∂ψ/∂x is
        // taken from the east (upwind: what the gyres' interior gets from
        // the eastern coast), so the currents crowd against the western
        // coasts. ψ is solved at the mesh's vertices; the flow across a
        // cells' edge is the difference of ψ at its ends, so no water is made
        // or lost in any cell.
        const std::vector<Vec3>& vertices = mesh.vertices();
        const std::size_t nv = vertices.size();
        // Coasts: the vertices of any dry cell.
        std::vector<char> coast(nv, 0);
        for (std::size_t i = 0; i < n; ++i) {
            if (!wet[i]) {
                for (const std::uint32_t v : mesh.cell_vertices(i)) coast[v] = 1;
            }
        }
        // The curl of the mean stress in each cell, as the divergence of
        // τ × up: the flux of that across its edges.
        std::vector<double> curl(n, 0.0);
        for (const SurfaceMesh::Edge& edge : mesh.edges()) {
            const Vec3 up = mesh.centroid(edge.a) + mesh.centroid(edge.b);
            const Vec3 turned = cross(mean_stress[edge.a] + mean_stress[edge.b], up) * (0.5 / up.length());
            const double flux = dot(turned, edge.direction) * edge.length * radius;
            curl[edge.a] += flux;
            curl[edge.b] -= flux;
        }
        for (std::size_t i = 0; i < n; ++i) curl[i] /= mesh.area(i) * radius * radius;
        // The vertices' links, one per edge of the cells: the edge joins two
        // vertices and separates the cells whose centroids bound their dual
        // cells.
        struct Link {
            std::uint32_t to = 0;
            double weight = 0.0;  ///< r · face / distance, plus β · face where `to` lies to the east
        };
        std::vector<std::vector<Link>> links(nv);
        std::vector<std::array<std::uint32_t, 2>> ends(mesh.edges().size());
        const double friction = 2.0 * spin / radius * kBoundaryKm * 1000.0;  // r = β at the equator × the width
        for (std::size_t e = 0; e < mesh.edges().size(); ++e) {
            const SurfaceMesh::Edge& edge = mesh.edges()[e];
            const auto& va = mesh.cell_vertices(edge.a);
            const auto& vb = mesh.cell_vertices(edge.b);
            std::size_t found = 0;
            for (const std::uint32_t u : va) {
                if (std::find(vb.begin(), vb.end(), u) != vb.end() && found < 2) ends[e][found++] = u;
            }
            const double face = edge.distance * radius;  // between the centroids
            const double apart = edge.length * radius;   // between the vertices
            for (std::size_t s = 0; s < 2; ++s) {
                const std::uint32_t u = ends[e][s];
                const std::uint32_t v = ends[e][1 - s];
                const TangentFrame frame = tangent_frame(vertices[u]);
                Vec3 towards = vertices[v] - frame.up * dot(vertices[v], frame.up);
                const double length = towards.length();
                if (length > 0.0) towards *= 1.0 / length;
                const double beta = 2.0 * spin * std::cos(latitude(vertices[u])) / radius;
                const double east = std::max(0.0, dot(towards, frame.east));
                links[u].push_back({v, friction * face / apart + beta * east * face});
            }
        }
        // The curl at each vertex (the mean of the cells around it), over
        // its dual cell: curl τ / ρ times its area (m³/s²).
        std::vector<double> forcing(nv, 0.0);
        for (std::size_t v = 0; v < nv; ++v) {
            if (!coast[v]) forcing[v] = mesh.vertex_mean(std::span<const double>(curl), v) / kSeaWaterDensity *
                                        mesh.vertex_area(v) / 3.0 * radius * radius;
        }
        // Gauss–Seidel: the system is diagonally dominant (an M-matrix).
        const double damping = friction / (kOpenSeaKm * kOpenSeaKm * 1e6);
        std::vector<double> psi(nv, 0.0);
        for (int sweep = 0; sweep < 20000; ++sweep) {
            double change = 0.0, largest = 0.0;
            for (std::size_t v = 0; v < nv; ++v) {
                if (coast[v]) continue;
                double sum = 0.0, diagonal = damping * mesh.vertex_area(v) / 3.0 * radius * radius;
                for (const Link& l : links[v]) {
                    sum += l.weight * psi[l.to];
                    diagonal += l.weight;
                }
                const double next = (sum - forcing[v]) / diagonal;
                change = std::max(change, std::abs(next - psi[v]));
                largest = std::max(largest, std::abs(next));
                psi[v] = next;
            }
            if (change <= 1e-7 * largest) break;
        }
        for (double& value : psi) value = std::clamp(value * p.ocean_currents, -kMostTransport, kMostTransport);
        // The flow across each edge, to the right of the way from one end to
        // the other: ψ there minus ψ here.
        for (std::size_t e = 0; e < mesh.edges().size(); ++e) {
            const SurfaceMesh::Edge& edge = mesh.edges()[e];
            if (!wet[edge.a] || !wet[edge.b]) continue;
            const std::uint32_t u = ends[e][0], v = ends[e][1];
            const Vec3 right = cross(vertices[v] - vertices[u], vertices[u] + vertices[v]);
            const double sign = dot(right, mesh.centroid(edge.b) - mesh.centroid(edge.a)) > 0.0 ? 1.0 : -1.0;
            const double to_b = sign * (psi[u] - psi[v]);
            for (std::size_t side = 0; side < 3; ++side) {
                if (mesh.cell_edges(edge.b)[side] == e) ocean_flow_[edge.b][side] = to_b;
                if (mesh.cell_edges(edge.a)[side] == e) ocean_flow_[edge.a][side] = -to_b;
            }
        }
        // The surface current: the layer's flow k × ∇ψ over its depth.
        std::vector<double> cell_psi(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            for (const std::uint32_t v : mesh.cell_vertices(i)) cell_psi[i] += psi[v] / 3.0;
        }
        const std::vector<Vec3> gradient = mesh.gradient(cell_psi);
        for (std::size_t i = 0; i < n; ++i) {
            if (wet[i]) current_[i] = cross(mesh.centroid(i), gradient[i]) * (1.0 / (radius * kCurrentDepthM));
        }
    }

    if (p.upwelling > 0.0) {
        // Ekman: the wind drives the top of the sea to its right (to its left
        // in the south), τ × up / (ρ f). Where it would take water from the
        // land, water from below comes up instead. Only what the coasts hold
        // back: the pumping of the open sea under the wind's curl brings up
        // the gyres' own water.
        const double least = std::sin(kEkmanFromDeg * kDeg);
        std::vector<double> per_f(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double sine = std::sin(cells_[i].latitude);
            per_f[i] = 1.0 / (kSeaWaterDensity * 2.0 * spin * (sine >= 0.0 ? std::max(sine, least) : std::min(sine, -least)));
        }
        for (int k = 0; k < steps; ++k) {
            const Vec3* tau = &stress[static_cast<std::size_t>(k) * n];
            std::vector<double> missing(n, 0.0);  // water that would come from the land (m³/s)
            for (const SurfaceMesh::Edge& edge : mesh.edges()) {
                if (wet[edge.a] == wet[edge.b]) continue;
                auto ekman = [&](std::uint32_t i) { return cross(tau[i], mesh.centroid(i)) * per_f[i]; };
                const double flow = dot((ekman(edge.a) + ekman(edge.b)) * 0.5, edge.direction) * edge.length * radius;
                if (wet[edge.a]) missing[edge.a] -= flow;
                else missing[edge.b] += flow;
            }
            for (std::size_t i = 0; i < n; ++i) {
                const double sea_m2 = (1.0 - cells_[i].land) * mesh.area(i) * radius * radius;
                if (wet[i] && sea_m2 > 0.0) upwelling_.sample(k, i) = p.upwelling * std::max(0.0, missing[i]) / sea_m2;
            }
        }
    }
}

}  // namespace sphorex::climate
