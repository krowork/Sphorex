#include "sphorex/work_pool.hpp"
#include "parallel.hpp"

#include <algorithm>

#ifdef __linux__
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace sphorex {

WorkPool::WorkPool(const WorkPoolConfig& config) {
    std::size_t threads = config.threads;
    if (threads == 0) threads = std::max<std::size_t>(1, detail::max_threads() - 1);
    threads_.reserve(threads);
    for (std::size_t i = 0; i < threads; ++i) {
        threads_.emplace_back([this, background = config.background] {
#ifdef __linux__
            // A thread's own nice value, on Linux (not POSIX: there it is the
            // process's).
            if (background) (void)setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
#else
            (void)background;
#endif
            run();
        });
    }
}

WorkPool::~WorkPool() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (std::thread& thread : threads_) thread.join();
}

WorkPool::Id WorkPool::add(int priority, Source source) {
    Id id = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        id = ++last_id_;
        auto entry = std::make_shared<Entry>(Entry{.id = id, .priority = priority, .source = std::move(source)});
        // After those of its priority or higher.
        const auto at = std::upper_bound(sources_.begin(), sources_.end(), priority,
                                         [](int p, const std::shared_ptr<Entry>& e) { return p < e->priority; });
        sources_.insert(at, std::move(entry));
        ++wakes_;
    }
    wake_.notify_all();
    return id;
}

void WorkPool::remove(Id id) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto found =
        std::find_if(sources_.begin(), sources_.end(), [id](const std::shared_ptr<Entry>& e) { return e->id == id; });
    if (found == sources_.end()) return;
    const std::shared_ptr<Entry> entry = *found;
    entry->removed = true;
    sources_.erase(found);
    done_.wait(lock, [&] { return entry->running == 0; });
}

void WorkPool::wake() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        ++wakes_;
    }
    wake_.notify_all();
}

void WorkPool::run() {
    std::unique_lock<std::mutex> lock(mutex_);
    std::vector<std::shared_ptr<Entry>> sources;
    while (!stop_) {
        // A wake() from here on, while the sources are looked at, is not missed.
        const std::uint64_t seen = wakes_;
        sources = sources_;
        bool did = false;
        for (const std::shared_ptr<Entry>& entry : sources) {
            if (entry->removed) continue;
            ++entry->running;
            lock.unlock();
            const bool any = entry->source();
            lock.lock();
            if (--entry->running == 0 && entry->removed) done_.notify_all();
            if (any || stop_) {
                did = true;
                break;
            }
        }
        // From the first again after a piece, the most urgent first.
        if (did) continue;
        wake_.wait(lock, [&] { return stop_ || wakes_ != seen; });
    }
}

}  // namespace sphorex
