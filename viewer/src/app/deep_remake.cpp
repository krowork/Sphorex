// The ground made again by the panel's Apply: see deep_remake.hpp.
#include "app/deep_remake.hpp"

#include <raylib.h>

namespace sphorex::viewer {

void GroundRemaker::start(const procgen::DeepPlanet& old, const DeepParams& wanted, const DeepCamera& camera) {
    params_ = wanted;
    started_ = GetTime();
    const double planet = procgen::deep_planet_cost(old.models.config, wanted.ground, &old);
    making_ = std::make_unique<Background<NewGround>>(
        [&old, wanted, planet, camera, window = window_shape()](ProgressSpan progress) {
            ProgressStages stages(progress, planet + kWorldCost + kFirstPicksCost);
            NewGround out;
            out.planet = make_planet(old.models.config, wanted, &old, stages.next(nullptr, planet));
            (void)stages.next("world", kWorldCost);
            out.world = make_world(out.planet, wanted);
            (void)stages.next("chunks in view", kFirstPicksCost);
            out.world->update(camera, window.aspect, window.pixels_high);
            progress.report(1.0);
            return out;
        });
}

void GroundRemaker::stop_to_start_again() {
    making_->cancel();
    again_ = true;
}

NewGround GroundRemaker::take() {
    const std::unique_ptr<Background<NewGround>> done = std::move(making_);
    return done->take();
}

}  // namespace sphorex::viewer
