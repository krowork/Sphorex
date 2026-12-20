// Sphorex — threads shared by work of several kinds, each taking the most
// urgent work there is whenever it is free.
//
// Each kind of work is a source: a function that does one piece of it, if it
// has any, and says whether it did. A free thread runs the sources in order
// of priority (the lowest number first; of the same, those added first) and
// does the first piece there is: so lower work never keeps higher work
// waiting longer than a piece, and work of all kinds never takes more
// threads than the pool has (rather than each kind its own, which made the
// cores too few for them and for the threads that draw the frames).
//
// A source that had none calls wake() once it may have some again: the
// threads that found nothing sleep until then.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace sphorex {

struct WorkPoolConfig {
    /// Threads; 0 for one fewer than the hardware has (at least one).
    std::size_t threads = 0;
    /// The threads at a lower priority than the others (on Linux; as nice
    /// 10): those that draw the frames, say, go first.
    bool background = false;
};

class WorkPool {
public:
    /// Does a piece of work, if there is any; true if it did.
    using Source = std::function<bool()>;
    using Id = std::uint64_t;

    explicit WorkPool(const WorkPoolConfig& config = {});
    /// Stops once each thread is done with its piece; the sources left are
    /// not run again.
    ~WorkPool();
    WorkPool(const WorkPool&) = delete;
    WorkPool& operator=(const WorkPool&) = delete;

    [[nodiscard]] std::size_t threads() const noexcept { return threads_.size(); }

    /// Adds a source of this priority, and wakes the threads for it.
    Id add(int priority, Source source);
    /// Takes a source away, once no thread is running it (so what it
    /// refers to may go then). Not from one of its pieces.
    void remove(Id id);
    /// Some source may have work: the threads asleep look again.
    void wake();

private:
    struct Entry {
        Id id = 0;
        int priority = 0;
        Source source;
        std::size_t running = 0;  ///< threads in it
        bool removed = false;
    };

    void run();

    std::mutex mutex_;
    std::condition_variable wake_;  ///< for the threads with nothing to do
    std::condition_variable done_;  ///< for remove()
    std::vector<std::shared_ptr<Entry>> sources_;  ///< by priority
    std::uint64_t wakes_ = 0;  ///< one more for each wake() and add()
    Id last_id_ = 0;
    bool stop_ = false;
    std::vector<std::thread> threads_;
};

}  // namespace sphorex
