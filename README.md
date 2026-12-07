# Sphorex

Sphorex es un motor de voxels esféricos construido a partir de triángulos esféricos derivados del octaedro y de capas radiales concéntricas.

Es C++20 puro: solo usa la librería estándar. No depende de Unreal Engine, de motores gráficos, de ventanas ni de frameworks externos.

## Geometría

| Nivel | Celdas | Descripción |
|---|---|---|
| Octantes | 8 | Signo de (x, y, z). bit0 = x<0, bit1 = y<0, bit2 = z<0 |
| Triángulos base | 48 | 6 triángulos rectángulos congruentes por octante (90°–60°–45°) |
| Profundidad `n` | 48·2ⁿ | Bisección recursiva de cada triángulo |
| Capas | 48·2ⁿ·M | `M` capas radiales entre `r_min` y `R` |

**Triángulos base.** Cada octante se divide usando tres tipos de punto: su centro `C = normalize(±1,±1,±1)`, los vértices de eje `V_i` y los puntos medios geodésicos `M_ij` de sus aristas. Los puntos medios se calculan con `slerp`. El resultado es la proyección esférica del dodecaedro disdiákis.

El triángulo `t` cubre las direcciones con `|d_i| ≥ |d_j| ≥ |d_k|`. Por eso localizar el triángulo base solo requiere comparar coordenadas, sin trigonometría ni coordenadas polares. Así se evitan las singularidades en los polos.

| t | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| (mayor, intermedio) | (x,y) | (y,x) | (y,z) | (z,y) | (z,x) | (x,z) |

**Bisección.** Un triángulo `(a, b, c)` siempre se parte por el punto medio geodésico `m` de la arista `b–c`. Los hijos son `(m, a, b)` y `(m, c, a)`. Es el esquema *newest vertex bisection*: el vértice nuevo pasa a ser el ápice.

En los triángulos base, `a` es el ángulo recto y `b–c` es la hipotenusa. Por tanto, el primer corte se hace exactamente por la arista más larga. Todos los triángulos mantienen la orientación antihoraria vista desde fuera.

**Capas radiales.** Hay dos modos:

- `RadialMode::ConstantVolume`: `r_k = cbrt(r_min³ + k/M·(r_max³ − r_min³))`.
- `RadialMode::Linear`: `r_k = r_min + k/M·(r_max − r_min)`.

La capa `s` es el intervalo `[r_s, r_{s+1})`; la última capa incluye `r_max`.

**Medidas exactas:**

- **Área esférica:** fórmula de Van Oosterom–Strackee.
- **Volumen de la celda:** `Ω·(r_o³ − r_i³)/3`.
- **Centroide volumétrico:** se calcula a partir del primer momento `∫ n dΩ = ½ Σ θ_e n̂_e`, una fórmula cerrada que se obtiene por Stokes.

## `CellId` (uint64)

```
 63..61   60..58   57..52   51..40   39..0
 octante  base     depth    shell    path
 3 bits   3 bits   6 bits   12 bits  40 bits
```

- `path` guarda la ruta de bisección en sus `depth` bits bajos. El bit más significativo corresponde a la primera bisección. Por eso `parent = path >> 1` y `child(k) = path << 1 | k`.
- Límites: profundidad ≤ 40 y 4096 capas.
- Ordenar por `raw()` agrupa las celdas por octante → base → profundidad → capa → ruta.
- `~0` es el ID inválido.
- `to_string()` da una forma legible, por ejemplo `O3.T5.D4:0110.S2`.

## Estructura

```
include/sphorex/
  types.hpp         Vec3, Vec2, RadialMode
  math_geo.hpp      slerp, área esférica, SphericalTri (bisect, contains, centroides)
  cell_id.hpp       CellId compacto
  grid.hpp          triángulos base, locate_surface, RadialLayers, SphorexCell, SphorexGrid, point_to_cell
  mesh_builder.hpp  MeshData neutra (positions/normals/uvs/indices), mallas de superficie y de prismas, OBJ
  sphorex.hpp       cabecera paraguas
src/sphorex/        implementaciones
tests/              tests unitarios (micro-framework propio, sin dependencias)
examples/           sphorex_demo: estadísticas + exportación OBJ
```

## Uso rápido

```cpp
#include <sphorex/sphorex.hpp>
using namespace sphorex;

SphorexGrid grid({.radius = 1.0, .r_min = 0.2, .num_shells = 8,
                  .radial_mode = RadialMode::ConstantVolume, .depth = 4});

if (auto id = grid.point_to_cell({0.3, -0.5, 0.7})) {
    SphorexCell cell = grid.cell(*id);
    double v = cell.volume();
    Vec3 c = cell.centroid();
    MeshData mesh = build_cell_mesh(cell, {.tessellation = 8});
}

// Consulta sin construir una rejilla:
auto id = point_to_cell({0.3, -0.5, 0.7}, /*max_depth=*/4, /*num_shells=*/8,
                        RadialMode::Linear);
```

## Compilar

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/examples/sphorex_demo 2 3 demo.obj
```

Opciones de CMake:

- `BUILD_TESTING` (ON por defecto).
- `SPHOREX_BUILD_EXAMPLES`.
- `SPHOREX_WARNINGS_AS_ERRORS`.

Sin CMake:

```bash
g++ -std=c++20 -O2 -Iinclude src/sphorex/*.cpp tests/*.cpp -o sphorex_tests && ./sphorex_tests
```
