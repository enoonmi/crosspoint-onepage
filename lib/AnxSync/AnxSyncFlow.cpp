#include "AnxSyncFlow.h"

namespace anx {

bool SyncFlow::canTransition(Phase from, Phase to) {
  switch (from) {
    case Phase::NeedWifi:
      return to == Phase::Listing || to == Phase::Failed;
    case Phase::Listing:
      return to == Phase::Downloading || to == Phase::UploadingProgress || to == Phase::Failed;
    case Phase::Downloading:
      // Self-transition covers "one book per step"; the others are the two ways out.
      return to == Phase::Downloading || to == Phase::UploadingProgress || to == Phase::Failed;
    case Phase::UploadingProgress:
      return to == Phase::Done || to == Phase::Failed;
    case Phase::Done:
    case Phase::Failed:
      // Terminal: the user leaves the screen rather than the state machine moving on.
      return false;
  }
  return false;
}

bool SyncFlow::isTerminal(Phase phase) {
  return phase == Phase::Done || phase == Phase::Failed;
}

bool SyncFlow::isSuccess(Phase phase) { return phase == Phase::Done; }

}  // namespace anx
