#pragma once

#include <cstdint>

namespace anx {

/**
 * Classify an HTTP status code from a WebDAV request.
 *
 * Why this is separate from AnxWebDavClient
 * -----------------------------------------
 * The client makes four kinds of request and each one was deciding on its own what
 * counts as success:
 *
 *   PROPFIND           207 (multistatus) or 200
 *   GET (a book)       200
 *   GET (progress)     200
 *   PUT (progress)     200, 201 or 204
 *
 * Those differences are real - they come from WebDAV, not from carelessness - but the
 * *failure* mapping was copy-pasted four times, and the copies had drifted. Bringing
 * the decision here means the differences are stated once, side by side, where they
 * can be seen and tested; a fifth operation added later cannot quietly invent a fifth
 * interpretation of 401.
 *
 * The client keeps the transport work; this keeps the judgement.
 */
class WebDavStatus {
 public:
  /** What a request's outcome means to the sync. */
  enum class Outcome {
    /** A status this operation treats as success. */
    Success,
    /** 401 or 403 - the server rejected the credentials. */
    AuthFailed,
    /** 404 - the path does not exist. For GET progress this is a normal first run. */
    NotFound,
    /** Any other status: the server answered, but not usefully. */
    ServerError,
  };

  /**
   * The request kinds whose success codes differ.
   *
   * Named for the operation rather than numbered so a call site reads as what it is.
   */
  enum class Operation {
    /** PROPFIND listing a collection: 207 multistatus, or 200 from lax servers. */
    List,
    /** GET of a file body: only 200 carries one. */
    GetFile,
    /** PUT of the progress document: 200, 201 Created, or 204 No Content. */
    PutFile,
  };

  /**
   * Classify `status` for `operation`.
   *
   * A status of 0 means no response was received at all (the request never opened,
   * or the transport failed). That is not a server error - it is a network problem,
   * and the caller reports it separately, so this returns ServerError and the caller
   * is expected to have checked the transport first.
   */
  static Outcome classify(Operation operation, int status);

  /** True when `status` is a success code for `operation`. */
  static bool isSuccess(Operation operation, int status);

 private:
  WebDavStatus() = delete;
};

}  // namespace anx
