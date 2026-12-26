// Tests of a long computation on a thread of its own.
#include "scene/background.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>

using namespace sphorex;
using namespace sphorex::viewer;

namespace {

/// Waits until it is done (or a few seconds have gone).
template <class T>
bool wait_done(const Background<T>& job) {
    for (int i = 0; i < 5000 && !job.done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return job.done();
}

}  // namespace

TEST_CASE(background_gives_its_result_and_its_progress) {
    std::promise<void> open;
    const std::shared_future<void> gate = open.get_future().share();
    Background<int> job([&](ProgressSpan progress) {
        progress.stage("half");
        progress.report(0.5);
        gate.wait();
        return 42;
    });
    while (job.progress().fraction() < 0.5) std::this_thread::yield();
    CHECK(!job.done());
    CHECK(std::string(job.progress().stage()) == "half");
    open.set_value();
    CHECK(wait_done(job));
    CHECK(job.take() == 42);
}

TEST_CASE(background_throws_again_what_it_threw) {
    Background<int> job([](ProgressSpan) -> int { throw std::runtime_error("no"); });
    CHECK(wait_done(job));
    bool threw = false;
    try {
        (void)job.take();
    } catch (const std::runtime_error& e) {
        threw = std::string(e.what()) == "no";
    }
    CHECK(threw);
}

TEST_CASE(background_stops_when_cancelled_or_destroyed) {
    // Cancelled, it throws Cancelled at its next check.
    Background<int> job([](ProgressSpan progress) {
        while (true) {
            progress.check();
            std::this_thread::yield();
        }
        return 0;
    });
    job.cancel();
    CHECK(job.cancelled());
    CHECK(wait_done(job));
    bool cancelled = false;
    try {
        (void)job.take();
    } catch (const Cancelled&) {
        cancelled = true;
    }
    CHECK(cancelled);
    // Destroyed while it works, it stops it and waits for it.
    {
        Background<int> busy([](ProgressSpan progress) {
            while (true) {
                progress.check();
                std::this_thread::yield();
            }
            return 0;
        });
    }
    CHECK(true);
}
