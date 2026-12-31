// What is loose and what bears, told by blocks where the cells are fine: "Fine
// cells" of cell_fall.hpp.
#pragma once

#include "cell_bear.hpp"
#include "cell_loose.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sphorex::terrain::fall {

/// The blocks are the cells of a coarser ball, each of which holds whole cells
/// of the ball's: Loose and Bearing look at them as at any others.
class Rough {
public:
    /// Of cells so thin (m) blocks are made, at least so thick.
    static constexpr double kFineM = 0.25;
    static constexpr double kBlockM = 0.3;
    [[nodiscard]] static bool is_for(const DeepBall& ball) { return ball.shell_thickness() < kFineM; }

    explicit Rough(Cells& cells);
    Rough(const Rough&) = delete;
    Rough& operator=(const Rough&) = delete;

    /// Cells were edited: from what those now open held up.
    void edited(std::span<const DeepCellId> cells);
    /// Cells are not as they were, by what fell or came to lie.
    void written(std::span<const CellEdit> edits);
    /// What was being worked out begins again.
    void begin_again();
    [[nodiscard]] bool done() const noexcept { return loose_.done() && bearing_.done(); }
    /// Goes on for one more block. Returns the cells that are loose together,
    /// once it is known, none of them joined to any that stays: the last that
    /// were, too few to bear them, crumble, and are added to `left`.
    std::optional<std::vector<DeepCellId>> look(std::vector<DeepCellId>& left);
    /// Those rest on something as they are.
    void hold();
    void forget_known();

private:
    [[nodiscard]] DeepCellId block_of(const DeepCellId& cell) const noexcept;
    template <typename Take>
    void each_in(const DeepCellId& block, const Take& take) const;
    [[nodiscard]] std::uint8_t holds(const DeepCellId& block) const;
    void crumble(std::span<const CellEdit> blocks);
    /// Do those last joints bear all that? By their section, as Bearing.
    [[nodiscard]] bool bear(const std::vector<DeepCellId>& joints, const std::vector<DeepCellId>& all) const;

    Cells& fine_;
    int finer_;  ///< quarterings of a block, and halvings of its height
    DeepBall ball_;
    Cells cells_;
    Loose loose_;
    Bearing bearing_;
    std::vector<DeepCellId> last_;     ///< the blocks look() found last
    std::vector<DeepCellId> crumbled_;  ///< cells, by bearing_
};

}  // namespace sphorex::terrain::fall
