#pragma once

#include <cstddef>

namespace anx {

/**
 * The phase sequence of one sync run, as a testable state machine.
 *
 * Why this is separate from AnxSyncActivity
 * -----------------------------------------
 * AnxSyncActivity is one `step()` switch that advances a phase and talks to the
 * network, the SD card and the EPUB cache. It cannot run on the host, so its control
 * flow had no test at all - only a static check that the symbols exist. That is the
 * weakest coverage in the whole feature, and this is exactly the kind of code where a
 * missing transition is invisible: the screen simply sits on "Syncing..." forever, or
 * jumps to "Sync complete" without having done anything.
 *
 * The transition rules are not interesting on their own; what matters is that every
 * phase has a way out, that failure is reachable from every phase that can fail, and
 * that the terminal phases really are terminal. Those are properties, and they can be
 * checked without a network.
 *
 * The Activity uses this enum and these rules directly rather than keeping a private
 * copy - a second copy is what would drift, and the drift would be invisible.
 */
class SyncFlow {
 public:
  /** The phases of a run, in the order they may occur. */
  enum class Phase {
    /** Waiting for the Wi-Fi picker. */
    NeedWifi,
    /** PROPFIND in flight. */
    Listing,
    /** Fetching books one per step. */
    Downloading,
    /** Reading device positions, exchanging the progress document. */
    UploadingProgress,
    /** Finished successfully. */
    Done,
    /** Finished with an error; errorLine says what. */
    Failed,
  };

  /**
   * True when `to` is a legal successor of `from`.
   *
   * The rules, and why each is what it is:
   *
   *   NeedWifi   -> Listing   the picker connected; start the sync
   *   NeedWifi   -> Failed    the picker was cancelled, or no server is configured
   *   Listing    -> Downloading  the plan has books to fetch
   *   Listing    -> UploadingProgress  the plan is empty; skip straight to progress
   *   Listing    -> Failed    PROPFIND failed
   *   Downloading -> Downloading  one book per step
   *   Downloading -> UploadingProgress  the last book finished (or failed - a single
   *                                     bad book is counted, not fatal)
   *   UploadingProgress -> Done   the exchange finished, whether or not the PUT
   *                               succeeded: a failed progress upload is a warning,
   *                               because a later sync resends it
   *   any        -> Failed    a step can always give up
   *
   * Matching the Activity
   * ---------------------
   * AnxSyncActivity's Downloading branch ends with `++pendingIndex; return;` without
   * assigning `phase`, so it stays in Downloading implicitly. That is the
   * self-transition modelled here, spelled out rather than left implicit because a
   * reader of the rules should not have to infer it from a missing assignment.
   *
   * Failed is reached through finishWithError(), which the Activity calls from
   * outside step(), so it is not one of the assignments the switch contains. The
   * "any -> Failed" rule above covers it.
   *
   * Deliberately not allowed: Done -> anything, Failed -> anything (the user leaves
   * the screen instead), and any backwards move. A backwards move would mean a loop,
   * and a loop in a one-step-per-frame state machine is a frozen screen.
   */
  static bool canTransition(Phase from, Phase to);

  /** True when the phase is finished and the UI only waits for Back. */
  static bool isTerminal(Phase phase);

  /**
   * True when the sync reached an end state without an error.
   *
   * Separate from isTerminal because the UI treats the two differently: Done shows
   * the counters, Failed shows the error line.
   */
  static bool isSuccess(Phase phase);

 private:
  SyncFlow() = delete;
};

}  // namespace anx
