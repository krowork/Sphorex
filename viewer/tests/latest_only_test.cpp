// Tests of work done on a thread for the latest of what is asked only.
#include "scene/latest_only.hpp"
#include "test_framework.hpp"

#include <atomic>
#include <future>
#include <mutex>
#include <vector>

using namespace sphorex::viewer;

TEST_CASE(latest_only_does_what_is_asked_and_gives_it_once) {
    LatestOnly<int, int> worker([](const int& x) { return 10 * x; });
    worker.ask(1, 4);
    worker.wait_for(1);
    const auto done = worker.take(0);
    CHECK(done && done->number == 1 && done->result == 40);
    CHECK(!worker.take(0));  // taken
    worker.ask(2, 5);
    worker.wait_for(2);
    CHECK(!worker.take(2));  // not over what was taken: dropped
    CHECK(!worker.take(0));
}

TEST_CASE(latest_only_does_only_the_latest_asked_while_busy) {
    std::promise<void> open;
    const std::shared_future<void> gate = open.get_future().share();
    std::promise<void> began;
    std::mutex mutex;
    std::vector<int> done_for;
    LatestOnly<int, int> worker([&](const int& x) {
        if (x == 1) {
            began.set_value();
            gate.wait();  // busy with 1 while 2, 3 and 4 are asked
        }
        const std::lock_guard<std::mutex> lock(mutex);
        done_for.push_back(x);
        return x;
    });
    worker.ask(1, 1);
    began.get_future().wait();
    worker.ask(2, 2);
    worker.ask(3, 3);
    worker.ask(4, 4);
    open.set_value();
    worker.wait_for(4);
    {
        const std::lock_guard<std::mutex> lock(mutex);
        CHECK(done_for == std::vector<int>({1, 4}));
    }
    const auto done = worker.take(1);
    CHECK(done && done->number == 4 && done->result == 4);
}

TEST_CASE(latest_only_waits_for_the_number_asked) {
    std::atomic<int> calls{0};
    LatestOnly<int, int> worker([&](const int& x) {
        ++calls;
        return x;
    });
    for (std::uint64_t n = 1; n <= 50; ++n) {
        worker.ask(n, static_cast<int>(n));
        if (n % 10 == 0) {
            worker.wait_for(n);
            const auto done = worker.take(n - 1);
            CHECK(done && done->number == n && done->result == static_cast<int>(n));
        }
    }
    CHECK(calls >= 5 && calls <= 50);
}

TEST_CASE(latest_only_stops_with_work_asked) {
    std::atomic<int> calls{0};
    {
        LatestOnly<int, int> worker([&](const int& x) {
            ++calls;
            return x;
        });
        for (std::uint64_t n = 1; n <= 20; ++n) worker.ask(n, static_cast<int>(n));
    }  // joins, whatever it was doing
    CHECK(calls <= 20);
}
