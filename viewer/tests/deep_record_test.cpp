// Tests of the frames of --record and the moves between them (no window or
// GPU required).
#include "scene/deep_record.hpp"
#include "test_framework.hpp"

#include <cmath>
#include <numbers>

using namespace sphorex;
using namespace sphorex::viewer;

TEST_CASE(deep_record_waits_however_many_frames_it_takes) {
    Options options;
    options.record_frames = 2;
    options.record_dir = "out";
    DeepRecorder recorder(options);
    // The first picture and those after it alike. (That a loading that is
    // stuck is given up, LoadingWatch tells.)
    for (const char* name : {"frame_0000.png", "frame_0001.png"}) {
        for (int k = 0; k < 100'000; ++k) CHECK(!recorder.due(false));
        CHECK(recorder.next() == std::filesystem::path("out") / name);
        CHECK(recorder.due(true) == recorder.next());
        (void)recorder.saved();
    }
}

TEST_CASE(deep_record_waits_for_all_in_view) {
    Options options;
    options.record_frames = 2;
    options.record_dir = "out";
    DeepRecorder recorder(options);
    // Never in the first frames after a move, though all is in.
    CHECK(!recorder.due(true));
    CHECK(!recorder.due(true));
    CHECK(!recorder.due(false));
    const auto first = recorder.due(true);
    CHECK(first && *first == std::filesystem::path("out") / "frame_0000.png");
    CHECK(!recorder.saved());
    CHECK(!recorder.due(true));
    CHECK(!recorder.due(true));
    const auto second = recorder.due(true);
    CHECK(second && *second == std::filesystem::path("out") / "frame_0001.png");
    CHECK(recorder.saved());
}

TEST_CASE(deep_record_digs_turns_and_moves_the_time) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    camera.turn(0.0, -1.0);
    const double heading = camera.heading;
    const DeepCamera left = camera;
    DeepWalker walker;
    double t_days = 1.0;
    Options options;
    options.record_hours = 6.0;
    options.record_turn_deg = 10.0;
    const RecordScene scene{.world = world, .camera = camera, .walker = walker, .t_days = t_days, .left_eye = left};
    CHECK(!DeepRecorder(options).step(scene).dug);
    CHECK_NEAR(t_days, 1.25, 1e-12);
    CHECK_NEAR(camera.heading - heading, 10.0 * std::numbers::pi / 180.0, 1e-9);
    CHECK(world.edits().edit_count() == 0);
    options.record_digs = 1;
    const DeepRecorder::Moved moved = DeepRecorder(options).step(scene);
    CHECK(moved.dug && !moved.landed);
    CHECK(world.edits().edit_count() > 0 && !moved.blast);
    options.record_digs = 0;
    options.record_blast_kg = 50.0;
    const DeepRecorder::Moved blown = DeepRecorder(options).step(scene);
    CHECK(blown.dug && blown.blast && blown.blast->kg == 50.0);
}

TEST_CASE(deep_record_lands_where_the_eye_stood) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const DeepCamera left = camera;
    DeepWalker walker;
    double t_days = 0.0;
    Options options;
    options.deep_params.height_m = 1.7;
    options.record_land_s = 1.0;
    DeepOrbit orbit;
    orbit.start(camera, world.terrain().sea_radius(), 20'000.0, true);
    const RecordScene scene{
        .world = world, .camera = camera, .walker = walker, .t_days = t_days, .orbit = &orbit, .left_eye = left};
    const DeepRecorder recorder(options);
    CHECK(!recorder.step(scene).landed);
    int steps = 1;
    while (steps < 20 && !recorder.step(scene).landed) ++steps;
    CHECK(steps < 20);
    CHECK((camera.eye - left.eye).length() < 1.0);
}

TEST_CASE(deep_record_turns_the_isometric_view_round_its_place) {
    DeepWorld world(terrain::DeepTerrainParams{}, DeepWorldOptions{});
    DeepCamera camera = world.stand(20.0, 10.0, 1.7);
    const DeepCamera left = camera;
    DeepWalker walker;
    double t_days = 0.0;
    Options options;
    options.record_turn_deg = 90.0;
    DeepIso iso;
    iso.start(camera, world, 5'000.0, true);
    iso.step(camera, world, DeepInput{}, 860.0, 0.0);
    const Vec3 place = iso.focus(), eye = camera.eye;
    const RecordScene scene{
        .world = world, .camera = camera, .walker = walker, .t_days = t_days, .iso = &iso, .left_eye = left};
    const DeepRecorder recorder(options);
    // The whole turn at once, with none left to ease; four are all round.
    recorder.step(scene);
    CHECK_NEAR(std::remainder(camera.heading - left.heading, 2.0 * std::numbers::pi), 0.5 * std::numbers::pi, 2e-3);
    CHECK((camera.eye - eye).length() > 1'000.0);
    for (int i = 0; i < 3; ++i) recorder.step(scene);
    CHECK((iso.focus() - place).length() < 1e-12);
    CHECK((camera.eye - eye).length() < 1.0);
}
