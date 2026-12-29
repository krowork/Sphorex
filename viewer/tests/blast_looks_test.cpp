// Tests of how the explosions look.
#include "scene/blast_looks.hpp"
#include "test_framework.hpp"

#include <vector>

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(blast_looks_flash_burn_and_leave_dust) {
    const Vec3 place{0.0, 0.0, 6.37e6}, eye = place + Vec3{30.0, 0.0, 2.0};
    const auto seen = [](const Vec3&) { return true; };
    const auto shining = [](const std::vector<BlastLooks::Puff>& puffs) {
        std::size_t n = 0;
        for (const BlastLooks::Puff& p : puffs) n += p.shines;
        return n;
    };
    BlastLooks looks;
    CHECK(looks.empty() && looks.puffs(eye, seen).empty());
    looks.add({place, 50.0});
    looks.advance(0.02);
    const std::vector<BlastLooks::Puff> first = looks.puffs(eye, seen);
    CHECK(shining(first) > 1 && shining(first) < first.size());
    CHECK(looks.puffs(eye, [](const Vec3&) { return false; }).empty());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CHECK(first[i].strength >= 0.0 && first[i].strength <= 1.0 && first[i].radius > 0.0);
        CHECK((first[i].place - place).length() < 15.0);
        CHECK(i == 0 || (first[i - 1].place - eye).length() >= (first[i].place - eye).length());
    }
    looks.advance(BlastLooks::kFireS);
    CHECK(shining(looks.puffs(eye, seen)) == 0 && !looks.puffs(eye, seen).empty());
    looks.advance(BlastLooks::kDustS);
    CHECK(looks.empty());
    for (int i = 0; i < 20; ++i) looks.add({place, 1.0});
    CHECK(looks.puffs(eye, seen).size() < 70 * BlastLooks::kMost);
}
