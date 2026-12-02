#include "AnxJournalCodec.h"

#include <algorithm>
#include <cstring>

namespace anx {

namespace {

uint16_t readU16(const uint8_t* data) {
  return static_cast<uint16_t>(data[0] | (data[1] << 8));
}

uint32_t readU32(const uint8_t* data) {
  return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
         (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

int64_t readI64(const uint8_t* data) {
  uint64_t bits = 0;
  for (int i = 0; i < 8; ++i) bits |= static_cast<uint64_t>(data[i]) << (8 * i);
  return static_cast<int64_t>(bits);
}

void appendU16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void appendU32(std::string& out, uint32_t value) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
}

void appendI64(std::string& out, int64_t value) {
  const uint64_t bits = static_cast<uint64_t>(value);
  for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((bits >> (8 * i)) & 0xFF));
}

}  // namespace

constexpr uint8_t JournalCodec::kMagic[4];

std::string JournalCodec::encode(const std::vector<Record>& records) {
  std::string blob;
  // Header + count, then the fixed record fields plus the average path.
  // Over-reserving slightly is far cheaper than reallocating: each growth copies
  // the whole blob and fragments the heap on the 380KB part.
  blob.reserve(kHeaderSize + 2 + records.size() * (kRecordOverhead + 32));

  blob.append(reinterpret_cast<const char*>(kMagic), sizeof(kMagic));
  blob.push_back(static_cast<char>(kVersion));
  appendU16(blob, static_cast<uint16_t>(records.size()));

  for (const Record& record : records) {
    const uint16_t pathLen = static_cast<uint16_t>(std::min(record.filePath.size(), kMaxPathLen));
    appendU16(blob, pathLen);
    blob.push_back(static_cast<char>(0));  // flags, reserved
    appendI64(blob, record.updatedAt);
    // A float is plenty: the value is quantised to a page on the way back in.
    const float asFloat = static_cast<float>(record.percentage);
    uint32_t bits = 0;
    std::memcpy(&bits, &asFloat, sizeof(bits));
    appendU32(blob, bits);
    blob.append(record.filePath.data(), pathLen);
  }

  return blob;
}

JournalCodec::DecodeStatus JournalCodec::decode(const char* data, size_t size,
                                                std::vector<Record>& out) {
  out.clear();
  if (data == nullptr || size < kHeaderSize + 2) return DecodeStatus::TooShort;

  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data);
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
    case DecodeStatus::Truncated: return "truncated";
  }
  return "unknown";
}

}  // namespace anx
