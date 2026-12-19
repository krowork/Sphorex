// Sphorex Viewer — a long computation on a thread of its own, whose progress
// the frames read meanwhile (sphorex/progress.hpp), and which they take
// once it is done. Free of any windowing dependency.
#pragma once

#include <sphorex/progress.hpp>

#include <atomic>
#include <exception>
#include <functional>
#include <optional>
#include <thread>
#include <utility>

namespace sphorex::viewer {

/// Runs `work` on its own thread at once, with a span of its Progress. Its
/// result, or what it threw, is taken once done(). Destroyed before, it
/// cancels the work and waits for it to stop (at its next check).
template <class T>
class Background {
public:
    using Work = std::function<T(ProgressSpan)>;

    explicit Background(Work work)
        : thread_([this, work = std::move(work)] {
              try {
                  result_.emplace(work(ProgressSpan(&progress_)));
              } catch (...) {
                  error_ = std::current_exception();
              }
              done_.store(true, std::memory_order_release);
          }) {}
    ~Background() {
        progress_.cancel();
        thread_.join();
    }
    Background(const Background&) = delete;
    Background& operator=(const Background&) = delete;

    /// How far it has gone, and the stage under way.
    [[nodiscard]] const Progress& progress() const noexcept { return progress_; }
    /// Asks it to stop: it ends at its next check, throwing Cancelled.
    void cancel() noexcept { progress_.cancel(); }
    [[nodiscard]] bool cancelled() const noexcept { return progress_.cancelled(); }
    [[nodiscard]] bool done() const noexcept { return done_.load(std::memory_order_acquire); }

    /// Once done(): its result, or what it threw, thrown again (Cancelled if
    /// it was cancelled). Only once.
    [[nodiscard]] T take() {
        if (error_) std::rethrow_exception(std::exchange(error_, nullptr));
        T out = std::move(*result_);
        result_.reset();
        return out;
    }

private:
    Progress progress_;
    std::optional<T> result_;
    std::exception_ptr error_;
    std::atomic<bool> done_{false};
    std::thread thread_;  ///< last: started once the rest is made
};

}  // namespace sphorex::viewer
