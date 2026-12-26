#include "sphorex/terrain/memory_limits.hpp"

#include <algorithm>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace sphorex::terrain {

namespace {

constexpr std::size_t kLeastChunkBytes = std::size_t{512} << 20;
constexpr std::size_t kLeastPieceCells = 4'000'000;

/// How many times smaller than kRoomyCellM the cells are, at least 1.
double finer(double cell_m) noexcept { return cell_m > 0.0 ? std::max(1.0, kRoomyCellM / cell_m) : 1.0; }

/// `least` times `times`, at most `most` but never under `least`.
std::size_t grown(std::size_t least, double times, std::uint64_t most) noexcept {
    const double wanted = std::min(static_cast<double>(least) * times, static_cast<double>(most));
    return std::max(least, static_cast<std::size_t>(wanted));
}

}  // namespace

std::uint64_t physical_memory_bytes() noexcept {
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page = sysconf(_SC_PAGESIZE);
    return pages > 0 && page > 0 ? static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(page) : 0;
#endif
}

std::size_t chunk_capacity_bytes(double cell_m, std::uint64_t memory) noexcept {
    return grown(kLeastChunkBytes, finer(cell_m), memory / kShareOfMemory);
}

std::size_t piece_capacity_cells(double cell_m, std::size_t bytes_each, std::uint64_t memory) noexcept {
    const double times = finer(cell_m);
    return grown(kLeastPieceCells, times * times, memory / kShareOfMemory / std::max<std::size_t>(bytes_each, 1));
}

}  // namespace sphorex::terrain
