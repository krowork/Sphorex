// Tests of the progress of long computations and of how they are cancelled.
#include "test_framework.hpp"

#include <sphorex/progress.hpp>

#include <string>

using namespace sphorex;

namespace {

/// Whether running `f` throws Cancelled (and nothing else).
template <class F>
bool cancels(F&& f) {
    try {
        f();
    } catch (const Cancelled&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

}  // namespace

TEST_CASE(progress_spans_report_their_share) {
    Progress p;
    const ProgressSpan whole(&p);
    const ProgressSpan half = whole.part(0.5, 1.0);
    half.report(0.5);
    CHECK_NEAR(p.fraction(), 0.75, 1e-12);
    half.part(0.0, 0.5).report(1.0);  // the share before: it never goes back
    CHECK_NEAR(p.fraction(), 0.75, 1e-12);
    half.report(2.0);
    CHECK_NEAR(p.fraction(), 1.0, 1e-12);
}

TEST_CASE(progress_stages_share_out_by_cost) {
    Progress p;
    ProgressStages stages(ProgressSpan(&p), 4.0);
    const ProgressSpan first = stages.next("first", 1.0);
    CHECK(std::string(p.stage()) == "first");
    first.report(1.0);
    CHECK_NEAR(p.fraction(), 0.25, 1e-12);
    const ProgressSpan second = stages.next(nullptr, 3.0);
    CHECK(std::string(p.stage()) == "first");  // left to the stage to name
    second.report(0.5);
    CHECK_NEAR(p.fraction(), 0.625, 1e-12);
}

TEST_CASE(progress_cancels_at_the_next_check) {
    Progress p;
    const ProgressSpan span(&p);
    CHECK(!cancels([&] { span.check(); }));
    p.cancel();
    CHECK(p.cancelled());
    CHECK(cancels([&] { span.check(); }));
    CHECK(cancels([&] { span.part(0.2, 0.4).stage("later"); }));
    // A span of no Progress reports nowhere and is never cancelled.
    CHECK(!cancels([] { ProgressSpan().check(); }));
}
