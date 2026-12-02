#include <cstring>
#include <string>
#include <vector>

#include "AnxJournalCodec.h"
#include "test_harness.h"

// The on-disk journal format for the device -> phone progress direction.
//
// Why this suite exists
// ---------------------
// `AnxProgressStore` owns `/.crosspoint/anx_progress.bin` and needs HalStorage, so
// it cannot run on the host; before this split, the byte-level format had no test at
// all. Every part of a hand-rolled binary format is easy to get subtly wrong, and
// the failure is quiet: a bad length check reads a few bytes of path into the
// timestamp, and the entry still looks plausible.
//
// The codec is now a pure function of bytes, so the format can be pinned exactly
// rather than round-tripped and hoped for.
//
// Format: 'A''N''X''P' version(1) count(u16), then per entry
//         pathLen(u16) flags(u8) updatedAt(i64) floatBits(u32) path
using anx::JournalCodec;

namespace {

/** |a - b| <= tolerance. Local because the harness only offers exact comparisons. */
bool nearlyEqual(double a, double b, double tolerance) {
  const double diff = a > b ? a - b : b - a;
  return diff <= tolerance;
}

JournalCodec::Record makeRecord(const char* path, int64_t updatedAt, double percentage) {
  JournalCodec::Record record;
  record.filePath = path;
  record.updatedAt = updatedAt;
  record.percentage = percentage;
  return record;
}

void testEmptyJournal() {
  anxtest::beginSuite("JournalCodec: empty journal");

  const std::string blob = JournalCodec::encode({});

  // Exactly the header and a zero count - nothing more.
  ANX_CHECK_EQ_INT(JournalCodec::kHeaderSize + 2, blob.size());
  ANX_CHECK_EQ_INT('A', static_cast<unsigned char>(blob[0]));
  ANX_CHECK_EQ_INT('N', static_cast<unsigned char>(blob[1]));
  ANX_CHECK_EQ_INT('X', static_cast<unsigned char>(blob[2]));
  ANX_CHECK_EQ_INT('P', static_cast<unsigned char>(blob[3]));
  ANX_CHECK_EQ_INT(JournalCodec::kVersion, static_cast<unsigned char>(blob[4]));
  ANX_CHECK_EQ_INT(0, static_cast<unsigned char>(blob[5]));  // count low
  ANX_CHECK_EQ_INT(0, static_cast<unsigned char>(blob[6]));  // count high

  std::vector<JournalCodec::Record> out;
  ANX_CHECK(JournalCodec::decode(blob, out) == JournalCodec::DecodeStatus::Ok);
  ANX_CHECK_EQ_INT(0, out.size());

  anxtest::endSuite("JournalCodec: empty journal");
}

void testSingleRecordLayout() {
  anxtest::beginSuite("JournalCodec: single record byte layout");

  const std::string blob = JournalCodec::encode({makeRecord("file/a.epub", 1700000000, 0.5)});

  // Header (5) + count (2) + fixed record (15) + path (11)
  ANX_CHECK_EQ_INT(JournalCodec::kHeaderSize + 2 + JournalCodec::kRecordOverhead + 11, blob.size());

  const size_t entryStart = JournalCodec::kHeaderSize + 2;
  // pathLen little-endian
  ANX_CHECK_EQ_INT(11, static_cast<unsigned char>(blob[entryStart]));
  ANX_CHECK_EQ_INT(0, static_cast<unsigned char>(blob[entryStart + 1]));
  // flags
  ANX_CHECK_EQ_INT(0, static_cast<unsigned char>(blob[entryStart + 2]));
  // updatedAt little-endian, 1700000000 = 0x6553F100
  const unsigned char* ts = reinterpret_cast<const unsigned char*>(blob.data()) + entryStart + 3;
  ANX_CHECK_EQ_INT(0x00, ts[0]);
  ANX_CHECK_EQ_INT(0xF1, ts[1]);
  ANX_CHECK_EQ_INT(0x53, ts[2]);
  ANX_CHECK_EQ_INT(0x65, ts[3]);
  ANX_CHECK_EQ_INT(0x00, ts[4]);
  ANX_CHECK_EQ_INT(0x00, ts[5]);
  ANX_CHECK_EQ_INT(0x00, ts[6]);
  ANX_CHECK_EQ_INT(0x00, ts[7]);
  // The path sits at the end, verbatim, with no NUL terminator.
  ANX_CHECK_EQ_STR("file/a.epub", blob.substr(entryStart + JournalCodec::kRecordOverhead));

  anxtest::endSuite("JournalCodec: single record byte layout");
}

void testRoundTripPreservesValues() {
  anxtest::beginSuite("JournalCodec: round trip");

  const std::vector<JournalCodec::Record> records = {
      makeRecord("file/a.epub", 1000, 0.25),
      makeRecord("file/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.epub", 1700000000, 0.0),
      makeRecord("file/c.epub", 0, 1.0),
      // A negative timestamp used to be listed here, on the grounds that encode and
      // decode should be lossless. They no longer are, deliberately: the timestamp
      // decides which side wins each merge, so a record stamped negative loses every
      // comparison and its book never updates again. test_timestamp_bounds.cpp pins
      // the rejection; this round trip now covers only values a device can write.
      makeRecord("file/中文书名.epub", 123456789, 0.333),
  };

  const std::string blob = JournalCodec::encode(records);
  std::vector<JournalCodec::Record> out;
  const JournalCodec::DecodeStatus status = JournalCodec::decode(blob, out);

  ANX_CHECK(status == JournalCodec::DecodeStatus::Ok);
  ANX_CHECK_EQ_INT(records.size(), out.size());
  if (out.size() != records.size()) return;

  for (size_t i = 0; i < records.size(); ++i) {
    ANX_CHECK_EQ_STR(records[i].filePath, out[i].filePath);
    ANX_CHECK_EQ_INT(records[i].updatedAt, out[i].updatedAt);
    // Stored as float, so compare at float precision.
    const double expected = static_cast<double>(static_cast<float>(records[i].percentage));
    ANX_CHECK(nearlyEqual(expected, out[i].percentage, 1e-6));
  }

  anxtest::endSuite("JournalCodec: round trip");
}

void testPercentageIsFloatPrecision() {
  anxtest::beginSuite("JournalCodec: percentage precision");

  // The format stores a 32-bit float on purpose: the value is quantised to a page
  // on the way back in, so double precision would be bytes spent for nothing.
  // Assert the documented consequence rather than the illusion of exactness.
  const std::string blob = JournalCodec::encode({makeRecord("file/a.epub", 1, 0.1234567890123)});
  std::vector<JournalCodec::Record> out;
  ANX_CHECK(JournalCodec::decode(blob, out) == JournalCodec::DecodeStatus::Ok);
  ANX_CHECK_EQ_INT(1, out.size());
  if (out.empty()) return;

  const double asFloat = static_cast<double>(static_cast<float>(0.1234567890123));
  ANX_CHECK(nearlyEqual(asFloat, out[0].percentage, 1e-9));
  ANX_CHECK_MSG(out[0].percentage != 0.1234567890123,
                "double precision is not preserved - the format is float by design");

  anxtest::endSuite("JournalCodec: percentage precision");
}

void testLongPathIsTruncatedNotOverflowing() {
  anxtest::beginSuite("JournalCodec: over-long path");

  // kMaxPathLen exists so a corrupt or hostile path cannot make the record claim a
  // length the file cannot hold. The encoder truncates instead of writing a bogus
  // length; the entry still round-trips, just shorter.
  std::string longPath(400, 'x');
  longPath = "file/" + longPath + ".epub";
  const std::string blob = JournalCodec::encode({makeRecord(longPath.c_str(), 5, 0.5)});

  std::vector<JournalCodec::Record> out;
  ANX_CHECK(JournalCodec::decode(blob, out) == JournalCodec::DecodeStatus::Ok);
  ANX_CHECK_EQ_INT(1, out.size());
  if (out.empty()) return;
  ANX_CHECK_EQ_INT(JournalCodec::kMaxPathLen, out[0].filePath.size());
  ANX_CHECK_EQ_STR(longPath.substr(0, JournalCodec::kMaxPathLen), out[0].filePath);

  anxtest::endSuite("JournalCodec: over-long path");
}

void testRejectsForeignAndShortInput() {
  anxtest::beginSuite("JournalCodec: rejected input");

  std::vector<JournalCodec::Record> out;

  // Empty and short inputs.
  ANX_CHECK(JournalCodec::decode(std::string(), out) == JournalCodec::DecodeStatus::TooShort);
  ANX_CHECK(JournalCodec::decode(std::string(6, '\0'), out) == JournalCodec::DecodeStatus::TooShort);

  // Right length, wrong magic: a different tool's file, or a scrambled sector.
  std::string wrongMagic = std::string("ZZZZ") + std::string("\x01\x00\x00", 3);
  ANX_CHECK(JournalCodec::decode(wrongMagic, out) == JournalCodec::DecodeStatus::BadMagic);

  // Correct magic, a version this build does not understand. Refusing is the point:
  // guessing at a future layout would scramble every entry.
  std::string futureVersion = std::string("ANXP");
  futureVersion.push_back(static_cast<char>(99));
  futureVersion.append("\x00\x00", 2);
  ANX_CHECK(JournalCodec::decode(futureVersion, out) ==
            JournalCodec::DecodeStatus::UnsupportedVersion);

  anxtest::endSuite("JournalCodec: rejected input");
}

void testTruncatedTailKeepsEarlierRecords() {
  anxtest::beginSuite("JournalCodec: truncated tail");

  // This is the state a power loss during save leaves: the file was being written
  // in order, so the head is valid and the tail is short. Keeping the records that
  // did decode is deliberate - losing the last book is better than losing all of
  // them - but the caller must be able to tell, so the status is not Ok.
  const std::vector<JournalCodec::Record> records = {
      makeRecord("file/a.epub", 100, 0.1),
      makeRecord("file/b.epub", 200, 0.2),
  };
  const std::string blob = JournalCodec::encode(records);
  ANX_CHECK(blob.size() > 12);

  // Cut in the middle of the second record.
  const std::string cut = blob.substr(0, blob.size() - 8);
  std::vector<JournalCodec::Record> out;
  const JournalCodec::DecodeStatus status = JournalCodec::decode(cut, out);

  ANX_CHECK(status == JournalCodec::DecodeStatus::Truncated);
  ANX_CHECK_EQ_INT(1, out.size());
  if (out.empty()) return;
  ANX_CHECK_EQ_STR("file/a.epub", out[0].filePath);

  anxtest::endSuite("JournalCodec: truncated tail");
}

void testCountLargerThanContentIsTruncated() {
  anxtest::beginSuite("JournalCodec: count overstates records");

  // A count field that promises more records than the data holds must not make the
  // decoder read past the buffer. It reports Truncated and returns what it has.
  std::string blob = std::string("ANXP");
  blob.push_back(static_cast<char>(JournalCodec::kVersion));
  blob.append("\x05\x00", 2);  // claims five entries
  blob += JournalCodec::encode({makeRecord("file/a.epub", 1, 0.5)}).substr(7);

  std::vector<JournalCodec::Record> out;
  ANX_CHECK(JournalCodec::decode(blob, out) == JournalCodec::DecodeStatus::Truncated);
  ANX_CHECK_EQ_INT(1, out.size());

  anxtest::endSuite("JournalCodec: count overstates records");
}

void testStatusNamesAreDistinct() {
  anxtest::beginSuite("JournalCodec: status names");

  // Log lines print these; two statuses sharing a name would make a real failure
  // indistinguishable from a benign one in the device log.
  //
  // The array length drives the loops rather than a hard-coded count: Corrupt was
  // added to the enum after this check was written, and a literal 5 would have
  // silently skipped it.
  const char* names[] = {
      JournalCodec::statusName(JournalCodec::DecodeStatus::Ok),
      JournalCodec::statusName(JournalCodec::DecodeStatus::TooShort),
      JournalCodec::statusName(JournalCodec::DecodeStatus::BadMagic),
      JournalCodec::statusName(JournalCodec::DecodeStatus::UnsupportedVersion),
      JournalCodec::statusName(JournalCodec::DecodeStatus::Corrupt),
      JournalCodec::statusName(JournalCodec::DecodeStatus::Truncated),
  };
  constexpr size_t count = sizeof(names) / sizeof(names[0]);
  for (size_t i = 0; i < count; ++i) {
    ANX_CHECK_MSG(names[i] != nullptr && names[i][0] != '\0', "status name is empty");
    for (size_t j = i + 1; j < count; ++j) {
      ANX_CHECK_MSG(std::strcmp(names[i], names[j]) != 0, "two statuses share a name");
    }
  }

  anxtest::endSuite("JournalCodec: status names");
}

}  // namespace

void runJournalCodecTests() {
  testEmptyJournal();
  testSingleRecordLayout();
  testRoundTripPreservesValues();
  testPercentageIsFloatPrecision();
  testLongPathIsTruncatedNotOverflowing();
  testRejectsForeignAndShortInput();
  testTruncatedTailKeepsEarlierRecords();
  testCountLargerThanContentIsTruncated();
  testStatusNamesAreDistinct();
}
