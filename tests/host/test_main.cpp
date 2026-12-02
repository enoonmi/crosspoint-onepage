#include <cstdio>

#include "test_harness.h"

void runHttpDateTests();
void runPropfindTests();
void runPathAndPlanTests();
void runProgressJsonTests();
void runProgressLocatorTests();
void runProgressBridgeTests();
void runScanMetadataTests();
void runMemoryBudgetTests();
void runPropfindTruncationTests();
void runJournalCodecTests();
void runCredentialUrlTests();
void runWebDavStatusTests();
void runSyncFlowTests();
void runSettingsFieldEditTests();
void runFuzzTests();
void runTimestampBoundsTests();

int main() {
  std::printf("AnxSync host tests (pure logic, no Arduino dependency)\n\n");
  runHttpDateTests();
  runPropfindTests();
  runPathAndPlanTests();
  runProgressJsonTests();
  runProgressLocatorTests();
  runProgressBridgeTests();
  runScanMetadataTests();
  runMemoryBudgetTests();
  runPropfindTruncationTests();
  runJournalCodecTests();
  runCredentialUrlTests();
  runWebDavStatusTests();
  runSyncFlowTests();
  runSettingsFieldEditTests();
  runFuzzTests();
  runTimestampBoundsTests();
  return anxtest::summary();
}
