// Sphorex Viewer — work done on a thread of its own, for the latest of what
// is asked only: what is asked before the thread takes it replaces what was
// asked before (DeepWorld picks its chunks so, while the frames go on).
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace sphorex::viewer {

template <class Ask, class Result>
class LatestOnly {
public:
    using Work = std::function<Result(const Ask&)>;
    /// A result, with the number it was asked with.
    struct Done {
        std::uint64_t number = 0;
        Result result;
    };

    /// Starts the thread, which does `work` for each ask it takes.
    explicit LatestOnly(Work work) : work_(std::move(work)), thread_([this] { run(); }) {}
    /// Stops the thread once the work it is doing, if any, is done; what is
    /// asked and not begun is not done.
    ~LatestOnly() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    LatestOnly(const LatestOnly&) = delete;
    LatestOnly& operator=(const LatestOnly&) = delete;

    /// Asks for work, numbered by the caller, in the place of any asked for
    /// and not begun.
    void ask(std::uint64_t number, Ask ask) {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            asked_ = {number, std::move(ask)};
        }
        wake_.notify_all();
    }
    /// Waits until the work asked for as `number` is done (and not taken).
    void wait_for(std::uint64_t number) {
        std::unique_lock<std::mutex> lock(mutex_);
        done_wake_.wait(lock, [&] { return done_ && done_->number == number; });
    }
    /// The result done last, if its number is over `after` (that of the last
    /// taken); either way it is taken.
    [[nodiscard]] std::optional<Done> take(std::uint64_t after) {
        const std::lock_guard<std::mutex> lock(mutex_);
        std::optional<Done> out;
        if (done_ && done_->number > after) out = std::move(done_);
        done_.reset();
        return out;
    }

private:
    void run() {
        for (;;) {
            std::pair<std::uint64_t, Ask> ask;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [&] { return stop_ || asked_; });
                if (stop_) return;
                ask = std::move(*asked_);
                asked_.reset();
            }
            Result result = work_(ask.second);
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                done_ = Done{ask.first, std::move(result)};
            }
            done_wake_.notify_all();
        }
    }

    Work work_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable done_wake_;
    std::optional<std::pair<std::uint64_t, Ask>> asked_;  ///< the latest only
    std::optional<Done> done_;
    bool stop_ = false;
    std::thread thread_;  ///< last: started once the rest is
};

}  // namespace sphorex::viewer
