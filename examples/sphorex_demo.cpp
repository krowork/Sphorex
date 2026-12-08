// Demo: prints statistics of a Sphorex grid and, optionally, exports the mesh
// of its cells to OBJ for inspection in Blender/MeshLab.
//
// Usage: sphorex_demo [depth] [shells] [output.obj]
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
              << "  depth           : " << grid.depth() << '\n'
              << "  cells per shell : " << grid.surface_cell_count() << '\n'
              << "  shells          : " << config.num_shells << '\n'
              << "  total cells     : " << grid.cell_count() << '\n';
    for (std::uint32_t s = 0; s < config.num_shells; ++s) {
        const auto [ri, ro] = grid.layers().shell_interval(s);
        std::cout << "  shell " << s << ": [" << ri << ", " << ro
                  << "]  volume = " << grid.layers().shell_volume(s) << '\n';
    }

    const Vec3 probe{0.3, -0.5, 0.7};
    if (const auto id = grid.point_to_cell(probe)) {
        const SphorexCell cell = grid.cell(*id);
        const Vec3 c = cell.centroid();
        std::cout << "  point (0.3,-0.5,0.7) -> " << id->to_string() << " (raw 0x" << std::hex
                  << id->raw() << std::dec << ")\n"
                  << "    volume = " << cell.volume() << ", centroid = (" << c.x << ", " << c.y
                  << ", " << c.z << ")\n";
    }

    if (argc > 3) {
        const auto cells = grid.cells();
        MeshOptions options;
        options.tessellation = 3;
        const MeshData mesh = build_cells_mesh(cells, options);
        std::ofstream file(argv[3]);
        if (!file) {
            std::cerr << "Could not open " << argv[3] << '\n';
            return EXIT_FAILURE;
        }
        write_obj(mesh, file);
        std::cout << "  OBJ written to " << argv[3] << " (" << mesh.vertex_count() << " vertices, "
                  << mesh.triangle_count() << " triangles)\n";
    }
    return EXIT_SUCCESS;
}
