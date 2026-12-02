#include <string>

#include "AnxCredentialUrl.h"
#include "test_harness.h"

// Base-URL normalisation for the WebDAV client.
//
// Every rule here exists because of a real way a URL gets entered wrong, and each
// mistake is silent: the sync simply 404s, and the user sees "sync failed" with no
// hint that the problem is one character in a settings field.
//
// The rules were previously inline in AnxCredentialStore::setBaseUrl(), which needs
// HalStorage and therefore cannot run on the host, so none of this had a test.
using anx::CredentialUrl;

namespace {

void testTrimsSurroundingWhitespace() {
  anxtest::beginSuite("CredentialUrl: whitespace");

  // A pasted URL routinely carries a trailing newline or space. Left in, it becomes
  // part of the request path and every sync 404s.
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("  https://host/dav  "));
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("https://host/dav\n"));
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("\t https://host/dav\r\n"));
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("https://host/dav\t"));

  // Interior whitespace is NOT touched: a URL with a space inside is genuinely
  // broken, and silently repairing it would hide that.
  ANX_CHECK_EQ_STR("https://ho st/dav", CredentialUrl::normalize("https://ho st/dav"));

  // All-whitespace input normalises to empty rather than to whitespace.
  ANX_CHECK_EQ_STR("", CredentialUrl::normalize("   \t\r\n "));
  ANX_CHECK_EQ_STR("", CredentialUrl::normalize(""));

  anxtest::endSuite("CredentialUrl: whitespace");
}

void testDropsTrailingSlashes() {
  anxtest::beginSuite("CredentialUrl: trailing slashes");

  // A trailing slash would produce "//anx/data/file/" once the request path is
  // appended, which some servers 404 and others treat as a different resource.
  ANX_CHECK_EQ_STR("https://host", CredentialUrl::normalize("https://host/"));
  ANX_CHECK_EQ_STR("https://host", CredentialUrl::normalize("https://host///"));
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("https://host/dav/"));

  // A bare scheme keeps its slashes: they are part of the scheme, not a path end.
  ANX_CHECK_EQ_STR("https:", CredentialUrl::normalize("https://"));
  ANX_CHECK_EQ_STR("https:", CredentialUrl::normalize("https:///"));

  anxtest::endSuite("CredentialUrl: trailing slashes");
}

void testDropsTrailingAnxSegment() {
  anxtest::beginSuite("CredentialUrl: /anx suffix");

  // Anx Reader's settings ask for the writable directory and create "anx/" under it.
  // People also paste the sync folder itself; left in place every request goes to
  // ".../anx/anx/data/file/" and 404s on every sync.
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("https://host/dav/anx"));
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("https://host/dav/anx/"));
  ANX_CHECK_EQ_STR("https://host", CredentialUrl::normalize("https://host/anx"));

  // Only the exact final segment is removed. A path that merely contains "anx" is a
  // legitimate server path and must survive.
  ANX_CHECK_EQ_STR("https://host/anxdata", CredentialUrl::normalize("https://host/anxdata"));
  ANX_CHECK_EQ_STR("https://host/my-anx", CredentialUrl::normalize("https://host/my-anx"));
  ANX_CHECK_EQ_STR("https://host/anx/dav", CredentialUrl::normalize("https://host/anx/dav"));

  // A bare "https://anx" keeps its host. Here "anx" IS the authority, not a path
  // segment, and erasing it would leave "https:" which is not a URL at all. The
  // original `size() > suffix.size()` guard got this wrong - 11 > 4 - which is how
  // writing this test found the bug.
  ANX_CHECK_EQ_STR("https://anx", CredentialUrl::normalize("https://anx"));

  anxtest::endSuite("CredentialUrl: /anx suffix");
}

void testCombinedRulesAndIdempotence() {
  anxtest::beginSuite("CredentialUrl: combined rules");

  // The order matters: "host/anx/" must lose the slash before the segment is seen.
  ANX_CHECK_EQ_STR("https://host/dav", CredentialUrl::normalize("  https://host/dav/anx/  \n"));

  // setBaseUrl() may run on every settings save, so normalising twice must not
  // change the result. If it did, a URL would drift on repeated saves.
  const char* inputs[] = {
      "",
      "https://host",
      "https://host/dav",
      "https://host/dav/anx",
      "https://host/dav/anx///",
      "https://anx",
      "http://192.168.1.5:8080/dav",
      "https://host/dav//anx//",
  };
  for (const char* input : inputs) {
    const std::string once = CredentialUrl::normalize(input);
    const std::string twice = CredentialUrl::normalize(once);
    ANX_CHECK_MSG(once == twice, input);
  }

  anxtest::endSuite("CredentialUrl: combined rules");
}

void testUsabilityCheck() {
  anxtest::beginSuite("CredentialUrl: usability");

  const std::string normalized = CredentialUrl::normalize("https://host/dav/anx/");
  ANX_CHECK(CredentialUrl::isUsable(normalized));
  ANX_CHECK(CredentialUrl::isUsable("http://host"));
  ANX_CHECK(CredentialUrl::isUsable("https://192.168.1.5:8080/dav"));

  // A scheme with no host is the case a user hits when they paste only the prefix.
  ANX_CHECK(!CredentialUrl::isUsable(""));
  ANX_CHECK(!CredentialUrl::isUsable("https:"));
  ANX_CHECK(!CredentialUrl::isUsable("http:"));
  ANX_CHECK(!CredentialUrl::isUsable("https"));

  // Scheme must be http or https. Anything else would reach esp_http_client and fail
  // in a way that reads like a network problem rather than a bad setting.
  ANX_CHECK(!CredentialUrl::isUsable("ftp://host"));
  ANX_CHECK(!CredentialUrl::isUsable("host/dav"));
  ANX_CHECK(!CredentialUrl::isUsable("//host/dav"));

  // Case matters: the scheme is compared literally, which matches how the client
  // builds its URL. "HTTPS://" is not silently accepted.
  ANX_CHECK(!CredentialUrl::isUsable("HTTPS://host"));

  anxtest::endSuite("CredentialUrl: usability");
}

void testNormalizeThenUsableIsTheRealFlow() {
  anxtest::beginSuite("CredentialUrl: the settings-screen flow");

  // What setBaseUrl() does: normalise, then later isConfigured() asks usable().
  struct Case {
    const char* input;
    bool expectedUsable;
  };
  const Case cases[] = {
      {"  https://cloud.example.com/dav/anx/ ", true},
      {"https://cloud.example.com/dav", true},
      {"http://192.168.1.5/", true},
      {"", false},
      {"   ", false},
      {"https://", false},
      {"ftp://host", false},
      {"cloud.example.com", false},
  };

  for (const Case& c : cases) {
    const std::string normalized = CredentialUrl::normalize(c.input);
    ANX_CHECK_MSG(CredentialUrl::isUsable(normalized) == c.expectedUsable, c.input);
  }

  anxtest::endSuite("CredentialUrl: the settings-screen flow");
}

}  // namespace

void runCredentialUrlTests() {
  testTrimsSurroundingWhitespace();
  testDropsTrailingSlashes();
  testDropsTrailingAnxSegment();
  testCombinedRulesAndIdempotence();
  testUsabilityCheck();
  testNormalizeThenUsableIsTheRealFlow();
}
