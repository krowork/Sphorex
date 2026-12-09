#include "sphorex/procgen/planet_cells.hpp"

#include <algorithm>
#include <stdexcept>

namespace sphorex::procgen {

namespace {

constexpr std::array<CellKindInfo, kCellKindCount> kInfo{{
    {"air", Phase::Gas, false, false},
    {"rock", Phase::Solid, true, false},
    {"sea water", Phase::Liquid, true, false},
    {"river", Phase::Liquid, true, false},
    {"lake", Phase::Liquid, true, false},
    {"dry lake bed", Phase::Solid, true, false},
    {"cloud", Phase::Gas, false, true},
}};

}  // namespace

const CellKindInfo& info(CellKind kind) { return kInfo[static_cast<std::size_t>(kind)]; }

const char* to_string(CellKind kind) { return info(kind).name; }

PlanetCells::PlanetCells(std::shared_ptr<const VoxelPlanet> planet, std::shared_ptr<const Rivers> rivers,
                         std::shared_ptr<const CloudField> clouds)
    : planet_(std::move(planet)), rivers_(std::move(rivers)), clouds_(std::move(clouds)) {
    if (!planet_) throw std::invalid_argument("planet cells: a planet is required");
    if (rivers_ && &rivers_->planet() != planet_.get()) {
        throw std::invalid_argument("planet cells: the rivers are of another planet");
    }
    const auto& cols = planet_->columns();
    columns_ = cols.size();
    shells_ = planet_->grid().layers().num_shells();
    kinds_.assign(columns_ * shells_, CellKind::Air);

    // The planet's rock, sea and air.
    for (std::size_t c = 0; c < columns_; ++c) {
        for (std::uint32_t s = 0; s < shells_; ++s) {
            const Material m = cols[c].material(s);
            at(c, s) = m == Material::Rock ? CellKind::Rock : m == Material::Water ? CellKind::Sea : CellKind::Air;
        }
    }
    // Its rivers and lakes take over their columns' top cells.
    if (rivers_) {
        for (std::size_t c = 0; c < columns_; ++c) {
            const std::uint32_t top = cols[c].rock_shells - 1;  // a column has at least one rock shell
            switch (rivers_->kind(c)) {
                case WaterKind::River: at(c, top) = CellKind::River; break;
                case WaterKind::DryLake: at(c, top) = CellKind::DryLake; break;
                case WaterKind::Lake:
                    for (std::uint32_t s = top; s <= top + rivers_->lake_shells(c) && s < shells_; ++s) {
                        at(c, s) = CellKind::Lake;
                    }
                    break;
                default: break;
            }
        }
    }
    for (const CellKind k : kinds_) ++counts_[static_cast<std::size_t>(k)];

    // Room for the clouds.
    cloud_shells_.assign(columns_, {0u, 0u});
    samples_.assign(columns_, CloudField::Sample{});
    if (clouds_) {
        probes_.reserve(columns_);
        for (const Column& col : cols) probes_.push_back(clouds_->probe(col.surface.tri.vertex_centroid().normalized()));
    }
}

CellKind PlanetCells::kind(CellId id) const {
    const auto column = planet_->column_index(id);
    if (!column || id.shell() >= shells_) throw std::out_of_range("PlanetCells::kind: cell outside the grid");
    return kind(*column, id.shell());
}

void PlanetCells::set(std::size_t column, std::uint32_t shell, CellKind k) {
    CellKind& cell = at(column, shell);
    --counts_[static_cast<std::size_t>(cell)];
    cell = k;
    ++counts_[static_cast<std::size_t>(k)];
}

void PlanetCells::clear_clouds() {
    for (std::size_t c = 0; c < columns_; ++c) {
        auto& [first, end] = cloud_shells_[c];
        for (std::uint32_t s = first; s < end; ++s) set(c, s, CellKind::Air);
        first = end = 0;
        samples_[c] = CloudField::Sample{};
    }
}

void PlanetCells::set_clouds(std::span<const CloudField::Sample> samples) {
    if (!clouds_ || samples.size() != columns_) {
        throw std::invalid_argument("PlanetCells::set_clouds: one sample per column of a planet with clouds");
    }
    clear_clouds();
    const VoxelPlanet& planet = *planet_;
    const RadialLayers& layers = planet.grid().layers();
    // The first cell whose floor lies at or above an elevation.
    auto shell_above = [&](double km) {
        const double r = planet.radius_of(km);
        std::uint32_t s = 0;
        while (s < shells_ && layers.boundary(s) < r - 1e-12) ++s;
        return s;
    };
    const double ceiling_km = planet.sea_level_km() + clouds_->params().tropopause_km;
    const std::uint32_t ceiling = shell_above(ceiling_km);
    for (std::size_t c = 0; c < columns_; ++c) {
        samples_[c] = samples[c];
        if (samples[c].cover < kMinCloudCover) continue;
        // From the condensation level over the column's ground or water
        // (its first air cell), as deep as its water, under the tropopause.
        std::uint32_t ground = 0;
        while (ground < shells_ && kind(c, ground) != CellKind::Air) ++ground;
        if (ground >= ceiling) continue;
        const double surface_km = planet.elevation_of(layers.boundary(ground));
        const double base_km = surface_km + clouds_->cloud_base_km(samples[c]);
        const double top_km = std::min(base_km + clouds_->cloud_depth_km(samples[c]), ceiling_km);
        if (top_km <= base_km) continue;
        const std::uint32_t first = std::max(ground, shell_above(base_km));
        const std::uint32_t end = std::min(std::max(first + 1, shell_above(top_km)), ceiling);
        if (first >= end) continue;
        for (std::uint32_t s = first; s < end; ++s) set(c, s, CellKind::Cloud);
        cloud_shells_[c] = {first, end};
    }
}

void PlanetCells::set_clouds(double t_days, double weather_days) {
    if (!clouds_) throw std::invalid_argument("PlanetCells::set_clouds: no clouds");
    const CloudField::Frame frame = clouds_->frame(t_days, weather_days);
    std::vector<CloudField::Sample> samples(columns_);
    for (std::size_t c = 0; c < columns_; ++c) samples[c] = clouds_->sample(probes_[c], frame);
    set_clouds(samples);
}

}  // namespace sphorex::procgen
