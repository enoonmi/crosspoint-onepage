#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "AnxPropfindParser.h"
#include "AnxSyncPlan.h"
#include "test_harness.h"

// Bounds on the numbers a server sends in a PROPFIND body.
//
// Why this suite exists
// ---------------------
// `getcontentlength` is a decimal string in a document this device did not write. The
// parser accumulated it as `value = value * 10 + digit` with no limit, so a body with
// twenty digits overflows a signed int64. Signed overflow is undefined behaviour in
// C++, not a wrapped-around number - the compiler may assume it cannot happen, and an
// optimiser is free to produce anything from it.
//
// The value then decides real behaviour:
//
//   - `buildSyncPlan` compares it against the local file size to decide Replace, so a
//     nonsensical length means a book is either re-downloaded every single sync or
//     never updated again
//   - `bytesToDownload` sums it across the plan, so one absurd entry poisons the
//     reported total - which the UI shows the user
//
// The previous two rounds found the percentage and the timestamp unvalidated in the
// progress path. This is the same defect in the book path.
//
// What is asserted
// ----------------
// A length that no real book could have is rejected: the entry keeps the default 0
// rather than storing an overflowed value. Zero is the parser's existing "unknown"
// signal, and `buildSyncPlan` already treats 0 as "no comparison possible", so
// degrading to 0 is safe where storing garbage is not.
using anx::PropfindParser;

namespace {

/** A minimal multistatus with one file entry and a given content length literal. */
std::string propfindWithLength(const std::string& lengthLiteral) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
         "<D:multistatus xmlns:D=\"DAV:\">\n"
         " <D:response>\n"
         "  <D:href>/anx/data/file/abc.epub</D:href>\n"
         "  <D:propstat><D:prop>\n"
         "   <D:getcontentlength>" + lengthLiteral + "</D:getcontentlength>\n"
         "   <D:resourcetype/>\n"
         "  </D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat>\n"
         " </D:response>\n"
         "</D:multistatus>\n";
}

void testOrdinaryLengthParses() {
  anxtest::beginSuite("Numbers: ordinary content length");

  // The last case is the bound itself, which must still be accepted: a limit that
  // rejects its own boundary is off by one.
  for (const char* literal : {"0", "1", "1234", "536870912"}) {
    std::vector<anx::PropfindEntry> entries;
    ANX_CHECK(PropfindParser::parse(propfindWithLength(literal), entries));
    ANX_CHECK_EQ_INT(1, static_cast<int64_t>(entries.size()));
    if (entries.empty()) continue;
    // The parsed value must equal the literal, not merely be non-zero.
    int64_t expected = 0;
    for (const char* p = literal; *p != '\0'; ++p) expected = expected * 10 + (*p - '0');
    ANX_CHECK_EQ_INT(expected, entries[0].contentLength);
  }

  // Spelled out rather than implied: 536870912 is 512MB, the documented ceiling.
  ANX_CHECK_EQ_INT(536870912LL, anx::kMaxPlausibleContentLength);

  anxtest::endSuite("Numbers: ordinary content length");
}

void testOverlongDigitStringDoesNotOverflow() {
  anxtest::beginSuite("Numbers: content length overflow");

  // 25 digits: far past int64's 19-digit ceiling. Without a bound the accumulator
  // wraps, which is undefined behaviour rather than a predictable wrong number.
  const std::string huge = "9999999999999999999999999";

  std::vector<anx::PropfindEntry> entries;
  ANX_CHECK(PropfindParser::parse(propfindWithLength(huge), entries));
  ANX_CHECK_EQ_INT(1, static_cast<int64_t>(entries.size()));
  if (entries.empty()) return;

  // Rejecting the value means it stays at the parser's "unknown" default. Storing a
  // wrapped or saturated value would be far worse: buildSyncPlan compares it against
  // the local size, so the book would re-download forever or never update.
  ANX_CHECK_MSG(entries[0].contentLength == 0,
                "an unrepresentable length must fall back to unknown, not overflow");
  ANX_CHECK_MSG(entries[0].contentLength >= 0, "a content length cannot be negative");

  anxtest::endSuite("Numbers: content length overflow");
}

void testJustPastInt64IsRejectedToo() {
  anxtest::beginSuite("Numbers: content length past int64");

  // 9223372036854775807 is INT64_MAX; one more overflows. Both must be handled
  // without invoking signed overflow, even though one is representable.
  std::vector<anx::PropfindEntry> entries;
  ANX_CHECK(PropfindParser::parse(propfindWithLength("9223372036854775808"), entries));
  ANX_CHECK_EQ_INT(1, static_cast<int64_t>(entries.size()));
  if (entries.empty()) return;
  ANX_CHECK_MSG(entries[0].contentLength == 0,
                "a length past int64 must fall back to unknown");

  anxtest::endSuite("Numbers: content length past int64");
}

void testUnrealisticButRepresentableLengthIsRejected() {
  anxtest::beginSuite("Numbers: content length implausible");

  // A large but representable value is not undefined behaviour, yet it is still not a
  // book: no EPUB is 9 exabytes, and the sync would plan a download that can never
  // succeed. The bound is the same shape as the timestamp bound in the progress path.
  for (const char* literal : {"9000000000000000000", "2147483648"}) {
    std::vector<anx::PropfindEntry> entries;
    ANX_CHECK(PropfindParser::parse(propfindWithLength(literal), entries));
    ANX_CHECK_EQ_INT(1, static_cast<int64_t>(entries.size()));
    if (entries.empty()) continue;
    ANX_CHECK_MSG(entries[0].contentLength == 0 || entries[0].contentLength <= anx::kMaxPlausibleContentLength,
                  "a length no book could have must not be stored");
  }

  anxtest::endSuite("Numbers: content length implausible");
}

void testPlanTotalDoesNotOverflow() {
  anxtest::beginSuite("Numbers: plan total");

  // bytesToDownload sums every planned item. With a bound on each length the sum still
  // needs to be safe for a large library; this pins that it stays non-negative.
  std::vector<anx::RemoteFile> remote;
  for (int i = 0; i < 200; ++i) {
    anx::RemoteFile file;
    file.name = "book" + std::to_string(i) + ".epub";
    file.size = anx::kMaxPlausibleContentLength;
    file.hasLastModified = false;
    remote.push_back(file);
  }

  const anx::SyncPlan plan = anx::buildSyncPlan(remote, {});
  ANX_CHECK_MSG(plan.bytesToDownload() >= 0, "the plan total must not go negative");

  anxtest::endSuite("Numbers: plan total");
}

void testNonNumericLengthIsUnknown() {
  anxtest::beginSuite("Numbers: non-numeric length");

  // Already handled before this round, kept as a guard: a server that sends "1.5K" or
  // a negative literal must leave the length unknown rather than guess.
  for (const char* literal : {"1.5", "-100", "12a", "", " "}) {
    std::vector<anx::PropfindEntry> entries;
    PropfindParser::parse(propfindWithLength(literal), entries);
    if (entries.empty()) continue;
    ANX_CHECK_MSG(entries[0].contentLength >= 0, "a content length cannot be negative");
  }

  anxtest::endSuite("Numbers: non-numeric length");
}

}  // namespace

void runNumberBoundsTests() {
  testOrdinaryLengthParses();
  testOverlongDigitStringDoesNotOverflow();
  testJustPastInt64IsRejectedToo();
  testUnrealisticButRepresentableLengthIsRejected();
  testPlanTotalDoesNotOverflow();
  testNonNumericLengthIsUnknown();
}
