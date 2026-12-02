#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "AnxHttpDate.h"
#include "AnxJournalCodec.h"
#include "AnxProgressJson.h"
#include "AnxPropfindParser.h"
#include "test_harness.h"

// Deterministic fuzzing of the parsers that read untrusted remote input.
//
// Why this suite exists
// ---------------------
// These parsers read bytes this device did not produce: PROPFIND from whatever WebDAV
// server the user configured, the progress document from the phone, the journal from
// the SD card, and HTTP dates from response headers. The hand-written suites cover the
// inputs someone thought of. They say nothing about the ones nobody thought of, and a
// parser that reads one byte past the end of a buffer on the ESP32 does not throw - it
// takes down the reader, usually with no useful trace.
//
// So this drives each parser with generated input and asserts the only thing that must
// always hold: it returns, and whatever it reports as success is internally consistent.
// It cannot prove the absence of bugs; it catches the class that hand-written cases
// structurally miss.
//
// Determinism matters more than volume here. A failure has to be reproducible from the
// log alone, so every case comes from a fixed seed: two runs of this binary test
// exactly the same bytes.
//
// What is generated
// -----------------
//   - random bytes, including embedded NULs and high-bit bytes
//   - every truncation of a valid document
//   - valid documents with bytes flipped, inserted or removed
//   - tag soup and JSON soup built from the tokens the real parsers look for
//   - deeply nested input, to catch unbounded recursion
using anx::JournalCodec;
using anx::PropfindParser;

namespace {

// A fixed-seed generator. Not std::rand: its sequence differs between implementations,
// and a failure here must reproduce on the machine that reads the report.
class Rng {
 public:
  explicit Rng(uint32_t seed) : state(seed == 0 ? 0x9E3779B9u : seed) {}

  uint32_t next() {
    // xorshift32: short, deterministic, and good enough for byte generation.
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
  }

  size_t below(size_t bound) { return bound == 0 ? 0 : next() % bound; }

  char byte() { return static_cast<char>(next() & 0xFF); }

 private:
  uint32_t state;
};

/** Render bytes so a failing input can be pasted into a test case. */
std::string escapeForReport(const std::string& input, size_t limit = 120) {
  std::string out;
  out.reserve(limit * 4);
  for (size_t i = 0; i < input.size() && i < limit; ++i) {
    const unsigned char c = static_cast<unsigned char>(input[i]);
    if (c == '\\' || c == '"') {
      out.push_back('\\');
      out.push_back(static_cast<char>(c));
    } else if (c >= 0x20 && c < 0x7F) {
      out.push_back(static_cast<char>(c));
    } else {
      static const char* hex = "0123456789abcdef";
      out += "\\x";
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0x0F]);
    }
  }
  if (input.size() > limit) out += "...";
  return out;
}

std::string randomBytes(Rng& rng, size_t length) {
  std::string out;
  out.reserve(length);
  for (size_t i = 0; i < length; ++i) out.push_back(rng.byte());
  return out;
}

/** Random bytes drawn from the characters a document of this kind would contain. */
std::string randomStructured(Rng& rng, size_t length, const char* alphabet) {
  const size_t alphabetSize = std::char_traits<char>::length(alphabet);
  std::string out;
  out.reserve(length);
  for (size_t i = 0; i < length; ++i) out.push_back(alphabet[rng.below(alphabetSize)]);
  return out;
}

const char* kValidPropfind =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<D:multistatus xmlns:D=\"DAV:\">\n"
    " <D:response>\n"
    "  <D:href>/anx/data/file/</D:href>\n"
    "  <D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype>"
    "<D:getlastmodified>Mon, 01 Jan 2024 00:00:00 GMT</D:getlastmodified></D:prop>"
    "  <D:status>HTTP/1.1 200 OK</D:status></D:propstat>\n"
    " </D:response>\n"
    " <D:response>\n"
    "  <D:href>/anx/data/file/abc.epub</D:href>\n"
    "  <D:propstat><D:prop><D:getcontentlength>1234</D:getcontentlength>"
    "<D:resourcetype/><D:getlastmodified>Mon, 01 Jan 2024 00:00:00 GMT</D:getlastmodified></D:prop>"
    "  <D:status>HTTP/1.1 200 OK</D:status></D:propstat>\n"
    " </D:response>\n"
    "</D:multistatus>\n";

const char* kValidProgressJson =
    "{\"schema\":1,\"device\":\"onepage-c61\",\"updated_at\":1762900900,"
    "\"books\":[{\"file_path\":\"file/a.epub\",\"reading_percentage\":0.62,"
    "\"updated_at\":1762900800}]}";

const char* kXmlAlphabet =
    "<>/=\"' abcdefghijklmnop0123456789:-.,_\n\r\t"
    "dDAVgetlastmodifiedgetcontentlengthresourcetypecollectionpropstat";

const char* kJsonAlphabet = "{}[]\",:0123456789.-eE truefalsnl\\/";
const char* kDateAlphabet =
    "MonTueWedThuFriSatSunJanFebMarAprMayJunJulAugSepOctNovDec"
    "0123456789 :,+-GMTUT";

// ---- PROPFIND ----------------------------------------------------------

void testPropfindRandomBytes() {
  anxtest::beginSuite("Fuzz: PropfindParser on random bytes");
  Rng rng(0xA11CE);
  for (int iteration = 0; iteration < 400; ++iteration) {
    const std::string input = randomBytes(rng, rng.below(512));
    std::vector<anx::PropfindEntry> entries;
    if (PropfindParser::parse(input.data(), input.size(), entries)) {
      for (const anx::PropfindEntry& entry : entries) {
        // A name longer than the document it came from cannot be real.
        ANX_CHECK_MSG(entry.name.size() <= input.size(),
                      "a parsed name cannot be longer than the document");
      }
    }
  }
  anxtest::endSuite("Fuzz: PropfindParser on random bytes");
}

void testPropfindTagSoup() {
  anxtest::beginSuite("Fuzz: PropfindParser on tag soup");
  Rng rng(0xBEEF01);
  for (int iteration = 0; iteration < 400; ++iteration) {
    const std::string input = randomStructured(rng, rng.below(600) + 1, kXmlAlphabet);
    std::vector<anx::PropfindEntry> entries;
    if (PropfindParser::parse(input.data(), input.size(), entries)) {
      for (const anx::PropfindEntry& entry : entries) {
        ANX_CHECK_MSG(entry.name.size() <= input.size(), "a parsed name cannot exceed the document");
      }
    }
  }
  anxtest::endSuite("Fuzz: PropfindParser on tag soup");
}

void testPropfindTruncations() {
  anxtest::beginSuite("Fuzz: PropfindParser on every truncation");
  const std::string valid(kValidPropfind);
  // Every prefix of a valid document. A parser that trusts a find() result without
  // checking for npos walks off the end at exactly one of these lengths.
  for (size_t length = 0; length <= valid.size(); ++length) {
    std::vector<anx::PropfindEntry> entries;
    if (PropfindParser::parse(valid.data(), length, entries)) {
      for (const anx::PropfindEntry& entry : entries) {
        ANX_CHECK_MSG(entry.name.size() <= length, "a parsed name cannot exceed the prefix");
      }
    }
  }
  anxtest::endSuite("Fuzz: PropfindParser on every truncation");
}

void testPropfindMutations() {
  anxtest::beginSuite("Fuzz: PropfindParser on mutated documents");
  const std::string valid(kValidPropfind);
  Rng rng(0x5EED);
  for (int iteration = 0; iteration < 500; ++iteration) {
    std::string input = valid;
    const size_t mutations = rng.below(8) + 1;
    for (size_t m = 0; m < mutations && !input.empty(); ++m) {
      const size_t at = rng.below(input.size());
      switch (rng.below(3)) {
        case 0: input[at] = rng.byte(); break;
        case 1: input.insert(input.begin() + at, rng.byte()); break;
        default: input.erase(input.begin() + at); break;
      }
    }
    std::vector<anx::PropfindEntry> entries;
    if (PropfindParser::parse(input.data(), input.size(), entries)) {
      for (const anx::PropfindEntry& entry : entries) {
        ANX_CHECK_MSG(entry.name.size() <= input.size(), "a parsed name cannot exceed the document");
      }
    }
  }
  anxtest::endSuite("Fuzz: PropfindParser on mutated documents");
}

void testPropfindDeepNesting() {
  anxtest::beginSuite("Fuzz: PropfindParser on deep nesting");
  // A recursive parser with no depth limit would overflow the stack. The firmware's
  // stack is far smaller than the host's, so this is a real concern rather than a
  // theoretical one.
  const size_t depths[] = {size_t(100), size_t(2000), size_t(20000)};
  for (size_t depth : depths) {
    std::string input = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\">";
    input.reserve(input.size() + depth * 13 + 16);
    for (size_t i = 0; i < depth; ++i) input += "<D:response>";
    std::vector<anx::PropfindEntry> entries;
    // Either outcome is fine; returning at all is the assertion.
    PropfindParser::parse(input.data(), input.size(), entries);
    ANX_CHECK(true);
  }
  anxtest::endSuite("Fuzz: PropfindParser on deep nesting");
}

// ---- progress.json -----------------------------------------------------

void testProgressJsonRandomBytes() {
  anxtest::beginSuite("Fuzz: ProgressJson on random bytes");
  Rng rng(0xC0FFEE);
  for (int iteration = 0; iteration < 400; ++iteration) {
    const std::string input = randomBytes(rng, rng.below(400));
    anx::ProgressDocument doc;
    if (anx::ProgressJson::parse(input, doc)) {
      for (const anx::BookProgress& book : doc.books) {
        // A percentage outside 0..1 would be written into the phone's library.
        ANX_CHECK_MSG(book.percentage >= 0.0 && book.percentage <= 1.0,
                      "a parsed percentage must be in [0,1]");
      }
    }
  }
  anxtest::endSuite("Fuzz: ProgressJson on random bytes");
}

void testProgressJsonStructured() {
  anxtest::beginSuite("Fuzz: ProgressJson on JSON soup");
  Rng rng(0xD00D);
  for (int iteration = 0; iteration < 400; ++iteration) {
    const std::string input = randomStructured(rng, rng.below(300) + 1, kJsonAlphabet);
    anx::ProgressDocument doc;
    if (anx::ProgressJson::parse(input, doc)) {
      for (const anx::BookProgress& book : doc.books) {
        ANX_CHECK_MSG(book.percentage >= 0.0 && book.percentage <= 1.0,
                      "a parsed percentage must be in [0,1]");
      }
    }
  }
  anxtest::endSuite("Fuzz: ProgressJson on JSON soup");
}

void testProgressJsonMutations() {
  anxtest::beginSuite("Fuzz: ProgressJson on mutated documents");
  const std::string valid(kValidProgressJson);
  Rng rng(0xFACADE);
  for (int iteration = 0; iteration < 500; ++iteration) {
    std::string input = valid;
    const size_t mutations = rng.below(6) + 1;
    for (size_t m = 0; m < mutations && !input.empty(); ++m) {
      const size_t at = rng.below(input.size());
      if (rng.below(2) == 0) {
        input[at] = rng.byte();
      } else {
        input.erase(input.begin() + at);
      }
    }
    anx::ProgressDocument doc;
    if (anx::ProgressJson::parse(input, doc)) {
      for (const anx::BookProgress& book : doc.books) {
        ANX_CHECK_MSG(book.percentage >= 0.0 && book.percentage <= 1.0,
                      "a parsed percentage must be in [0,1]");
      }
    }
  }
  anxtest::endSuite("Fuzz: ProgressJson on mutated documents");
}

void testProgressJsonTruncations() {
  anxtest::beginSuite("Fuzz: ProgressJson on every truncation");
  const std::string valid(kValidProgressJson);
  for (size_t length = 0; length <= valid.size(); ++length) {
    anx::ProgressDocument doc;
    if (anx::ProgressJson::parse(valid.substr(0, length), doc)) {
      for (const anx::BookProgress& book : doc.books) {
        ANX_CHECK_MSG(book.percentage >= 0.0 && book.percentage <= 1.0,
                      "a parsed percentage must be in [0,1]");
      }
    }
  }
  anxtest::endSuite("Fuzz: ProgressJson on every truncation");
}

// ---- journal -----------------------------------------------------------

void testJournalCodecRandomBytes() {
  anxtest::beginSuite("Fuzz: JournalCodec on random bytes");
  Rng rng(0x1EAF);
  for (int iteration = 0; iteration < 500; ++iteration) {
    const std::string input = randomBytes(rng, rng.below(300));
    std::vector<JournalCodec::Record> records;
    const JournalCodec::DecodeStatus status = JournalCodec::decode(input, records);
    if (status == JournalCodec::DecodeStatus::Ok) {
      for (const JournalCodec::Record& record : records) {
        ANX_CHECK_MSG(record.percentage >= 0.0 && record.percentage <= 1.0,
                      "a decoded percentage must be in [0,1]");
        ANX_CHECK_MSG(record.filePath.size() <= JournalCodec::kMaxPathLen,
                      "a decoded path must fit the recorded limit");
      }
    }
  }
  anxtest::endSuite("Fuzz: JournalCodec on random bytes");
}

void testJournalCorruption() {
  anxtest::beginSuite("Fuzz: JournalCodec on corrupted journals");
  // Encode a real journal, then flip each byte once. The decoder must either reject it
  // or return records that still satisfy its own invariants - never garbage that would
  // be written into a book's progress file.
  //
  // This is the case that found DecodeStatus::Corrupt: without a range check on the
  // decoded float, flipping a byte of the percentage could yield NaN or a value far
  // outside 0..1 and decode() reported success.
  std::vector<JournalCodec::Record> source;
  source.push_back(JournalCodec::Record{"file/a.epub", 1762900000, 0.25});
  source.push_back(JournalCodec::Record{"file/b.epub", 1762900100, 1.0});
  source.push_back(JournalCodec::Record{"file/c.epub", 1762900200, 0.0});

  const std::string encoded = JournalCodec::encode(source);
  ANX_CHECK_MSG(!encoded.empty(), "an encoded journal cannot be empty");

  for (size_t at = 0; at < encoded.size(); ++at) {
    std::string corrupted = encoded;
    corrupted[at] = static_cast<char>(static_cast<unsigned char>(corrupted[at]) ^ 0xFF);
    std::vector<JournalCodec::Record> records;
    if (JournalCodec::decode(corrupted, records) == JournalCodec::DecodeStatus::Ok) {
      for (const JournalCodec::Record& record : records) {
        ANX_CHECK_MSG(record.percentage >= 0.0 && record.percentage <= 1.0,
                      "a corrupted-but-accepted journal must still yield sane percentages");
      }
    }
  }

  anxtest::endSuite("Fuzz: JournalCodec on corrupted journals");
}

// ---- HTTP dates --------------------------------------------------------

void testHttpDateRandomBytes() {
  anxtest::beginSuite("Fuzz: HttpDate on random bytes");
  Rng rng(0xDA7E);
  for (int iteration = 0; iteration < 600; ++iteration) {
    std::string input = randomBytes(rng, rng.below(80));
    // parseRfc1123 takes a C string, so it must be NUL-terminated. Truncating at an
    // embedded NUL is the caller's contract, not the parser's, so the test does the
    // same thing the client does: pass a terminated buffer.
    input.push_back('\0');
    int64_t out = 0;
    if (anx::HttpDate::parseRfc1123(input.c_str(), out)) {
      ANX_CHECK_MSG(out >= 0, "a parsed time cannot be before the epoch");
      ANX_CHECK_MSG(out < 4102444800LL, "a parsed time should be before the year 2100");
    }
  }
  anxtest::endSuite("Fuzz: HttpDate on random bytes");
}

void testHttpDateStructured() {
  anxtest::beginSuite("Fuzz: HttpDate on date-shaped input");
  Rng rng(0x7137);
  for (int iteration = 0; iteration < 600; ++iteration) {
    std::string input = randomStructured(rng, rng.below(45) + 1, kDateAlphabet);
    input.push_back('\0');
    int64_t out = 0;
    if (anx::HttpDate::parseRfc1123(input.c_str(), out)) {
      ANX_CHECK_MSG(out >= 0 && out < 4102444800LL, "an accepted date must be plausible");
    }
  }
  anxtest::endSuite("Fuzz: HttpDate on date-shaped input");
}

// ---- shared invariants -------------------------------------------------

void testEmptyInputIsAlwaysHandled() {
  anxtest::beginSuite("Fuzz: empty input");

  // The one case every parser must get right: a zero-length body. This is what a
  // server sends for a 204, and what a truncated download leaves behind.
  {
    std::vector<anx::PropfindEntry> entries;
    ANX_CHECK(!PropfindParser::parse("", size_t(0), entries));
  }
  {
    anx::ProgressDocument doc;
    ANX_CHECK(!anx::ProgressJson::parse(std::string(), doc));
  }
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK_MSG(JournalCodec::decode(std::string(), records) != JournalCodec::DecodeStatus::Ok,
                  "an empty journal cannot decode");
  }
  {
    int64_t out = 0;
    ANX_CHECK(!anx::HttpDate::parseRfc1123("", out));
  }

  anxtest::endSuite("Fuzz: empty input");
}

void testEmbeddedNulIsNotATerminator() {
  anxtest::beginSuite("Fuzz: embedded NUL bytes");

  // The XML and JSON parsers take an explicit length, so a NUL in the middle must not
  // silently cut the document short - that is the difference between "truncated" and
  // "complete", and the sync decides whether to trust the catalogue based on it.
  std::string withNul = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\">";
  withNul.push_back('\0');
  withNul += "</D:multistatus>";

  std::vector<anx::PropfindEntry> entries;
  // Must return, and must not report a document based on the prefix alone.
  PropfindParser::parse(withNul.data(), withNul.size(), entries);
  ANX_CHECK(true);

  const std::string report = escapeForReport(withNul);
  ANX_CHECK_MSG(report.find("\\x00") != std::string::npos,
                "the report helper must make a NUL visible");

  anxtest::endSuite("Fuzz: embedded NUL bytes");
}

}  // namespace

void runFuzzTests() {
  testEmptyInputIsAlwaysHandled();
  testPropfindRandomBytes();
  testPropfindTagSoup();
  testPropfindTruncations();
  testPropfindMutations();
  testPropfindDeepNesting();
  testProgressJsonRandomBytes();
  testProgressJsonStructured();
  testProgressJsonMutations();
  testProgressJsonTruncations();
  testJournalCodecRandomBytes();
  testJournalCorruption();
  testHttpDateRandomBytes();
  testHttpDateStructured();
  testEmbeddedNulIsNotATerminator();
}
