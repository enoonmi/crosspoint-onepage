#include <string>

#include "AnxMemoryBudget.h"
#include "test_harness.h"

// Memory-budget constraints for the sync session.
//
// These are the numbers that fail confusingly when wrong: a TLS threshold below
// the handshake's real need reports "network error", and a response cap above the
// free heap runs out of memory mid-parse. Neither is visible to a compiler and
// neither can be measured on a host, so the arithmetic is asserted instead.
//
// The history behind two of them:
//   - kMinHeapForTls was 40000 here, copied without the reasoning from
//     KOReaderSyncClient.cpp, whose comment records the real measurement
//     (~48KB during the handshake, min-free-ever hitting 2600 bytes). 40000 is
//     below the handshake alone.
//   - kMaxResponse was 256KB. With a live TLS session plus both http buffers and
//     the read chunk, that is more than the usable internal SRAM, so a server
//     sending it would kill the device rather than trip the cap.
namespace {

void testTlsThresholdCoversHandshake() {
  anxtest::beginSuite("MemoryBudget: TLS threshold");

  // The threshold must at least cover the handshake's own allocations. A value
  // below this starts a handshake that cannot finish.
  ANX_CHECK_MSG(anx::MemoryBudget::kMinHeapForTls >= anx::MemoryBudget::kTlsHandshakeBytes,
                "TLS threshold must cover the handshake's own footprint");

  // The handshake measures at about 48KB; the threshold has to leave real headroom
  // above it for the HTTP buffers and the parse that follow immediately.
  ANX_CHECK_MSG(anx::MemoryBudget::kMinHeapForTls > anx::MemoryBudget::kTlsHandshakeBytes,
                "TLS threshold must leave headroom above the handshake");

  // Pin the value itself: it is a measurement, not a preference. Lowering it
  // silently reintroduces the MBEDTLS_ERR_X509_ALLOC_FAILED failure.
  ANX_CHECK_EQ_INT(55000, anx::MemoryBudget::kMinHeapForTls);

  // The two boundary behaviours.
  ANX_CHECK(!anx::MemoryBudget::allowsTls(anx::MemoryBudget::kMinHeapForTls - 1));
  ANX_CHECK(anx::MemoryBudget::allowsTls(anx::MemoryBudget::kMinHeapForTls));

  anxtest::endSuite("MemoryBudget: TLS threshold");
}

void testResponseCapFitsWithTls() {
  anxtest::beginSuite("MemoryBudget: response cap");

  // Pin the cap: it has to cover a realistic library without being able to exhaust
  // the heap. A multistatus entry is about 380 bytes, so 64KB is roughly 170 books.
  ANX_CHECK_EQ_INT(64 * 1024, anx::MemoryBudget::kMaxResponse);

  // Sanity: the cap must at least hold a library that is plausible for this device.
  // 100 books at ~380 bytes is ~38KB, comfortably inside the cap.
  constexpr size_t kBytesPerEntry = 380;
  constexpr size_t kPlausibleBooks = 100;
  ANX_CHECK_MSG(anx::MemoryBudget::kMaxResponse > kPlausibleBooks * kBytesPerEntry,
                "the cap must hold at least 100 books");

  // The derived peak has to be internally consistent: handshake + buffers + chunk
  // + cap. This catches an edit to any one constant that forgets the others.
  const uint32_t expected = anx::MemoryBudget::kTlsHandshakeBytes +
                            2 * anx::MemoryBudget::kHttpBufferSize +
                            anx::MemoryBudget::kReadChunk + anx::MemoryBudget::kMaxResponse;
  ANX_CHECK_EQ_INT(expected, anx::MemoryBudget::kPeakSessionBytes);

  // A session that just barely allows TLS cannot also hold a full response. That
  // is exactly the case the old 256KB cap hid: the client would start, then fail
  // mid-parse instead of refusing up front.
  ANX_CHECK_MSG(!anx::MemoryBudget::canHoldFullResponse(anx::MemoryBudget::kMinHeapForTls),
                "a barely-allowed session cannot hold a full response - the client "
                "must report that rather than run out of memory");

  // With the free heap this part actually has after WiFi (~300KB), a full response
  // must be holdable, otherwise the cap is unreachable in practice and the feature
  // is dead on arrival.
  ANX_CHECK_MSG(anx::MemoryBudget::canHoldFullResponse(300 * 1024),
                "300KB free must be enough to hold a full response");

  anxtest::endSuite("MemoryBudget: response cap");
}

void testOldValuesWereUnsafe() {
  anxtest::beginSuite("MemoryBudget: the values that were wrong");

  // These document the two changes rather than the current values, so a future
  // reader can see why they are what they are.
  //
  // 40000 was below the 48KB handshake on its own.
  ANX_CHECK_MSG(40000 < anx::MemoryBudget::kTlsHandshakeBytes,
                "the old 40KB TLS threshold was below the handshake alone");

  // 256KB plus the live session exceeded the SRAM this part has.
  constexpr uint32_t kUsableInternalSram = 300 * 1024;
  constexpr size_t kOldCap = 256 * 1024;
  const uint32_t oldPeak = anx::MemoryBudget::kTlsHandshakeBytes +
                           2 * anx::MemoryBudget::kHttpBufferSize +
                           anx::MemoryBudget::kReadChunk + kOldCap;
  ANX_CHECK_MSG(oldPeak > kUsableInternalSram,
                "the old 256KB cap could not fit alongside a live session");

  anxtest::endSuite("MemoryBudget: the values that were wrong");
}

}  // namespace

void runMemoryBudgetTests() {
  testTlsThresholdCoversHandshake();
  testResponseCapFitsWithTls();
  testOldValuesWereUnsafe();
}
