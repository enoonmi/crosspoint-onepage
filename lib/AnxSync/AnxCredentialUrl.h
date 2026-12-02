#pragma once

#include <string>

namespace anx {

/**
 * Normalisation and validation for the WebDAV base URL.
 *
 * Why this is separate
 * --------------------
 * A user pastes a URL into the settings screen and every subsequent request path is
 * built from it. The rules are small but each one exists because of a real way people
 * get it wrong:
 *
 *   - a trailing space or newline arrives with almost every pasted URL
 *   - a trailing slash would produce `//anx/data/file/`
 *   - pasting the sync folder itself rather than its parent would produce
 *     `anx/anx/data/file/` and 404 on every sync
 *
 * None of that needs a filesystem or a network, so it lives here as pure string work
 * and is covered by `tests/host/test_credential_url.cpp`. AnxCredentialStore, which
 * needs HalStorage, keeps only the persistence.
 */
class CredentialUrl {
 public:
  /** Scheme prefix for plain and TLS WebDAV. */
  static constexpr const char* kHttp = "http://";
  static constexpr const char* kHttps = "https://";

  /**
   * The path segment Anx Reader creates under the writable directory it asks for.
   * A base URL that already ends in it is pasted one level too deep.
   */
  static constexpr const char* kAnxSegment = "/anx";

  /**
   * Normalise a user-entered base URL.
   *
   * Strips surrounding whitespace, then every trailing '/', then a trailing "/anx".
   * The order matters: "https://host/anx/" has to lose the slash before the segment
   * can be recognised.
   *
   * Idempotent - normalising an already-normalised URL changes nothing, which the
   * tests assert because setBaseUrl() may be called on every settings save.
   */
  static std::string normalize(const std::string& url);

  /**
   * True when `url` (already normalised) can actually be used: an http(s) scheme
   * followed by something that is not empty.
   *
   * Deliberately shallow. It does not parse the host or reject spaces inside the
   * URL - the first request will fail with a clear error if the server is wrong, and
   * guessing at validity here would reject URLs that do work.
   */
  static bool isUsable(const std::string& url);

  /** True when every character is one of the four whitespace kinds a paste adds. */
  static bool isTrimSpace(char c);

 private:
  CredentialUrl() = delete;
};

}  // namespace anx
