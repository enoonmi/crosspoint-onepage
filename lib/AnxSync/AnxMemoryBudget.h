#pragma once

#include <cstddef>
#include <cstdint>

namespace anx {

/**
 * Memory budget for one Anx Sync session on the OnePage (ESP32-C61, 2 MB PSRAM but
 * a few hundred KB of usable internal SRAM).
 *
 * Why this is a header rather than constants inside the client
 * ------------------------------------------------------------
 * Every value here is a constraint that fails in a confusing way when it is
 * wrong: a TLS threshold below the handshake's real need produces
 * MBEDTLS_ERR_X509_ALLOC_FAILED surfacing as "network error"; a response cap above
 * the free heap produces an out-of-memory during parse. Neither can be caught by
 * compiling, and neither can be measured on a host. Putting them in one place
 * makes the arithmetic testable, so a future change that breaks the budget fails a
 * unit test instead of a user's sync.
 *
 * This header must not pull in Arduino: it is compiled by the host tests.
 */
struct MemoryBudget {
  // ---- TLS ----
  //
  // Measured in lib/KOReaderSync/KOReaderSyncClient.cpp: a Cloudflare 3-cert chain
  // makes mbedTLS do many small allocations totalling ~48KB during the handshake.
  // With ~50KB free after WiFi connects, that session drove min-free-ever to
  // 2600 bytes before failing. The failure is aggregate exhaustion, not one large
  // allocation, so the check is on total free heap.
  static constexpr uint32_t kMinHeapForTls = 55000;
  // The handshake's own footprint, for the budget arithmetic below.
  static constexpr uint32_t kTlsHandshakeBytes = 48 * 1024;

  // ---- HTTP ----
  static constexpr size_t kHttpBufferSize = 4096;  // esp_http_client rx/tx, twice
  static constexpr size_t kReadChunk = 2048;       // streaming GET scratch
  // Cap on a buffered response body (PROPFIND multistatus, progress document).
  //
  // A multistatus entry costs about 380 bytes, so this covers ~170 books. The
  // earlier 256KB only bit at ~670 books while being large enough to exhaust the
  // heap on its own alongside a live TLS session - a cap that cannot be reached
  // safely is worse than a lower one that fails predictably.
  static constexpr size_t kMaxResponse = 64 * 1024;

  // ---- Derived ----
  //
  // Everything held simultaneously at the moment a response body is allocated:
  // the TLS session, both http buffers and the read chunk, plus the body itself.
  static constexpr uint32_t kPeakSessionBytes =
      kTlsHandshakeBytes + 2 * kHttpBufferSize + kReadChunk + kMaxResponse;

  /**
   * True when the free heap is enough for a TLS session to start.
   *
   * Kept as a function so the client and the tests ask the same question.
   */
  static bool allowsTls(uint32_t freeHeap) { return freeHeap >= kMinHeapForTls; }

  /**
   * True when a session started at `freeHeap` can still hold a full-size response.
   *
   * If this is false the response cap is unreachable in that session: a server
   * sending that much would run the device out of memory mid-parse rather than hit
   * the cap and return a clean error. The client reports this instead of trying.
   */
  static bool canHoldFullResponse(uint32_t freeHeap) { return freeHeap >= kPeakSessionBytes; }
};

}  // namespace anx
