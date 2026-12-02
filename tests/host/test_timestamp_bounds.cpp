#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "AnxJournalCodec.h"
#include "AnxProgressJson.h"
#include "test_harness.h"

// Plausibility bounds on the timestamps that decide which side wins.
//
// Why this suite exists
// ---------------------
// The sync has one arbitration rule: between the device's position and the phone's,
// the strictly newer one wins (see ProgressBridge::decide). "Newer" is decided by
// comparing an int64 timestamp that came from a file this device did not author:
//
//   - the journal on the SD card, which a bad write or a power loss can corrupt
//   - the phone's progress.json, which a hand-edited file or a clock skew can distort
//
// Neither was range-checked. The consequence is not a crash but something worse for
// the user: an entry stamped with INT64_MAX wins every comparison forever, so that
// book's position can never be updated again, and one stamped 0 or negative loses
// forever. Both look like "sync does nothing" rather than like an error.
//
// A second, sharper problem sat in the JSON reader: it parsed numbers as double and
// cast to int64. Casting a double outside int64's range is undefined behaviour in
// C++, so a large literal was not merely wrong, it was undefined.
//
// tests/host/test_fuzz.cpp found the percentage version of this defect in the journal
// decoder. This suite pins the timestamp half, and the bound both readers need.
using anx::JournalCodec;

namespace {

// The same bounds the readers enforce: nothing before the epoch, nothing after 2100.
// A device with a wrong clock is a real scenario, and a "newer than 2100" stamp is not
// a position worth trusting.
constexpr int64_t kPlausibleMax = 4102444800LL;  // 2100-01-01T00:00:00Z

/** Build a journal blob with one record at an arbitrary timestamp. */
std::string journalWithTimestamp(int64_t updatedAt) {
  std::vector<JournalCodec::Record> records;
  records.push_back(JournalCodec::Record{"file/a.epub", updatedAt, 0.5});
  return JournalCodec::encode(records);
}

std::string jsonWithTimestamp(const std::string& timestampLiteral) {
  return "{\"schema\":1,\"device\":\"d\",\"updated_at\":1762900900,\"books\":["
         "{\"file_path\":\"file/a.epub\",\"reading_percentage\":0.5,"
         "\"updated_at\":" + timestampLiteral + "}]}";
}

void testJournalRejectsImplausibleTimestamps() {
  anxtest::beginSuite("Timestamps: journal bounds");

  // A sane timestamp survives the round trip.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK(JournalCodec::decode(journalWithTimestamp(1762900900), records) ==
              JournalCodec::DecodeStatus::Ok);
    ANX_CHECK_EQ_INT(1, static_cast<int64_t>(records.size()));
    ANX_CHECK_EQ_INT(1762900900, records[0].updatedAt);
  }

  // Zero is the "never seen" sentinel and is legal on the wire: a fresh journal entry
  // written before a clock is set would carry it.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK(JournalCodec::decode(journalWithTimestamp(0), records) == JournalCodec::DecodeStatus::Ok);
  }

  // A negative timestamp cannot come from a device clock and would lose every
  // comparison, so the book would never update again.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK_MSG(JournalCodec::decode(journalWithTimestamp(-1), records) != JournalCodec::DecodeStatus::Ok,
                  "a negative timestamp must be rejected");
  }

  // The value that would latch a book forever: it wins every comparison.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK_MSG(JournalCodec::decode(journalWithTimestamp(INT64_MAX), records) !=
                      JournalCodec::DecodeStatus::Ok,
                  "a saturating timestamp must be rejected");
  }

  // Just past the plausible horizon.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK_MSG(JournalCodec::decode(journalWithTimestamp(kPlausibleMax + 1), records) !=
                      JournalCodec::DecodeStatus::Ok,
                  "a timestamp past 2100 must be rejected");
  }

  // The horizon itself is still accepted.
  {
    std::vector<JournalCodec::Record> records;
    ANX_CHECK(JournalCodec::decode(journalWithTimestamp(kPlausibleMax), records) ==
              JournalCodec::DecodeStatus::Ok);
  }

  anxtest::endSuite("Timestamps: journal bounds");
}

void testProgressJsonRejectsImplausibleTimestamps() {
  anxtest::beginSuite("Timestamps: progress.json bounds");

  // A sane document parses and keeps the value.
  {
    anx::ProgressDocument doc;
    ANX_CHECK(anx::ProgressJson::parse(jsonWithTimestamp("1762900800"), doc));
    ANX_CHECK_EQ_INT(1, static_cast<int64_t>(doc.books.size()));
    ANX_CHECK_EQ_INT(1762900800, doc.books[0].updatedAt);
  }

  // A negative value must not become a timestamp that loses forever.
  {
    anx::ProgressDocument doc;
    const bool ok = anx::ProgressJson::parse(jsonWithTimestamp("-5"), doc);
    ANX_CHECK_MSG(!ok || doc.books.empty() || doc.books[0].updatedAt >= 0,
                  "a negative timestamp must not be stored as-is");
  }

  // A literal beyond int64 must not reach the int64 cast: that cast is undefined
  // behaviour in C++, not merely a wrong value.
  {
    anx::ProgressDocument doc;
    const bool ok = anx::ProgressJson::parse(jsonWithTimestamp("1e300"), doc);
    if (ok && !doc.books.empty()) {
      ANX_CHECK_MSG(doc.books[0].updatedAt >= 0 && doc.books[0].updatedAt <= kPlausibleMax,
                    "a huge literal must not become a usable timestamp");
    } else {
      ANX_CHECK(true);  // rejecting the document is also correct
    }
  }

  // Same for a literal that overflows a double's integer precision.
  {
    anx::ProgressDocument doc;
    const bool ok = anx::ProgressJson::parse(jsonWithTimestamp("99999999999999999999"), doc);
    if (ok && !doc.books.empty()) {
      ANX_CHECK_MSG(doc.books[0].updatedAt <= kPlausibleMax,
                    "an overflowing literal must not become a usable timestamp");
    } else {
      ANX_CHECK(true);
    }
  }

  anxtest::endSuite("Timestamps: progress.json bounds");
}

void testImplausibleTimestampCannotLatchABook() {
  anxtest::beginSuite("Timestamps: no latching");

  // The user-visible failure this whole suite is about. A journal entry stamped
  // INT64_MAX beats every future device position, so that book's progress sync stops
  // working permanently - with no error shown anywhere.
  std::vector<JournalCodec::Record> records;
  const bool accepted = JournalCodec::decode(journalWithTimestamp(INT64_MAX), records) ==
                        JournalCodec::DecodeStatus::Ok;
  ANX_CHECK_MSG(!accepted, "the decoder must not produce a book that can never update");

  anxtest::endSuite("Timestamps: no latching");
}

void testZeroIsStillAValidSentinel() {
  anxtest::beginSuite("Timestamps: zero stays valid");

  // Zero means "no timestamp known". It must remain representable, or a journal entry
  // written before the clock is set would be rejected and the position lost.
  std::vector<JournalCodec::Record> records;
  ANX_CHECK(JournalCodec::decode(journalWithTimestamp(0), records) == JournalCodec::DecodeStatus::Ok);
  if (!records.empty()) {
    ANX_CHECK_EQ_INT(0, records[0].updatedAt);
  }

  anxtest::endSuite("Timestamps: zero stays valid");
}

}  // namespace

void runTimestampBoundsTests() {
  testJournalRejectsImplausibleTimestamps();
  testProgressJsonRejectsImplausibleTimestamps();
  testImplausibleTimestampCannotLatchABook();
  testZeroIsStillAValidSentinel();
}
