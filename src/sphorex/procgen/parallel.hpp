// Sphorex procgen — runs a loop over the cells of a mesh on several threads
// (not part of the public headers).
//
// The cells are split into fixed blocks of kBlockCells, and each thread
// takes whole blocks: what a cell computes never depends on the number of
// threads, and a sum over cells taken block by block (then over the blocks
// in order) is the same on every machine.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

namespace sphorex::procgen::detail {

/// Cells per block: enough work between two barriers to pay for them.
inline constexpr std::size_t kBlockCells = 256;

/// The most threads a loop may use: SPHOREX_THREADS when it is set to a
/// positive number, else the hardware's.
inline std::size_t max_threads() {
    static const std::size_t threads = [] {
        if (const char* env = std::getenv("SPHOREX_THREADS")) {
            const long n = std::atol(env);
            if (n > 0) return static_cast<std::size_t>(n);
        }
        return std::max<std::size_t>(1, std::thread::hardware_concurrency());
    }();
    return threads;
}

/// Lets threads wait for each other. It spins (and then yields) instead of
/// sleeping: the loops here meet every few microseconds, far sooner than a
/// sleeping thread wakes up (std::barrier was 25 % slower).
class SpinBarrier {
public:
    explicit SpinBarrier(std::size_t threads) : threads_(threads) {}

    void arrive_and_wait() {
        // The generation is read before arriving: the last one to arrive
        // starts the next one only once all have read it.
        const unsigned generation = generation_.load(std::memory_order_acquire);
        if (arrived_.fetch_add(1, std::memory_order_acq_rel) + 1 == threads_) {
            arrived_.store(0, std::memory_order_relaxed);
            generation_.store(generation + 1, std::memory_order_release);
            return;
        }
        for (int spins = 0; generation_.load(std::memory_order_acquire) == generation; ++spins) {
            if (spins > kSpins) std::this_thread::yield();
        }
    }

private:
    static constexpr int kSpins = 4000;  ///< then yield, should the threads outnumber the cores
    std::size_t threads_;
    alignas(64) std::atomic<std::size_t> arrived_{0};
    alignas(64) std::atomic<unsigned> generation_{0};
};

/// Number of blocks of `cells`.
inline std::size_t block_count(std::size_t cells) { return (cells + kBlockCells - 1) / kBlockCells; }

/// One thread's share of a parallel loop.
class Part {
public:
    Part(std::size_t thread, std::size_t threads, std::size_t cells, SpinBarrier* barrier)
        : thread_(thread), threads_(threads), cells_(cells), barrier_(barrier) {}

    /// Its blocks: cells [first_block·kBlockCells, end_block·kBlockCells) ∩ [0, cells).
    [[nodiscard]] std::size_t first_block() const { return share(blocks(), thread_); }
    [[nodiscard]] std::size_t end_block() const { return share(blocks(), thread_ + 1); }
    /// Its cells.
    [[nodiscard]] std::size_t first() const { return std::min(cells_, first_block() * kBlockCells); }
    [[nodiscard]] std::size_t last() const { return std::min(cells_, end_block() * kBlockCells); }
    /// Its share [first, last) of `count` other items (edges, say).
    [[nodiscard]] std::pair<std::size_t, std::size_t> items(std::size_t count) const {
        return {share(count, thread_), share(count, thread_ + 1)};
    }
    /// Waits until every thread of the loop gets here: what they wrote
    /// before is then seen by all.
    void sync() const {
        if (barrier_) barrier_->arrive_and_wait();
    }

private:
    [[nodiscard]] std::size_t blocks() const { return block_count(cells_); }
    [[nodiscard]] std::size_t share(std::size_t count, std::size_t t) const { return count * t / threads_; }

    std::size_t thread_;
    std::size_t threads_;
    std::size_t cells_;
    SpinBarrier* barrier_;
};

/// Runs body(part) once per thread, each part on its own blocks of `cells`;
/// returns when all are done. The calling thread is one of them. `body` must
/// not throw (a thread that left would leave the others at sync()), and
/// every thread must call sync() as many times.
template <class Body>
void in_parallel(std::size_t cells, Body&& body) {
    const std::size_t threads = std::min(max_threads(), block_count(cells));
    if (threads <= 1) {
        body(Part(0, 1, cells, nullptr));
        return;
    }
    SpinBarrier barrier(threads);
    auto run = [&](std::size_t t) noexcept { body(Part(t, threads, cells, &barrier)); };
    std::vector<std::jthread> workers;
    workers.reserve(threads - 1);
    for (std::size_t t = 1; t < threads; ++t) workers.emplace_back(run, t);
    run(0);
}

}  // namespace sphorex::procgen::detail
