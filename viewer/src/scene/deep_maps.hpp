// Sphorex Viewer — maps of the climate laid over the planet seen from orbit:
// its temperature, rain and clouds as colours, and its winds and the sea's
// currents as tracers that drift along them.
//
// They are those of the planet's climate model (climate::SurfaceClimate), on
// its mesh: each value of a cell is averaged at the mesh's vertices and read
// linearly in between, at the time of the view (the year goes by with it).
// Each cell is drawn as kSplit² triangles bent onto the sphere, so that its
// edges round over the limb. Pure C++: deep_maps_draw.cpp draws them.
#pragma once

#include <sphorex/climate/surface_climate.hpp>
#include <sphorex/sphorex.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <vector>

namespace sphorex::viewer {

struct DeepCamera;

/// What a map shows.
enum class ClimateLayer : std::uint8_t {
    None,         ///< no map
    Temperature,  ///< the air near the ground (°C)
    Rain,         ///< rain and snow (mm of water a day)
    Clouds,       ///< the share of the sky they hide
    Wind,         ///< the wind near the ground (m/s), and tracers along it
    Currents,     ///< the sea's surface currents (m/s), and tracers along them
};
inline constexpr int kClimateLayerCount = 6;

/// The layer of a name of --map: off, temperature, rain, clouds, wind or
/// currents. None for any other.
[[nodiscard]] std::optional<ClimateLayer> layer_named(std::string_view name);
/// Its name for --map.
[[nodiscard]] const char* layer_name(ClimateLayer layer);
/// What it shows, as the legend says it.
[[nodiscard]] const char* layer_title(ClimateLayer layer);
/// The next one, as M goes through them (after the last, none).
[[nodiscard]] ClimateLayer next_layer(ClimateLayer layer);
/// Whether its tracers drift along a flow.
[[nodiscard]] bool has_flow(ClimateLayer layer);

/// A colour, without its opacity.
struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    friend bool operator==(const Rgb&, const Rgb&) = default;
};

/// The values a layer's colours go between, its unit and how they are
/// spread: as the square root of the value, for those whose small values
/// matter as much as the large (the rain), else evenly.
struct LayerScale {
    double least = 0.0, most = 1.0;
    const char* unit = "";
    bool root = false;
    /// Where a value is on it (0 to 1, clamped).
    [[nodiscard]] double position(double value) const;
    /// The value at a place on it (0 to 1).
    [[nodiscard]] double value_at(double position) const;
};
[[nodiscard]] LayerScale layer_scale(ClimateLayer layer);
/// The colour of a value of a layer.
[[nodiscard]] Rgb layer_colour(ClimateLayer layer, double value);

/// Where a point falls in the window of a camera: x and y from -1 to 1 over
/// it (y up), if it is ahead of the eye.
struct ScreenPoint {
    double x = 0.0, y = 0.0;
};
[[nodiscard]] std::optional<ScreenPoint> project(const DeepCamera& camera, const Vec3& point, double aspect);

/// A tracer: where it is and was (its trail, newest first), how long it has
/// been and will be (s of the view) and how fast it goes (m/s).
struct Tracer {
    static constexpr int kTrail = 20;
    std::array<Vec3, kTrail> trail{};  ///< unit directions
    int length = 0;                    ///< points of the trail so far
    double age = 0.0, life = 1.0;
    double speed = 0.0;
};

class ClimateMaps {
public:
    /// Each cell of the climate's mesh is drawn as kSplit² triangles.
    static constexpr int kSplit = 4;
    /// Points of a cell: (kSplit + 1)(kSplit + 2) / 2.
    static constexpr int kCellPoints = (kSplit + 1) * (kSplit + 2) / 2;
    /// The fields are taken again once the time moved by this much (days).
    static constexpr double kRefreshDays = 1.0 / 24.0;
    /// The tracers move in steps of this much of the view (s).
    static constexpr double kStepS = 1.0 / 30.0;
    /// How many tracers drift along the winds and the currents.
    static constexpr int kWindTracers = 4000;
    static constexpr int kCurrentTracers = 3000;
    /// How much faster than the planet's own the tracers go: two days of
    /// wind and three years of current a second of the view, so that a trail
    /// is some hundreds of kilometres long. The currents are the mean flow
    /// of the wind-driven layer over a cell of the climate, of hundreds of
    /// kilometres: some centimetres a second.
    static constexpr double kWindTimeScale = 2.0 * 86400.0;
    static constexpr double kCurrentTimeScale = 3.0 * 365.25 * 86400.0;

    /// On a planet's climate (which must hold its models), with tracers drawn
    /// from `seed`.
    ClimateMaps(climate::SurfaceClimate climate, std::uint64_t seed);

    [[nodiscard]] ClimateLayer layer() const noexcept { return layer_; }
    /// Shows another layer: its fields are taken at the next update(), and
    /// its tracers spread and drifted until their trails are whole.
    void set_layer(ClimateLayer layer);

    /// The fields at a time (days), if the layer or the time changed enough.
    void update(double t_days);
    /// Drifts the tracers for this long of the view (s), in steps of kStepS.
    void advance(double seconds);

    /// The points of every cell, kCellPoints each: unit directions.
    [[nodiscard]] std::span<const Vec3> points() const noexcept { return points_; }
    /// The triangles within a cell, as indices of its points.
    [[nodiscard]] static std::span<const std::array<std::uint8_t, 3>> cell_triangles();
    /// The colour of each point and how opaque it is drawn (0 to 1): the
    /// currents only over the sea.
    [[nodiscard]] std::span<const Rgb> colours() const noexcept { return colours_; }
    [[nodiscard]] std::span<const float> opacity() const noexcept { return opacity_; }
    [[nodiscard]] std::size_t cell_count() const noexcept { return cells_; }
    [[nodiscard]] std::span<const Tracer> tracers() const noexcept { return tracers_; }
    /// The planet's radius (m) the climate is solved for.
    [[nodiscard]] double radius_m() const noexcept { return radius_m_; }

    /// The value of the layer shown, and its flow (m/s, tangent), at a unit
    /// direction (after an update()).
    [[nodiscard]] double value_at(const Vec3& dir) const;
    [[nodiscard]] Vec3 flow_at(const Vec3& dir) const;
    /// The share of land there (0 to 1).
    [[nodiscard]] double land_at(const Vec3& dir) const;

private:
    /// Weights of the vertices of a cell at its points.
    struct PointWeights {
        std::array<std::uint32_t, 3> vertex{};
        std::array<double, 3> weight{};
    };
    template <class T>
    [[nodiscard]] T at_vertices(const std::vector<T>& per_vertex, const Vec3& dir) const;
    void take_fields(double t_days);
    void colour_points();
    void spawn(Tracer& tracer, bool anywhere_in_life);
    void step_tracers();

    climate::SurfaceClimate climate_;
    std::size_t cells_ = 0;
    double radius_m_ = 1.0;
    std::vector<Vec3> points_;
    std::vector<PointWeights> weights_;
    std::vector<double> land_;   ///< per vertex
    std::vector<double> value_;  ///< per vertex
    std::vector<Vec3> flow_;     ///< per vertex, tangent (m/s)
    std::vector<Rgb> colours_;
    std::vector<float> opacity_;
    std::vector<Tracer> tracers_;
    std::mt19937_64 random_;
    ClimateLayer layer_ = ClimateLayer::None;
    ClimateLayer taken_layer_ = ClimateLayer::None;
    double taken_at_ = 0.0;
    double unstepped_ = 0.0;  ///< of advance(), less than a step
    bool warm_ = false;       ///< the tracers drifted for whole trails
};

}  // namespace sphorex::viewer
