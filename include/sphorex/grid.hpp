// Sphorex — partición de la esfera y de la bola en celdas.
//
// Superficie:
//   * 8 octantes por signo de (x, y, z).
//   * Cada octante se divide en 6 triángulos esféricos rectángulos
//     congruentes usando el centro del octante C = normalize(±1, ±1, ±1), los
//     vértices de eje V_i = ±e_i y los puntos medios geodésicos de sus aristas
//     M_ij = midpoint(V_i, V_j). Es la proyección esférica del
//     dodecaedro disdiákis (48 caras, ángulos 90°–60°–45°).
//   * El triángulo base t del octante es el conjunto de direcciones con
//     |d_i| ≥ |d_j| ≥ |d_k|, donde (i, j) = (eje mayor, eje intermedio):
//
//        t : 0      1      2      3      4      5
//      (i,j): (x,y)  (y,x)  (y,z)  (z,y)  (z,x)  (x,z)
//
//     y tiene vértices a = M_ij (ángulo recto), b/c = {C, V_i} (orden elegido
//     para que la orientación sea antihoraria). b–c es la hipotenusa.
//   * Cada nivel de profundidad biseca todos los triángulos: 48·2^n celdas.
//
// Volumen:
//   * M capas concéntricas entre r_min y r_max (RadialLayers).
//   * SphorexCell = triángulo esférico × intervalo radial [r_inner, r_outer].
#pragma once

#include "sphorex/cell_id.hpp"
#include "sphorex/math_geo.hpp"
#include "sphorex/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace sphorex {

// ---------------------------------------------------------------------------
// Superficie
// ---------------------------------------------------------------------------

/// Octante (0..7) de una dirección: bit0 = x<0, bit1 = y<0, bit2 = z<0.
/// Las coordenadas nulas (+0 o −0) cuentan como positivas.
[[nodiscard]] int octant_of(const Vec3& dir);

/// Triángulo base (0..5) dentro del octante para una dirección, según la
/// ordenación de |x|, |y|, |z| (los empates se resuelven de forma determinista).
[[nodiscard]] int base_triangle_of(const Vec3& dir);

/// Triángulo esférico base `tri` (0..5) del octante `octant` (0..7).
[[nodiscard]] SphericalTri base_triangle(int octant, int tri);
/// Triángulo base por índice global 0..47 (= octant * 6 + tri).
[[nodiscard]] SphericalTri base_triangle(int base_index);
/// Los 48 triángulos base, indexados por base_index.
[[nodiscard]] std::array<SphericalTri, 48> base_triangles();

/// Triángulo esférico (unitario) de una celda: parte del triángulo base y
/// sigue la ruta de bisección. Ignora la capa radial.
[[nodiscard]] SphericalTri surface_triangle(CellId id);

/// Celda superficial: ID (capa 0) + triángulo unitario.
struct SurfaceCell {
    CellId id;
    SphericalTri tri;
};

/// Todas las celdas superficiales de profundidad `depth` (48·2^depth),
/// ordenadas por CellId.
[[nodiscard]] std::vector<SurfaceCell> surface_cells(int depth);

/// Localiza la celda superficial (capa 0) que contiene la dirección `dir` a
/// profundidad `depth`. La dirección no necesita ser unitaria pero no puede ser
/// nula (el vector nulo se trata como +X). Las fronteras se asignan de forma
/// determinista a una única celda.
[[nodiscard]] CellId locate_surface(const Vec3& dir, int depth);

// ---------------------------------------------------------------------------
// Capas radiales
// ---------------------------------------------------------------------------

/// Partición radial en M capas: la capa s cubre [boundary(s), boundary(s+1)).
/// La última capa incluye r_max.
class RadialLayers {
public:
    /// Lanza std::invalid_argument si r_min < 0, r_max <= r_min o
    /// num_shells ∉ [1, CellId::kMaxShells].
    RadialLayers(double r_min, double r_max, std::uint32_t num_shells, RadialMode mode);

    [[nodiscard]] double r_min() const noexcept { return r_min_; }
    [[nodiscard]] double r_max() const noexcept { return r_max_; }
    [[nodiscard]] std::uint32_t num_shells() const noexcept { return num_shells_; }
    [[nodiscard]] RadialMode mode() const noexcept { return mode_; }

    /// Radio de la frontera k (0..M). boundary(0) = r_min, boundary(M) = r_max.
    [[nodiscard]] double boundary(std::uint32_t k) const;
    /// Intervalo [r_inner, r_outer] de la capa `shell`.
    [[nodiscard]] std::pair<double, double> shell_interval(std::uint32_t shell) const;
    /// Capa que contiene el radio `r`, o nullopt si está fuera de [r_min, r_max]
    /// (con una tolerancia relativa de 1e-12 para absorber redondeos).
    [[nodiscard]] std::optional<std::uint32_t> shell_of(double r) const;
    /// Volumen de una capa esférica completa: 4/3 π (r_o³ − r_i³).
    [[nodiscard]] double shell_volume(std::uint32_t shell) const;

private:
    double r_min_;
    double r_max_;
    std::uint32_t num_shells_;
    RadialMode mode_;
};

// ---------------------------------------------------------------------------
// Celda volumétrica
// ---------------------------------------------------------------------------

/// Prisma esférico: cono del triángulo `tri` recortado entre dos radios.
struct SphorexCell {
    CellId id;
    SphericalTri tri;  ///< triángulo unitario
    double r_inner = 0.0;
    double r_outer = 1.0;

    /// Ángulo sólido (estereorradianes) del triángulo.
    [[nodiscard]] double solid_angle() const { return tri.area(); }
    /// Área de la tapa exterior / interior.
    [[nodiscard]] double outer_area() const { return tri.area(r_outer); }
    [[nodiscard]] double inner_area() const { return tri.area(r_inner); }
    /// Volumen exacto: Ω (r_o³ − r_i³) / 3.
    [[nodiscard]] double volume() const;
    /// Centroide volumétrico exacto:
    ///   c = [3 (r_o⁴ − r_i⁴)] / [4 (r_o³ − r_i³)] · (∫ n dΩ) / Ω.
    /// Nota: para celdas muy anchas y finas puede quedar ligeramente por
    /// debajo de r_inner (la celda no es convexa); usar representative_point()
    /// si se necesita un punto garantizado dentro.
    [[nodiscard]] Vec3 centroid() const;
    /// Punto garantizado dentro de la celda: dirección del centroide de área a
    /// radio medio en volumen cbrt((r_i³ + r_o³) / 2).
    [[nodiscard]] Vec3 representative_point() const;
    /// ¿Contiene el punto `p`? (frontera incluida con tolerancia `eps`).
    [[nodiscard]] bool contains(const Vec3& p, double eps = 1e-12) const;
    /// Las 6 esquinas: {a, b, c} a r_inner seguidas de {a, b, c} a r_outer.
    [[nodiscard]] std::array<Vec3, 6> corners() const;
};

// ---------------------------------------------------------------------------
// Rejilla completa
// ---------------------------------------------------------------------------

struct GridConfig {
    double radius = 1.0;           ///< R = r_max
    double r_min = 0.0;            ///< radio interior
    std::uint32_t num_shells = 1;  ///< M
    RadialMode radial_mode = RadialMode::ConstantVolume;
    int depth = 0;                 ///< n: 48·2^n celdas por capa
};

/// Rejilla Sphorex de profundidad y capas fijas.
class SphorexGrid {
public:
    /// Lanza std::invalid_argument si la configuración no es válida.
    explicit SphorexGrid(const GridConfig& config = {});

    [[nodiscard]] const GridConfig& config() const noexcept { return config_; }
    [[nodiscard]] const RadialLayers& layers() const noexcept { return layers_; }
    [[nodiscard]] int depth() const noexcept { return config_.depth; }
    [[nodiscard]] double radius() const noexcept { return config_.radius; }

    /// 48·2^depth.
    [[nodiscard]] std::size_t surface_cell_count() const noexcept;
    /// 48·2^depth·M.
    [[nodiscard]] std::size_t cell_count() const noexcept;

    /// Construye la celda volumétrica de un ID. Lanza std::out_of_range si el
    /// ID no es válido o su capa no existe en esta rejilla.
    [[nodiscard]] SphorexCell cell(CellId id) const;

    /// Todas las celdas volumétricas, ordenadas por CellId.
    [[nodiscard]] std::vector<SphorexCell> cells() const;
    /// Todas las celdas superficiales de la profundidad de la rejilla.
    [[nodiscard]] std::vector<SurfaceCell> surface() const { return surface_cells(config_.depth); }

    /// Celda que contiene el punto 3D, o nullopt si |p| ∉ [r_min, R].
    [[nodiscard]] std::optional<CellId> point_to_cell(const Vec3& point) const;

private:
    GridConfig config_;
    RadialLayers layers_;
};

/// Consulta directa sin construir una rejilla: localiza el punto a
/// profundidad `max_depth` con `num_shells` capas en [r_min, r_max].
[[nodiscard]] std::optional<CellId> point_to_cell(const Vec3& point, int max_depth,
                                                  std::uint32_t num_shells, RadialMode mode,
                                                  double r_min = 0.0, double r_max = 1.0);

}  // namespace sphorex
