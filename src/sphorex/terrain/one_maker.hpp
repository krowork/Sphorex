// Things made once each by several threads: one that wants what another is
// making waits for it instead of making it too (not part of the public
// headers).
#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace sphorex::terrain {

/// The keys being made. What is made is kept by its user, under a mutex of
/// its own, which is the one given here.
template <class Key, class Hash = std::hash<Key>>
class OneMaker {
public:
    /// The right to make a key, until it goes (the mutex must not be held
    /// then, unless it was released).
    class Turn {
    public:
        Turn(OneMaker& of, std::mutex& mutex, Key key) : of_(&of), mutex_(&mutex), key_(std::move(key)) {}
        Turn(const Turn&) = delete;
        Turn& operator=(const Turn&) = delete;
        ~Turn() {
            if (of_ == nullptr) return;  // else it threw: another may try
            const std::lock_guard<std::mutex> lock(*mutex_);
            release();
        }
        /// Ends it, the mutex held, once what was made is kept.
        void release() {
            of_->making_.erase(key_);
            if (of_->waiting_ > 0) of_->made_.notify_all();
            of_ = nullptr;
        }

    private:
        OneMaker* of_;
        std::mutex* mutex_;
        Key key_;
    };

    /// What `find()` gives, once it gives something (as a bool), waiting
    /// while another thread makes it; or nothing (a value of its type), when
    /// it is for the caller to make: with a Turn, at once. `lock` holds the
    /// mutex, before and after.
    template <class Find>
    auto find_or_begin(std::unique_lock<std::mutex>& lock, const Key& key, Find&& find) -> decltype(find()) {
        for (;;) {
            if (auto found = find()) return found;
            if (making_.insert(key).second) return {};
            ++waiting_;
            made_.wait(lock);
            --waiting_;
        }
    }

private:
    std::unordered_set<Key, Hash> making_;
    std::condition_variable made_;
    int waiting_ = 0;
};

}  // namespace sphorex::terrain
