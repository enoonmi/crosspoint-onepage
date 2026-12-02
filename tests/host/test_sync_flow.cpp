#include <cstddef>

#include "AnxSyncFlow.h"
#include "test_harness.h"

// The control flow of one sync run.
//
// Why this suite exists
// ---------------------
// AnxSyncActivity is a single step() switch that advances a phase while talking to
// the network, the SD card and the EPUB cache. None of that runs on the host, so its
// control flow had no test - only a check that the symbols exist. That matters
// because a wrong transition here does not crash: the screen sits on "Syncing..."
// forever, or reports "Sync complete" without having done anything. Both have
// already happened once in this project.
//
// Most of what follows is property-shaped rather than a list of pairs: every phase
// must have a way out, every phase that can fail must be able to reach Failed, and the
// terminal phases must really be terminal. Those hold regardless of which transitions
// exist today, so they catch a future edit that removes one.
using anx::SyncFlow;
using Phase = anx::SyncFlow::Phase;

namespace {

const Phase kAllPhases[] = {
    Phase::NeedWifi, Phase::Listing, Phase::Downloading,
    Phase::UploadingProgress, Phase::Done, Phase::Failed,
};
constexpr size_t kPhaseCount = sizeof(kAllPhases) / sizeof(kAllPhases[0]);

void testHappyPathIsLegal() {
  anxtest::beginSuite("SyncFlow: the happy path");

  // The sequence a successful run takes when there is at least one book.
  ANX_CHECK(SyncFlow::canTransition(Phase::NeedWifi, Phase::Listing));
  ANX_CHECK(SyncFlow::canTransition(Phase::Listing, Phase::Downloading));
  ANX_CHECK(SyncFlow::canTransition(Phase::Downloading, Phase::Downloading));
  ANX_CHECK(SyncFlow::canTransition(Phase::Downloading, Phase::UploadingProgress));
  ANX_CHECK(SyncFlow::canTransition(Phase::UploadingProgress, Phase::Done));

  anxtest::endSuite("SyncFlow: the happy path");
}

void testEmptyPlanSkipsDownloading() {
  anxtest::beginSuite("SyncFlow: empty plan");

  // With nothing to fetch the run must go straight from Listing to UploadingProgress.
  // An earlier version could not: it fell through to Downloading with an empty queue
  // and relied on the Downloading branch noticing. Stating the shortcut here means it
  // stays a decision rather than an accident.
  ANX_CHECK(SyncFlow::canTransition(Phase::Listing, Phase::UploadingProgress));

  anxtest::endSuite("SyncFlow: empty plan");
}

void testTerminalPhasesAreTerminal() {
  anxtest::beginSuite("SyncFlow: terminal phases");

  ANX_CHECK(SyncFlow::isTerminal(Phase::Done));
  ANX_CHECK(SyncFlow::isTerminal(Phase::Failed));
  ANX_CHECK(!SyncFlow::isTerminal(Phase::NeedWifi));
  ANX_CHECK(!SyncFlow::isTerminal(Phase::Listing));
  ANX_CHECK(!SyncFlow::isTerminal(Phase::Downloading));
  ANX_CHECK(!SyncFlow::isTerminal(Phase::UploadingProgress));

  // Nothing may leave a terminal phase: the user closes the screen instead. If a
  // transition existed, a redraw after completion could restart the sync.
  for (Phase to : kAllPhases) {
    ANX_CHECK_MSG(!SyncFlow::canTransition(Phase::Done, to), "Done must be terminal");
    ANX_CHECK_MSG(!SyncFlow::canTransition(Phase::Failed, to), "Failed must be terminal");
  }

  anxtest::endSuite("SyncFlow: terminal phases");
}

void testSuccessAndFailureAreDistinct() {
  anxtest::beginSuite("SyncFlow: success vs failure");

  // The UI shows counters for Done and the error line for Failed, so they must not be
  // conflated. A run that ended in Failed is judged finished, but not successful.
  ANX_CHECK(SyncFlow::isSuccess(Phase::Done));
  ANX_CHECK(!SyncFlow::isSuccess(Phase::Failed));

  for (Phase phase : kAllPhases) {
    const bool terminal = SyncFlow::isTerminal(phase);
    const bool success = SyncFlow::isSuccess(phase);
    ANX_CHECK_MSG(!success || terminal, "success implies terminal");
  }

  anxtest::endSuite("SyncFlow: success vs failure");
}

void testEveryPhaseHasAWayOut() {
  anxtest::beginSuite("SyncFlow: every phase advances");

  // The property that catches a frozen screen: from every non-terminal phase there is
  // at least one legal successor. A phase with no exit would sit on "Syncing..."
  // forever, which is indistinguishable from a slow network until the user gives up.
  for (Phase from : kAllPhases) {
    if (SyncFlow::isTerminal(from)) continue;
    bool hasExit = false;
    for (Phase to : kAllPhases) {
      if (SyncFlow::canTransition(from, to)) {
        hasExit = true;
        break;
      }
    }
    ANX_CHECK_MSG(hasExit, "a non-terminal phase must have a successor");
  }

  anxtest::endSuite("SyncFlow: every phase advances");
}

void testEveryRunnablePhaseCanFail() {
  anxtest::beginSuite("SyncFlow: failure is always reachable");

  // Every phase that touches the outside world can fail, and must be able to say so.
  // A phase that can only advance on success turns a network error into a hang.
  const Phase runnable[] = {Phase::NeedWifi, Phase::Listing, Phase::Downloading,
                            Phase::UploadingProgress};
  for (Phase from : runnable) {
    ANX_CHECK_MSG(SyncFlow::canTransition(from, Phase::Failed),
                  "a runnable phase must be able to reach Failed");
  }

  anxtest::endSuite("SyncFlow: failure is always reachable");
}

void testNoBackwardsTransitions() {
  anxtest::beginSuite("SyncFlow: no backwards moves");

  // The order phases appear in the enum is the order they may occur. A move to an
  // earlier phase would mean the run loops, and a loop in a one-step-per-frame state
  // machine is a screen that never finishes.
  for (size_t i = 0; i < kPhaseCount; ++i) {
    for (size_t j = 0; j < kPhaseCount; ++j) {
      const Phase from = kAllPhases[i];
      const Phase to = kAllPhases[j];
      if (!SyncFlow::canTransition(from, to)) continue;
      // Failed is the one exception: it is reachable from anywhere and sits late in
      // the enum only because it reads better at the end.
      if (to == Phase::Failed) continue;
      ANX_CHECK_MSG(j >= i, "a transition must not move to an earlier phase");
    }
  }

  anxtest::endSuite("SyncFlow: no backwards moves");
}

void testSelfTransitionOnlyWhereIntended() {
  anxtest::beginSuite("SyncFlow: self transitions");

  // Downloading is the only phase that legitimately repeats, because it handles one
  // book per step. Anywhere else a self-transition would be a spin.
  for (Phase phase : kAllPhases) {
    const bool self = SyncFlow::canTransition(phase, phase);
    ANX_CHECK_MSG(self == (phase == Phase::Downloading),
                  "only Downloading may repeat itself");
  }

  anxtest::endSuite("SyncFlow: self transitions");
}

}  // namespace

void runSyncFlowTests() {
  testHappyPathIsLegal();
  testEmptyPlanSkipsDownloading();
  testTerminalPhasesAreTerminal();
  testSuccessAndFailureAreDistinct();
  testEveryPhaseHasAWayOut();
  testEveryRunnablePhaseCanFail();
  testNoBackwardsTransitions();
  testSelfTransitionOnlyWhereIntended();
}
