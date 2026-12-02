#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace anx {

/**
 * Encoding and decoding for `/.crosspoint/anx_progress.bin`.
 *
 * Why this is separate from AnxProgressStore
 * ------------------------------------------
 * The journal is a hand-rolled binary format: a magic, a version, a count, then
 * one length-prefixed record per book. Every part of it is easy to get subtly
 * wrong - a byte order, an off-by-one in the length check, a count that does not
 * match the records - and every such mistake produces a file that either fails to
 * load or, worse, loads with scrambled entries.
 *
 * AnxProgressStore needs HalStorage, so it cannot run on the host. Splitting the
 * codec out means the byte-level behaviour can be tested directly, which is what
 * `tests/host/test_journal_codec.cpp` does. The store keeps only the file I/O.
 *
 * Format (little-endian throughout)
 * ---------------------------------
 *   header:  'A' 'N' 'X' 'P'  version(1)  entryCount(u16)
 *   entry:   pathLen(u16)  flags(u8)  updatedAt(i64)  percentageAsFloatBits(u32)
 *            path(pathLen bytes, not NUL terminated)
 *
 * `flags` is reserved and written as 0; decoding ignores its value so a future
 * writer can use it without a format break.
 */
class JournalCodec {
 public:
  /** One book's last known position, as stored. */
  struct Record {
    std::string filePath;
    int64_t updatedAt = 0;
    double percentage = 0.0;
  };

  /** Format identity. A file with a different magic is not ours. */
  static constexpr uint8_t kMagic[4] = {'A', 'N', 'X', 'P'};
  static constexpr uint8_t kVersion = 1;
  /** magic + version. The count follows and is part of the header proper. */
  static constexpr size_t kHeaderSize = 5;
  /**
   * Longest path the encoder writes. A longer one is truncated; Anx Reader never
   * produces a book name anywhere near this.
   */
  static constexpr size_t kMaxPathLen = 255;
  /** Fixed bytes per record, excluding the path itself. */
  static constexpr size_t kRecordOverhead = 2 + 1 + 8 + 4;

  /**
   * The range a stored timestamp must fall in, inclusive.
   *
   * Zero is allowed: it is the "no timestamp known" sentinel, written when a position
   * is recorded before the clock has been set.
   *
   * The upper bound is 2100-01-01T00:00:00Z. Nothing a real device writes comes close,
   * and a value above it - or a negative one - is a corrupted record rather than a
   * position. Accepting one is worse than rejecting it: the timestamp decides which
   * side wins each merge, so a record stamped INT64_MAX wins every comparison forever
   * and its book can never be updated again, while one stamped negative loses forever.
   * Both present to the user as "sync silently does nothing".
   *
   * Exposed as constants rather than a helper function so AnxProgressJson can enforce
   * the same bounds without a cross-module call; the check itself lives in each
   * decoder, next to the cast it protects.
   */
  static constexpr int64_t kMinPlausibleTimestamp = 0;
  static constexpr int64_t kMaxPlausibleTimestamp = 4102444800LL;  // 2100-01-01T00:00:00Z

  /**
   * Serialise `records` into the journal byte layout.
   *
   * Deterministic: the same input always yields the same bytes, so a test can
   * assert exact output rather than round-tripping and hoping.
   */
  static std::string encode(const std::vector<Record>& records);

  /** Why a decode stopped, for logging and for tests. */
  enum class DecodeStatus {
    Ok,
    /** Empty input, or shorter than the 7-byte header. */
    TooShort,
    /** The first four bytes are not kMagic. */
    BadMagic,
    /** The version byte is not kVersion. */
    UnsupportedVersion,
    /**
     * A record's percentage is not a finite value in [0,1], or its timestamp is
     * outside the plausible range above.
     *
     * The percentage is stored as raw float bits, so a corrupted journal - a bad
     * write, a full card, a power loss - can decode to NaN, infinity or an absurd
     * value. Accepting it would put a position into a book's progress file that the
     * reader cannot render and the phone cannot merge. The timestamp has the same
     * problem from the other side: it decides which side wins each merge, so a
     * saturating value latches a book and a negative one dooms it.
     *
     * Rejecting the file is deliberate rather than skipping the record: if one entry
     * is untrustworthy the rest are too, and the caller already recovers from a
     * rejected journal by starting fresh - the next sync rebuilds it from the books.
     *
     * tests/host/test_fuzz.cpp found the percentage half by flipping every byte of a
     * real journal; test_timestamp_bounds.cpp pins the timestamp half.
     */
    Corrupt,
    /**
     * The file ended part-way through a record. Records decoded before that point
     * are still returned: a torn tail is what a power loss during save leaves, and
     * the earlier entries are still valid.
     */
    Truncated,
  };

  /**
   * Decode a journal.
   *
   * On `Truncated` the records that did fit are returned and `status` says why
   * parsing stopped. On the other failures `out` is empty.
   */
  static DecodeStatus decode(const char* data, size_t size, std::vector<Record>& out);

  /** Convenience overload for tests and callers holding a std::string. */
  static DecodeStatus decode(const std::string& blob, std::vector<Record>& out) {
    return decode(blob.data(), blob.size(), out);
  }

  /** Human-readable name for a status, for log lines. */
  static const char* statusName(DecodeStatus status);

 private:
  JournalCodec() = delete;
};

}  // namespace anx
