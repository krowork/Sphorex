// Sphorex surface — the water of a graph of places run down to the sea (not
// part of the public headers): what surface::Rivers does on the planet's
// columns, and procgen::deep_waters() on a finer tiling of the same ground.
//
// Every node is a place with a surface, some water of its own and some
// neighbours:
//  * Drainage. A priority flood from the sea (Barnes et al., 2014) fills
//    every depression to its spill point; each node drains to the one it was
//    reached from, or, with `steepest`, to its neighbour of the steepest
//    descent over the filled levels where there is one (the flood's on the
//    flats it made). The order of the flood has every node after the one it
//    drains to.
//  * Depressions. Nodes the fill raised are a depression's, and drain
//    together through its exit. One raised by lake_min_depth_km or more is a
//    lake, which takes the water of open water (`lake_m3s`) instead of the
//    land's (`runoff_m3s`), if one of its nodes is `lake_allowed`.
//  * Discharge. The water of every node upstream. A depression that loses
//    more than it gets does not spill: a closed basin, whose lake covers as
//    much of it, lowest first, as its inflow keeps wet.
//  * Rivers. Nodes whose discharge reaches min_discharge, from a basin whose
//    mean width (its nodes over its longest course) reaches min_basin_width,
//    and the nodes downstream of them that still carry min_discharge.
#pragma once

#include "sphorex/surface/rivers.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sphorex::surface::detail {

inline constexpr std::uint32_t kNoNode = Rivers::kNone;

struct DrainageGraph {
    std::size_t degree = 0;                ///< neighbours of a node, at most
    std::vector<std::uint32_t> neighbors;  ///< degree per node, kNoNode for none
    /// Per node, or empty: where it is (a unit direction), for the steepest
    /// descent.
    std::vector<std::array<float, 3>> positions;
    std::vector<char> sea;           ///< the sea, where all water ends
    std::vector<double> surface_km;  ///< what the water flows on
    std::vector<double> runoff_m3s;  ///< the water a node gives as land
    std::vector<double> lake_m3s;    ///< and as open water (< 0 = it loses)
    /// Per node, or empty for all: a depression is a lake only if one of
    /// its nodes may be one. The others are flats the water crosses.
    std::vector<char> lake_allowed;

    [[nodiscard]] std::size_t size() const noexcept { return sea.size(); }
};

struct DrainageParams {
    double lake_min_depth_km = 0.05;
    double min_discharge = 0.0;
    double min_basin_width = 0.0;
    bool steepest = false;
};

struct Drainage {
    std::vector<std::uint32_t> receiver;  ///< kNoNode for the sea and the end of a closed basin
    std::vector<double> level_km;         ///< of the fill
    std::vector<double> lake_level_km;    ///< under it in a closed basin
    std::vector<std::uint32_t> order;     ///< downstream first
    std::vector<char> pit;                ///< raised by the fill
    std::vector<char> deep;               ///< and by enough to be a lake
    std::vector<double> local;            ///< supply of the node itself (m³/s)
    std::vector<double> lake_loss;        ///< what it would lose as a lake (m³/s)
    std::vector<double> q;                ///< what leaves it (< 0 = a deficit)
    std::vector<double> basin_width;      ///< nodes upstream over the longest course
    std::vector<char> closed;             ///< exit of a depression that does not spill
    std::vector<char> channel;            ///< on the course of a river
    std::vector<std::uint32_t> exit_of;   ///< of its depression
    std::vector<char> wet;                ///< under the lake of a closed basin
    std::vector<char> endorheic;          ///< its water never reaches the sea
    std::vector<WaterKind> kind;
    std::vector<double> discharge;        ///< annual mean leaving it (≥ 0)

    /// In a depression that does not spill.
    [[nodiscard]] bool in_closed_basin(std::size_t c) const { return pit[c] && closed[exit_of[c]]; }
};

[[nodiscard]] Drainage drain(const DrainageGraph& graph, const DrainageParams& params);

}  // namespace sphorex::surface::detail
