#include "AnxJournalCodec.h"

#include <cstring>
#include <utility>

namespace anx {

constexpr uint8_t JournalCodec::kMagic[4];

namespace {

uint16_t readU16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int64_t readI64(const uint8_t* p) {
  uint64_t value = 0;
  for (int i = 7; i >= 0; --i) {
    value = (value << 8) | p[i];
  }
  return static_cast<int64_t>(value);
}

void writeU16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void writeU32(std::string& out, uint32_t value) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((value >> (i * 8)) & 0xFF));
}

void writeI64(std::string& out, int64_t value) {
  const uint64_t bits = static_cast<uint64_t>(value);
  for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((bits >> (i * 8)) & 0xFF));
}

}  // namespace

std::string JournalCodec::encode(const std::vector<Record>& records) {
  std::string out;
  // Reserve up front: this runs on every sync and appending one byte at a time would
  // reallocate repeatedly on a device with 2MB of PSRAM shared with the EPUB cache.
  size_t needed = kHeaderSize;
  for (const Record& record : records) {
    needed += kRecordOverhead + record.filePath.size();
  }
  out.reserve(needed);

  out.append(reinterpret_cast<const char*>(kMagic), sizeof(kMagic));
  out.push_back(static_cast<char>(kVersion));
  writeU16(out, static_cast<uint16_t>(records.size()));

  for (const Record& record : records) {
    // The path is truncated rather than rejected: a book whose name does not fit was
    // already refused by PathMap, so reaching here means the limit changed, and losing
    // the tail of one name beats failing the whole save.
    const uint16_t pathLen =
        static_cast<uint16_t>(record.filePath.size() > kMaxPathLen ? kMaxPathLen : record.filePath.size());
    writeU16(out, pathLen);
    out.push_back(0);  // flags, reserved
    writeI64(out, record.updatedAt);

    const float asFloat = static_cast<float>(record.percentage);
    uint32_t bits = 0;
    std::memcpy(&bits, &asFloat, sizeof(bits));
    writeU32(out, bits);

    out.append(record.filePath.data(), pathLen);
  }

  return out;
}

JournalCodec::DecodeStatus JournalCodec::decode(const char* data, size_t size,
                                                std::vector<Record>& out) {
  out.clear();
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data);

  if (size < kHeaderSize) return DecodeStatus::TooShort;
  if (std::memcmp(bytes, kMagic, sizeof(kMagic)) != 0) return DecodeStatus::BadMagic;
  if (bytes[4] != kVersion) return DecodeStatus::UnsupportedVersion;

  size_t offset = kHeaderSize;
  const uint16_t count = readU16(bytes + offset);
  offset += 2;

  out.reserve(count);
  for (uint16_t i = 0; i < count; ++i) {
    // Need the fixed part before the path length can even be trusted.
    if (offset + kRecordOverhead > size) return DecodeStatus::Truncated;

    const uint16_t pathLen = readU16(bytes + offset);
    offset += 2;
    offset += 1;  // flags
    const int64_t updatedAt = readI64(bytes + offset);
    offset += 8;
    const uint32_t bits = readU32(bytes + offset);
    offset += 4;

    if (offset + pathLen > size) return DecodeStatus::Truncated;

    float asFloat = 0.0f;
    std::memcpy(&asFloat, &bits, sizeof(asFloat));

    // A journal on the SD card can be corrupted by a bad write, a full card, or a
    // power loss mid-save, and the percentage is stored as raw float bits. Without
    // this check the decoder would hand back NaN, infinity, or a value far outside
    // 0..1, which the caller then writes into a book's progress file - where it
    // becomes a position the reader cannot render and the phone cannot merge.
    //
    // Rejecting the whole file rather than skipping the record is deliberate: a
    // journal with one bad entry is not trustworthy about the others either, and the
    // caller already knows how to recover from a rejected journal (it starts fresh
    // and the next sync rebuilds it from the books).
    //
    // tests/host/test_fuzz.cpp found this by flipping each byte of a real journal and
    // checking what the decoder accepted.
    if (!(asFloat >= 0.0f && asFloat <= 1.0f)) {
      // Written this way rather than isfinite() plus two comparisons because NaN
      // fails every comparison, so the single expression covers NaN, infinities and
      // out-of-range values without <cmath>.
      return DecodeStatus::Corrupt;
    }

    Record record;
    record.filePath.assign(reinterpret_cast<const char*>(bytes) + offset, pathLen);
    record.updatedAt = updatedAt;
    record.percentage = static_cast<double>(asFloat);
    offset += pathLen;
    out.push_back(std::move(record));
  }

  return DecodeStatus::Ok;
}

const char* JournalCodec::statusName(DecodeStatus status) {
  switch (status) {
    case DecodeStatus::Ok: return "ok";
    case DecodeStatus::TooShort: return "too short";
    case DecodeStatus::BadMagic: return "bad magic";
    case DecodeStatus::UnsupportedVersion: return "unsupported version";
    case DecodeStatus::Corrupt: return "corrupt";
    case DecodeStatus::Truncated: return "truncated";
  }
  return "unknown";
}

}  // namespace anx
