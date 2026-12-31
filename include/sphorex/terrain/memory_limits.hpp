// Sphorex terrain — how much memory what is kept of a DeepTerrain may take,
// by how fine its cells are.
//
// The finer the cells, the more of them in view: a tree of cells half as
// large has eight times as many, and the chunks that hold them are more. What
// does not fit is made again whenever it is wanted, over and over if it is
// all in view, so a forest never came whole in cells of 0.16 m with the room
// that those of 0.9 m need. The limits here grow with that, up to a share of
// the computer's memory. Cells of kRoomyCellM or more have the least, which
// is never taken away.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sphorex::terrain {

/// Cells this thick (m; depth 46 on the Earth), or more, have the least room.
inline constexpr double kRoomyCellM = 0.64;
/// Each limit is at most this share of the computer's memory (but the least).
inline constexpr std::uint64_t kShareOfMemory = 8;

/// The memory of the computer (bytes), 0 if it cannot be known.
[[nodiscard]] std::uint64_t physical_memory_bytes() noexcept;
/// Of it, what other programs leave free now (bytes), 0 if it cannot be known.
[[nodiscard]] std::uint64_t free_memory_bytes() noexcept;
/// The memory the limits are shares of: that of the computer or, with less
/// than half of it free, twice what is free, so that what is kept fits beside
/// the other programs. 0: unknown.
[[nodiscard]] std::uint64_t memory_to_share_bytes() noexcept;

/// Bytes of chunks to keep (ChunkStoreConfig::capacity_bytes) for a planet
/// whose finest cells are `cell_m` thick: 512 MiB, twice as many in cells
/// half as large as kRoomyCellM. `memory`: that to have a share of (0: unknown,
/// the least).
[[nodiscard]] std::size_t chunk_capacity_bytes(double cell_m, std::uint64_t memory = memory_to_share_bytes()) noexcept;

/// Cells to keep of the pieces that stand on it (trees, stones), of
/// `bytes_each`: 8 million, four times as many in cells half as large as
/// kRoomyCellM. `memory` as above.
[[nodiscard]] std::size_t piece_capacity_cells(double cell_m, std::size_t bytes_each,
                                               std::uint64_t memory = memory_to_share_bytes()) noexcept;

}  // namespace sphorex::terrain
