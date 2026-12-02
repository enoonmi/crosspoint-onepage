#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace anx {

/**
 * Largest `getcontentlength` this parser will accept.
 *
 * 512MB. No EPUB comes close, and OnePage has 2MB of PSRAM, so anything larger could
 * not be opened even if it existed. The bound has two jobs:
 *
 *   - it is checked *before* multiplying, so a 25-digit string cannot invoke signed
 *     overflow - which is undefined behaviour in C++, not a wrapped number
 *   - it stops a merely large value reaching buildSyncPlan, where it would be compared
 *     against the local file size and make the book re-download every sync, or never
 *     update again
 *
 * A rejected length falls back to 0, the parser's existing "unknown" signal, which the
 * planner already treats as "no comparison possible".
 */
constexpr int64_t kMaxPlausibleContentLength = 512LL * 1024 * 1024;

/** One entry from a WebDAV multistatus response. */
struct PropfindEntry {
  /** Path as returned by the server, e.g. "/remote.php/dav/files/u/anx/data/file/" */
  std::string href;
  /** Last segment of `href` after percent-decoding, e.g. "abc123.epub". */
  std::string name;
  /** True when <D:resourcetype> contains <D:collection/>. */
  bool isCollection = false;
  /** Size in bytes from <D:getcontentlength>; 0 when absent. */
  int64_t contentLength = 0;
  /** Parsed <D:getlastmodified> as a Unix timestamp; 0 when absent/unparseable. */
  int64_t lastModified = 0;
  /** True when <D:getlastmodified> was present and parsed successfully. */
  bool hasLastModified = false;
};

/**
 * Parser for the `207 Multi-Status` XML body returned by WebDAV PROPFIND.
 *
 * Design notes
 * ------------
 * The firmware already vendors expat (`lib/expat`) and uses it for EPUB OPF,
 * but PROPFIND bodies are small and flat, and this module must stay host
 * testable. A hand-written scanner over the response is used instead: it is a
 * few hundred bytes of code, has no allocation surprises, and lets us be
 * deliberately lenient about the things servers disagree on.
 *
 * Things real servers do that this parser tolerates:
 *   - Namespace prefixes are arbitrary: `D:`, `d:`, `lp1:`, or none at all.
 *   - Elements may be self-closing (`<D:getcontentlength/>`).
 *   - `getlastmodified` may be GMT, UTC, or a numeric offset.
 *   - The first entry is usually the collection itself (Depth: 1); callers
 *     filter it out via `isCollection` rather than the parser guessing.
 */
class PropfindParser {
 public:
  /**
   * Parse a multistatus body.
   *
   * Returns false when the document is not a multistatus at all (no
   * `<multistatus>` element, or no closable root), so the caller can
   * distinguish "the server sent something else" from "the folder is empty".
   *
   * Entry names longer than the last href segment, or entries with no name
   * after decoding, are skipped.
   */
  static bool parse(const char* xml, size_t length, std::vector<PropfindEntry>& out);
  static bool parse(const std::string& xml, std::vector<PropfindEntry>& out) {
    return parse(xml.data(), xml.size(), out);
  }

  /** Percent-decode an href. Slashes are left alone unless `decodeSlashes`. */
  static std::string percentDecode(const std::string& in, bool decodeSlashes = false);

  /** Last path segment of an href, percent-decoded. */
  static std::string lastSegment(const std::string& href);
};

}  // namespace anx
