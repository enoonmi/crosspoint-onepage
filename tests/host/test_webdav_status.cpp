#include "AnxWebDavStatus.h"
#include "test_harness.h"

// HTTP status classification for the WebDAV client.
//
// Why this suite exists
// ---------------------
// The client makes four kinds of request and each decided independently what counted
// as success. The differences are legitimate - PROPFIND answers 207, PUT answers
// 201/204, a file GET answers 200 - but the failure mapping was copy-pasted four
// times, so the interesting question is not "does 401 mean auth failure" (obviously)
// but "are the four operations still telling them apart correctly, and does a status
// nobody thought about land somewhere safe".
using anx::WebDavStatus;
using Op = anx::WebDavStatus::Operation;
using Outcome = anx::WebDavStatus::Outcome;

namespace {

void testListAcceptsMultiStatus() {
  anxtest::beginSuite("WebDavStatus: PROPFIND listing");

  // 207 is the correct answer to PROPFIND. Getting this wrong would make every
  // listing look like a server error.
  ANX_CHECK(WebDavStatus::isSuccess(Op::List, 207));
  // 200 is accepted because some proxies and NAS boxes rewrite the response; the
  // body is parsed either way, so accepting it is safe.
  ANX_CHECK(WebDavStatus::isSuccess(Op::List, 200));

  // A listing has no meaningful "created" or "no content" answer.
  ANX_CHECK(!WebDavStatus::isSuccess(Op::List, 201));
  ANX_CHECK(!WebDavStatus::isSuccess(Op::List, 204));

  anxtest::endSuite("WebDavStatus: PROPFIND listing");
}

void testGetFileAcceptsOnly200() {
  anxtest::beginSuite("WebDavStatus: file GET");

  ANX_CHECK(WebDavStatus::isSuccess(Op::GetFile, 200));

  // 206 Partial Content is the important rejection: the client asks for the whole
  // file, and a partial body renamed into place would be a truncated book that the
  // reader then fails to parse.
  ANX_CHECK_MSG(!WebDavStatus::isSuccess(Op::GetFile, 206),
                "206 must not be treated as a complete download");

  // 204 has no body at all, so it cannot be a successful file fetch.
  ANX_CHECK(!WebDavStatus::isSuccess(Op::GetFile, 204));
  ANX_CHECK(!WebDavStatus::isSuccess(Op::GetFile, 201));
  ANX_CHECK(!WebDavStatus::isSuccess(Op::GetFile, 207));

  anxtest::endSuite("WebDavStatus: file GET");
}

void testPutAcceptsCreatedAndNoContent() {
  anxtest::beginSuite("WebDavStatus: progress PUT");

  // WebDAV servers answer a PUT with 201 when the document was created, 204 when it
  // was replaced, and some with a plain 200.
  ANX_CHECK(WebDavStatus::isSuccess(Op::PutFile, 200));
  ANX_CHECK(WebDavStatus::isSuccess(Op::PutFile, 201));
  ANX_CHECK(WebDavStatus::isSuccess(Op::PutFile, 204));

  // A PUT never answers with a body, so 207 and 206 are not success here.
  ANX_CHECK(!WebDavStatus::isSuccess(Op::PutFile, 207));
  ANX_CHECK(!WebDavStatus::isSuccess(Op::PutFile, 206));

  anxtest::endSuite("WebDavStatus: progress PUT");
}

void testFailureMappingIsCommonToAllOperations() {
  anxtest::beginSuite("WebDavStatus: failures");

  const Op operations[] = {Op::List, Op::GetFile, Op::PutFile};
  for (Op op : operations) {
    // 401 and 403 mean the same thing everywhere: the request never had a chance.
    ANX_CHECK(WebDavStatus::classify(op, 401) == Outcome::AuthFailed);
    ANX_CHECK(WebDavStatus::classify(op, 403) == Outcome::AuthFailed);
    // 404 is "not found" for every operation; the caller decides whether that is
    // normal (a missing progress document on a first sync) or a problem.
    ANX_CHECK(WebDavStatus::classify(op, 404) == Outcome::NotFound);
  }

  anxtest::endSuite("WebDavStatus: failures");
}

void testUnexpectedStatusesLandInServerError() {
  anxtest::beginSuite("WebDavStatus: unexpected statuses");

  const Op operations[] = {Op::List, Op::GetFile, Op::PutFile};
  // Statuses nobody explicitly handled must not fall through to success. This is the
  // assertion that protects a fifth operation added later: whatever it does, an
  // unknown status is a server error, not a silent pass.
  const int unexpected[] = {0, 100, 301, 302, 400, 405, 409, 429, 500, 502, 503, 507};

  for (Op op : operations) {
    for (int status : unexpected) {
      ANX_CHECK_MSG(WebDavStatus::classify(op, status) == Outcome::ServerError, "status not server error");
    }
  }

  anxtest::endSuite("WebDavStatus: unexpected statuses");
}

void testSuccessCodesAreOperationSpecific() {
  anxtest::beginSuite("WebDavStatus: 207 across operations");

  // The same status means different things depending on the request, which is
  // exactly why the operation is a parameter. 207 is success for a listing and a
  // server error for a file GET.
  ANX_CHECK(WebDavStatus::classify(Op::List, 207) == Outcome::Success);
  ANX_CHECK(WebDavStatus::classify(Op::GetFile, 207) == Outcome::ServerError);
  ANX_CHECK(WebDavStatus::classify(Op::PutFile, 207) == Outcome::ServerError);

  // And 201 is success for a PUT only.
  ANX_CHECK(WebDavStatus::classify(Op::PutFile, 201) == Outcome::Success);
  ANX_CHECK(WebDavStatus::classify(Op::GetFile, 201) == Outcome::ServerError);
  ANX_CHECK(WebDavStatus::classify(Op::List, 201) == Outcome::ServerError);

  anxtest::endSuite("WebDavStatus: 207 across operations");
}

void testNoResponseIsNotSuccess() {
  anxtest::beginSuite("WebDavStatus: no response");

  // 0 is what lastHttpCode holds before a request or when one never opened. It must
  // never read as success - that would turn a transport failure into "sync done".
  const Op operations[] = {Op::List, Op::GetFile, Op::PutFile};
  for (Op op : operations) {
    ANX_CHECK(!WebDavStatus::isSuccess(op, 0));
    ANX_CHECK(WebDavStatus::classify(op, 0) == Outcome::ServerError);
  }

  anxtest::endSuite("WebDavStatus: no response");
}

}  // namespace

void runWebDavStatusTests() {
  testListAcceptsMultiStatus();
  testGetFileAcceptsOnly200();
  testPutAcceptsCreatedAndNoContent();
  testFailureMappingIsCommonToAllOperations();
  testUnexpectedStatusesLandInServerError();
  testSuccessCodesAreOperationSpecific();
  testNoResponseIsNotSuccess();
}
