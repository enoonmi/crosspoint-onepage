#include <string>
#include <vector>

#include "AnxPathMap.h"
#include "AnxPropfindParser.h"
#include "test_harness.h"

// What a truncated multistatus body does.
//
// The sync buffers the PROPFIND response and parses whatever it has. If the body
// exceeded the buffer cap the tail is dropped, and the question this suite answers
// is what the parser then does with the surviving prefix.
//
// The failure this guards against is quiet data loss: a truncated body that still
// ends at a complete <D:response> element parses perfectly, returns fewer books,
// and the sync then believes the missing ones do not exist on the server. For a
// user with enough books to hit the cap that means books silently stopped syncing,
// with no error anywhere.
//
// These tests fix the parser's behaviour so the caller's duty is explicit: the
// caller must know whether the body was truncated, because the parser cannot.

namespace {

// A two-entry multistatus document. Built as one string so the truncation points
// below can be expressed as byte offsets.
const char* kTwoEntries =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<D:multistatus xmlns:D=\"DAV:\">\n"
    "  <D:response>\n"
    "    <D:href>/dav/anx/data/file/aaaa.epub</D:href>\n"
    "    <D:propstat><D:prop>\n"
    "      <D:getcontentlength>100</D:getcontentlength>\n"
    "      <D:getlastmodified>Sun, 01 Jan 2026 00:00:00 GMT</D:getlastmodified>\n"
    "    </D:prop></D:propstat>\n"
    "  </D:response>\n"
    "  <D:response>\n"
    "    <D:href>/dav/anx/data/file/bbbb.epub</D:href>\n"
    "    <D:propstat><D:prop>\n"
    "      <D:getcontentlength>200</D:getcontentlength>\n"
    "      <D:getlastmodified>Sun, 01 Jan 2026 00:00:00 GMT</D:getlastmodified>\n"
    "    </D:prop></D:propstat>\n"
    "  </D:response>\n"
    "</D:multistatus>\n";

void testCompleteDocumentParsesBothEntries() {
  anxtest::beginSuite("PropfindParser: complete document");

  std::vector<anx::PropfindEntry> entries;
  const std::string complete(kTwoEntries);
  ANX_CHECK(anx::PropfindParser::parse(complete, entries));
  ANX_CHECK_EQ_INT(2, entries.size());
  if (entries.size() == 2) {
    ANX_CHECK_EQ_STR("aaaa.epub", entries[0].name);
    ANX_CHECK_EQ_STR("bbbb.epub", entries[1].name);
  }

  anxtest::endSuite("PropfindParser: complete document");
}

// This is the case that matters: a body cut exactly after the first
// </D:response>. Everything present is well formed, so the parser succeeds and
// reports one book instead of two. Nothing inside the parser can call that an
// error - the document it received is valid.
void testTruncationAtAnEntryBoundaryParsesOneEntry() {
  anxtest::beginSuite("PropfindParser: truncated at an entry boundary");

  const std::string complete(kTwoEntries);
  // Cut after the first </D:response>, then close the root so the prefix is a
  // valid document. This mirrors what an abrupt buffer stop can leave behind when
  // the server's next entry begins right at the boundary.
  const size_t firstEnd = complete.find("</D:response>");
  ANX_CHECK(firstEnd != std::string::npos);
  if (firstEnd == std::string::npos) {
    anxtest::endSuite("PropfindParser: truncated at an entry boundary");
    return;
  }

  const std::string truncated = complete.substr(0, firstEnd + std::string("</D:response>").size()) +
                                "\n</D:multistatus>\n";

  std::vector<anx::PropfindEntry> entries;
  const bool ok = anx::PropfindParser::parse(truncated, entries);

  // The parser is not wrong to accept this: it IS a valid multistatus document
  // containing one response. The point is that acceptance tells the caller nothing
  // about whether the server sent more.
  ANX_CHECK_MSG(ok, "a well-formed prefix parses successfully");
  ANX_CHECK_EQ_INT(1, entries.size());
  ANX_CHECK_EQ_STR("aaaa.epub", entries[0].name);

  anxtest::endSuite("PropfindParser: truncated at an entry boundary");
}

// A body cut mid-element does NOT get rejected: the inner <response> walk breaks
// on end-of-input and keeps whatever it collected, so a half-read entry (often with
// an empty name) is returned as if it were real.
//
// This was the opposite of what I expected when writing this suite, and it is why
// the client must check the overflow flag: the parser tolerates truncation at every
// position, so it can never be the thing that notices a short read.
void testTruncationMidElementIsAcceptedWithAPartialEntry() {
  anxtest::beginSuite("PropfindParser: truncated mid-element");

  const std::string complete(kTwoEntries);
  const size_t hrefStart = complete.find("bbbb.epub");
  ANX_CHECK(hrefStart != std::string::npos);
  if (hrefStart == std::string::npos) {
    anxtest::endSuite("PropfindParser: truncated mid-element");
    return;
  }

  const std::string truncated = complete.substr(0, hrefStart);

  std::vector<anx::PropfindEntry> entries;
  const bool ok = anx::PropfindParser::parse(truncated, entries);

  // Documented behaviour, not desired behaviour: parse succeeds and the second
  // entry is a fragment. Pinned so a future change to the parser's strictness is a
  // deliberate decision rather than a surprise.
  ANX_CHECK_MSG(ok, "a document cut mid-element currently parses");
  ANX_CHECK_MSG(entries.size() >= 1, "at least the complete entry survives");

  // The fragment must never become a usable book. The name rules reject an empty
  // or malformed name, so even though the parser returns it, the planner drops it
  // and reports it as ignored rather than downloading something invented.
  if (entries.size() >= 2) {
    ANX_CHECK_MSG(!anx::PathMap::isAcceptableBookName(entries[1].name),
                  "an incomplete entry must not pass the book-name rules");
  }

  anxtest::endSuite("PropfindParser: truncated mid-element");
}

// An empty body is the one truncation case the client already handles, by
// checking buf.len == 0. Recorded here so the suite shows the whole picture.
void testEmptyBodyIsRejected() {
  anxtest::beginSuite("PropfindParser: empty body");

  std::vector<anx::PropfindEntry> entries;
  ANX_CHECK(!anx::PropfindParser::parse(std::string(), entries));
  ANX_CHECK(!anx::PropfindParser::parse("", 0, entries));

  anxtest::endSuite("PropfindParser: empty body");
}

}  // namespace

void runPropfindTruncationTests() {
  testCompleteDocumentParsesBothEntries();
  testTruncationAtAnEntryBoundaryParsesOneEntry();
  testTruncationMidElementIsAcceptedWithAPartialEntry();
  testEmptyBodyIsRejected();
}
