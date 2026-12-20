// Tests of the threads shared by work of several kinds.
#include "test_framework.hpp"

#include <sphorex/work_pool.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

using namespace sphorex;

namespace {

/// Waits until `done()`, for a few seconds at most; whether it came.
template <class F>
bool comes(F&& done) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

}  // namespace

TEST_CASE(work_pool_does_every_piece_once) {
    WorkPool pool({.threads = 3});
    CHECK(pool.threads() == 3);
    std::atomic<int> next{0}, done{0};
    const WorkPool::Id id = pool.add(0, [&] {
        if (next++ >= 1000) return false;
        ++done;
        return true;
    });
    CHECK(comes([&] { return done == 1000; }));
    pool.remove(id);
    CHECK(done == 1000);
}

TEST_CASE(work_pool_does_the_most_urgent_first) {
    WorkPool pool({.threads = 1});
    // The thread held until both sources are there.
    std::atomic<bool> held{false}, go{false};
    const WorkPool::Id gate = pool.add(0, [&] {
        if (go) return false;
        held = true;
        while (!go) std::this_thread::yield();
        return true;
    });
    CHECK(comes([&] { return held.load(); }));
    std::mutex mutex;
    std::string order;
    const auto source = [&](char name) {
        return [&, name, left = 3]() mutable {
            if (left == 0) return false;
            --left;
            const std::lock_guard<std::mutex> lock(mutex);
            order += name;
            return true;
        };
    };
    const WorkPool::Id low = pool.add(2, source('l'));
    const WorkPool::Id high = pool.add(1, source('h'));
    go = true;
    CHECK(comes([&] {
        const std::lock_guard<std::mutex> lock(mutex);
        return order.size() == 6;
    }));
    CHECK(order == "hhhlll");
    pool.remove(gate);
    pool.remove(low);
    pool.remove(high);
}

TEST_CASE(work_pool_looks_again_when_woken) {
    WorkPool pool({.threads = 2});
    std::atomic<bool> ready{false};
    std::atomic<int> done{0};
    const WorkPool::Id id = pool.add(0, [&] {
        if (!ready.exchange(false)) return false;
        ++done;
        return true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // asleep, with nothing
    ready = true;
    pool.wake();
    CHECK(comes([&] { return done == 1; }));
    pool.remove(id);
}

TEST_CASE(work_pool_removes_a_source_once_its_piece_is_done) {
    WorkPool pool({.threads = 2});
    std::atomic<bool> started{false}, finished{false};
    const WorkPool::Id id = pool.add(0, [&] {
        if (started.exchange(true)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        finished = true;
        return true;
    });
    CHECK(comes([&] { return started.load(); }));
    pool.remove(id);
    CHECK(finished.load());
}
