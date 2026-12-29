// Tests of whether what a picture waits for still comes (no window or GPU
// required).
#include "scene/loading_watch.hpp"
#include "test_framework.hpp"

using namespace sphorex::viewer;

TEST_CASE(loading_watch_waits_as_long_as_the_loading_goes_on) {
    LoadingWatch watch;
    LoadingWatch::Progress progress{};
    // Hours, with one more made at times, just within the limit.
    double now = 1000.0;
    for (int k = 0; k < 100; ++k) {
        CHECK(!watch.stuck(progress, now));
        now += LoadingWatch::kStuckS - 1.0;
        CHECK(!watch.stuck(progress, now));
        ++progress[static_cast<std::size_t>(k) % progress.size()];
    }
}

TEST_CASE(loading_watch_starts_over_for_the_next_picture) {
    LoadingWatch watch;
    const LoadingWatch::Progress progress{3, 5};
    CHECK(!watch.stuck(progress, 0.0));
    watch.restart();
    CHECK(!watch.stuck(progress, 10.0 * LoadingWatch::kStuckS));
    CHECK(watch.stuck(progress, 11.0 * LoadingWatch::kStuckS));
}

TEST_CASE(loading_watch_tells_when_nothing_comes_any_more) {
    LoadingWatch watch;
    const LoadingWatch::Progress before{3, 5}, after{4, 4};
    CHECK(!watch.stuck(before, 0.0));
    CHECK(!watch.stuck(after, 100.0));
    // However many frames are drawn meanwhile: only the time counts.
    for (int k = 0; k < 100'000; ++k) CHECK(!watch.stuck(after, 101.0));
    CHECK(!watch.stuck(after, 100.0 + LoadingWatch::kStuckS - 0.1));
    CHECK(watch.stuck(after, 100.0 + LoadingWatch::kStuckS));
}
