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
  return anxtest::summary();
}
