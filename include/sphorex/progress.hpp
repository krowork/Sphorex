// Sphorex — how far a long computation has gone, and a way to stop it.
//
// A Progress is shared between the thread that computes and those that
// watch: the one computing reports into it through a ProgressSpan, a share
// of the whole that it can split among its own stages, and the others read
// it, or cancel it, at any time. Reporting never changes what is computed.
#pragma once

#include <algorithm>
#include <atomic>
#include <exception>

namespace sphorex {

/// Thrown by a computation whose Progress was cancelled.
class Cancelled : public std::exception {
public:
    [[nodiscard]] const char* what() const noexcept override { return "cancelled"; }
};

/// What a computation has done, from 0 to 1, and in which stage it is.
class Progress {
public:
    Progress() = default;
    Progress(const Progress&) = delete;  // the threads share one
    Progress& operator=(const Progress&) = delete;

    /// From 0 to 1; it never goes back.
    [[nodiscard]] double fraction() const { return fraction_.load(std::memory_order_relaxed); }
    /// The stage under way: a name that lives as long as the program (a
    /// literal), or "" before the first.
    [[nodiscard]] const char* stage() const { return stage_.load(std::memory_order_relaxed); }

    /// Asks the computation to stop: it throws Cancelled at its next check.
    void cancel() { cancelled_.store(true, std::memory_order_relaxed); }
    [[nodiscard]] bool cancelled() const { return cancelled_.load(std::memory_order_relaxed); }

    /// For the computation: what it has done.
    void report(double fraction) {
        const double f = std::clamp(fraction, 0.0, 1.0);
        double old = fraction_.load(std::memory_order_relaxed);
        while (old < f && !fraction_.compare_exchange_weak(old, f, std::memory_order_relaxed)) {}
    }
    void set_stage(const char* name) { stage_.store(name, std::memory_order_relaxed); }

private:
    std::atomic<double> fraction_{0.0};
    std::atomic<const char*> stage_{""};
    std::atomic<bool> cancelled_{false};
};

/// The share [begin, end] of a Progress that a computation reports into. A
/// default one reports nowhere and is never cancelled: a computation takes
/// one by value, defaulted, and costs nothing to those that do not watch it.
class ProgressSpan {
public:
    ProgressSpan() = default;
    explicit ProgressSpan(Progress* progress, double begin = 0.0, double end = 1.0)
        : progress_(progress), begin_(begin), end_(end) {}

    /// The share [from, to] of this one (both from 0 to 1).
    [[nodiscard]] ProgressSpan part(double from, double to) const {
        const double width = end_ - begin_;
        return ProgressSpan(progress_, begin_ + width * from, begin_ + width * to);
    }

    /// Done `fraction` (from 0 to 1) of this share.
    void report(double fraction) const {
        if (progress_) progress_->report(begin_ + (end_ - begin_) * std::clamp(fraction, 0.0, 1.0));
    }
    /// Names the stage that begins (null: leaves it to the stage, which names
    /// its own), and throws Cancelled if it was asked to stop.
    void stage(const char* name) const {
        check();
        if (progress_ && name) progress_->set_stage(name);
    }
    /// Throws Cancelled if the computation was asked to stop.
    void check() const {
        if (progress_ && progress_->cancelled()) throw Cancelled();
    }

private:
    Progress* progress_ = nullptr;
    double begin_ = 0.0;
    double end_ = 1.0;
};

/// Splits a span among stages of known costs, in their order: next(cost)
/// gives the share of the following one.
class ProgressStages {
public:
    /// `total`: the sum of the costs of the stages to come (> 0).
    ProgressStages(ProgressSpan span, double total) : span_(span), total_(total > 0.0 ? total : 1.0) {}

    /// The share of the next stage, of this cost; names it (see
    /// ProgressSpan::stage()), and throws
    /// Cancelled if the computation was asked to stop.
    ProgressSpan next(const char* name, double cost) {
        const double from = done_ / total_;
        done_ += cost;
        const ProgressSpan part = span_.part(from, std::min(1.0, done_ / total_));
        span_.report(from);
        part.stage(name);
        return part;
    }

private:
    ProgressSpan span_;
    double total_;
    double done_ = 0.0;
};

}  // namespace sphorex
