// Sphorex — geometría esférica: slerp, triángulos esféricos y bisección.
//
// Todas las operaciones trabajan con direcciones unitarias (esfera de radio 1);
// el radio físico se aplica después (ver SphorexCell / mesh_builder). No se usan
// coordenadas polares en ningún punto, de modo que no hay singularidades en
// los polos.
#pragma once

#include "sphorex/types.hpp"

#include <array>
#include <utility>
#include <vector>

namespace sphorex {

/// Ángulo (radianes, [0, π]) entre dos vectores. Usa atan2(|a×b|, a·b), que es
/// numéricamente estable también para ángulos muy pequeños o cercanos a π.
[[nodiscard]] double angle_between(const Vec3& a, const Vec3& b);

/// Interpolación esférica entre dos direcciones unitarias. t = 0 → a, t = 1 → b,
/// y el ángulo recorrido es lineal en t (velocidad angular constante).
/// Para direcciones casi paralelas cae a interpolación lineal normalizada.
/// No está definida para direcciones antipodales (en Sphorex ninguna arista
/// supera 90°, así que nunca ocurre).
[[nodiscard]] Vec3 slerp(const Vec3& a, const Vec3& b, double t);

/// Punto medio geodésico (del arco de círculo máximo menor) entre dos
/// direcciones unitarias: slerp(a, b, 0.5) re-normalizado.
[[nodiscard]] Vec3 geodesic_midpoint(const Vec3& a, const Vec3& b);

/// Área (estereorradianes) del triángulo esférico unitario de vértices a, b, c,
/// mediante la fórmula de Van Oosterom–Strackee:
///   tan(E/2) = |a·(b×c)| / (1 + a·b + b·c + c·a).
/// Es exacta (no aproximada) y estable para triángulos pequeños.
[[nodiscard]] double spherical_triangle_area(const Vec3& a, const Vec3& b, const Vec3& c);

/// Triángulo esférico con vértices unitarios.
///
/// Convenciones (invariantes que mantiene todo Sphorex):
///  * Orientación: (a, b, c) en sentido antihorario visto desde fuera de la
///    esfera, es decir triple(a, b, c) > 0.
///  * Arista de refinamiento: la arista b–c (opuesta a `a`). `bisect()` siempre
///    parte por el punto medio geodésico de b–c. En los 48 triángulos base,
///    `a` es el vértice del ángulo recto y b–c es la hipotenusa (arista más
///    larga), de modo que el primer corte es exactamente por la arista más larga.
struct SphericalTri {
    Vec3 a;
    Vec3 b;
    Vec3 c;

    /// det[a b c]; > 0 para triángulos correctamente orientados.
    [[nodiscard]] double orientation() const { return triple(a, b, c); }

    /// Área en estereorradianes (esfera unitaria).
    [[nodiscard]] double area() const { return spherical_triangle_area(a, b, c); }
    /// Área sobre una esfera de radio `radius`.
    [[nodiscard]] double area(double radius) const { return area() * radius * radius; }

    /// Longitudes de arco (radianes) de las aristas opuestas a a, b y c:
    /// {|bc|, |ca|, |ab|}.
    [[nodiscard]] std::array<double, 3> edge_lengths() const;

    /// Ángulos interiores (radianes) en los vértices a, b y c.
    [[nodiscard]] std::array<double, 3> angles() const;

    /// Representante barato: normalize(a + b + c).
    [[nodiscard]] Vec3 vertex_centroid() const;

    /// Primer momento de la superficie: ∫_T n dΩ (vector).
    /// Por el teorema de Stokes, ∫_T n dΩ = ½ Σ_aristas θ_e · n̂_e, con θ_e la
    /// longitud del arco y n̂_e la normal unitaria del plano del círculo máximo
    /// (u×v normalizado, recorriendo la frontera en sentido antihorario).
    /// Es aditivo: el momento del padre es la suma del de sus dos hijos.
    [[nodiscard]] Vec3 area_moment() const;

    /// Centroide de área proyectado a la esfera: normalize(area_moment()).
    [[nodiscard]] Vec3 centroid() const;

    /// ¿Contiene la dirección `dir` (no hace falta que sea unitaria)?
    /// Se considera dentro si está en el lado interior de los tres planos de
    /// las aristas con tolerancia `eps` (eps > 0 incluye la frontera,
    /// eps < 0 exige interior estricto) y en el mismo hemisferio que el triángulo.
    [[nodiscard]] bool contains(const Vec3& dir, double eps = 1e-12) const;

    /// Bisección por el punto medio geodésico m de la arista b–c.
    /// Hijos (ambos conservan la orientación antihoraria):
    ///   child0 = (m, a, b)   — contiene a b; su arista de refinamiento es a–b
    ///   child1 = (m, c, a)   — contiene a c; su arista de refinamiento es c–a
    /// Es el esquema "newest vertex bisection": el vértice nuevo pasa a ser el
    /// ápice y se corta la arista opuesta. El plano que separa los hijos es el
    /// círculo máximo que pasa por m y a.
    [[nodiscard]] std::pair<SphericalTri, SphericalTri> bisect() const;

    /// Índice (0 o 1) del hijo de `bisect()` que contiene `dir`. Las fronteras
    /// se asignan al hijo 0, por lo que el resultado es una partición exacta.
    /// Es coherente bit a bit con `bisect()` (usa el mismo punto medio).
    [[nodiscard]] int child_containing(const Vec3& dir) const;
};

/// Subdivide recursivamente `depth` niveles: devuelve 2^depth triángulos.
/// El índice de cada triángulo en el vector es exactamente su ruta de
/// bisección (bit más significativo = primera bisección), lo que coincide con
/// el campo `path` de CellId.
[[nodiscard]] std::vector<SphericalTri> subdivide(const SphericalTri& tri, int depth);

}  // namespace sphorex
