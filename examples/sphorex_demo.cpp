// Demo: imprime estadísticas de una rejilla Sphorex y, opcionalmente, exporta
// la malla de sus celdas a OBJ para inspeccionarla en Blender/MeshLab.
//
// Uso: sphorex_demo [depth] [shells] [salida.obj]
#include <sphorex/sphorex.hpp>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    using namespace sphorex;

    GridConfig config;
    config.depth = argc > 1 ? std::atoi(argv[1]) : 2;
    config.num_shells = argc > 2 ? static_cast<std::uint32_t>(std::atoi(argv[2])) : 3;
    config.r_min = 0.25;
    config.radial_mode = RadialMode::ConstantVolume;

    const SphorexGrid grid(config);
    std::cout << "Sphorex " << kVersionMajor << '.' << kVersionMinor << '.' << kVersionPatch << '\n'
              << "  depth            : " << grid.depth() << '\n'
              << "  celdas por capa  : " << grid.surface_cell_count() << '\n'
              << "  capas            : " << config.num_shells << '\n'
              << "  celdas totales   : " << grid.cell_count() << '\n';
    for (std::uint32_t s = 0; s < config.num_shells; ++s) {
        const auto [ri, ro] = grid.layers().shell_interval(s);
        std::cout << "  capa " << s << ": [" << ri << ", " << ro
                  << "]  volumen = " << grid.layers().shell_volume(s) << '\n';
    }

    const Vec3 probe{0.3, -0.5, 0.7};
    if (const auto id = grid.point_to_cell(probe)) {
        const SphorexCell cell = grid.cell(*id);
        const Vec3 c = cell.centroid();
        std::cout << "  punto (0.3,-0.5,0.7) -> " << id->to_string() << " (raw 0x" << std::hex
                  << id->raw() << std::dec << ")\n"
                  << "    volumen = " << cell.volume() << ", centroide = (" << c.x << ", " << c.y
                  << ", " << c.z << ")\n";
    }

    if (argc > 3) {
        const auto cells = grid.cells();
        MeshOptions options;
        options.tessellation = 3;
        const MeshData mesh = build_cells_mesh(cells, options);
        std::ofstream file(argv[3]);
        if (!file) {
            std::cerr << "No se pudo abrir " << argv[3] << '\n';
            return EXIT_FAILURE;
        }
        write_obj(mesh, file);
        std::cout << "  OBJ escrito en " << argv[3] << " (" << mesh.vertex_count() << " vértices, "
                  << mesh.triangle_count() << " triángulos)\n";
    }
    return EXIT_SUCCESS;
}
