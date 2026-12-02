#include "AnxCredentialUrl.h"

#include <cstring>

namespace anx {

constexpr const char* CredentialUrl::kHttp;
constexpr const char* CredentialUrl::kHttps;
constexpr const char* CredentialUrl::kAnxSegment;

bool CredentialUrl::isTrimSpace(char c) {
  // Exactly the four kinds a paste adds. Other bytes - including non-breaking space,
  // which is multi-byte UTF-8 - are left alone: silently rewriting them would hide a
  // genuinely wrong URL behind a "worked on my machine" report.
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string CredentialUrl::normalize(const std::string& url) {
  // Trim both ends. A pasted URL routinely carries a trailing newline.
  size_t begin = 0;
  while (begin < url.size() && isTrimSpace(url[begin])) ++begin;
  size_t end = url.size();
  while (end > begin && isTrimSpace(url[end - 1])) --end;

  std::string normalized = url.substr(begin, end - begin);

  // Drop trailing slashes before looking for the "/anx" segment: "host/anx/" can
  // only be recognised once its slash is gone.
  while (!normalized.empty() && normalized.back() == '/') normalized.pop_back();

  // Drop a trailing "/anx". Anx Reader's settings hint asks for the writable
  // directory and creates `anx/` underneath, but people paste the sync folder
  // itself. Left in place, every request would go to `.../anx/anx/data/file/`.
  //
  // Only when it is really a path segment. For "https://anx" the "/anx" is part of
  // the authority - the host is literally "anx" - and erasing it leaves "https:",
  // which is not a URL. So the segment has to be preceded by something more than the
  // scheme. Comparing against the scheme length is what distinguishes the two cases;
  // a plain `size() > suffix.size()` test does not, and that was the original bug.
  const size_t suffixLen = std::strlen(kAnxSegment);
  if (normalized.size() > suffixLen &&
      normalized.compare(normalized.size() - suffixLen, suffixLen, kAnxSegment) == 0) {
    const size_t suffixStart = normalized.size() - suffixLen;
    const size_t schemeLen =
        (normalized.rfind(kHttps, 0) == 0) ? std::strlen(kHttps) : std::strlen(kHttp);
    if (suffixStart > schemeLen) {
      normalized.erase(suffixStart);
      // The erase can expose a trailing slash if the input was "host//anx"; trim
      // again so the result stays idempotent.
      while (!normalized.empty() && normalized.back() == '/') normalized.pop_back();
    }
  }

  return normalized;
}

bool CredentialUrl::isUsable(const std::string& url) {
  if (url.empty()) return false;

  const bool http = url.rfind(kHttp, 0) == 0;
  const bool https = url.rfind(kHttps, 0) == 0;
  if (!http && !https) return false;

  // "https://" with no host is not usable. Anything beyond the scheme counts: this
  // is deliberately shallow, see the header.
  const size_t schemeLen = https ? std::strlen(kHttps) : std::strlen(kHttp);
  return url.size() > schemeLen;
}

}  // namespace anx
