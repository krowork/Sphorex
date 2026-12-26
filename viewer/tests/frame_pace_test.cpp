// Tests of the frames kept in step with the screen (frame_pace.hpp).
#include "scene/frame_pace.hpp"
#include "test_framework.hpp"

using namespace sphorex::viewer;

TEST_CASE(frame_pace_shows_each_frame_for_whole_refreshes) {
    // On 144 Hz, 60 is nearer 72 (1 in 2) than 48 (1 in 3), by their ratio.
    FramePace p = frame_pace(60.0, 144);
    CHECK(p.interval == 2);
    CHECK_NEAR(p.fps, 72.0, 1e-12);
    p = frame_pace(50.0, 144);
    CHECK(p.interval == 3);
    CHECK_NEAR(p.fps, 48.0, 1e-12);
    CHECK(frame_pace(30.0, 144).interval == 5);  // 28.8 rather than 36
    CHECK(frame_pace(140.0, 144).interval == 1);
    // On 60 Hz, 60 is every refresh, 30 one in two.
    CHECK(frame_pace(60.0, 60).interval == 1);
    CHECK(frame_pace(30.0, 60).interval == 2);
    CHECK(frame_pace(1.0, 60).interval == 60);
}

TEST_CASE(frame_pace_shows_every_refresh_for_none_or_more) {
    for (const double fps : {0.0, 144.0, 240.0}) {
        const FramePace p = frame_pace(fps, 144);
        CHECK(p.interval == 1);
        CHECK_NEAR(p.fps, 144.0, 1e-12);
    }
    // A screen of unknown refresh: every one, as many as asked.
    const FramePace unknown = frame_pace(60.0, 0);
    CHECK(unknown.interval == 1);
    CHECK_NEAR(unknown.fps, 60.0, 1e-12);
}
