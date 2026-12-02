#include "AnxWebDavStatus.h"

namespace anx {

bool WebDavStatus::isSuccess(Operation operation, int status) {
  switch (operation) {
    case Operation::List:
      // 207 is the correct WebDAV answer to PROPFIND. 200 is accepted because some
      // proxies and a few NAS boxes rewrite the response; treating it as success is
      // safe since the body is parsed either way.
      return status == 207 || status == 200;
    case Operation::GetFile:
      // Only 200 carries a body. 206 Partial Content is deliberately NOT accepted:
      // the client asks for the whole file and a partial response renamed into place
      // would be a truncated book.
      return status == 200;
    case Operation::PutFile:
      // 201 Created when the document did not exist, 204 No Content when the server
      // took it. 200 as well: some servers answer a plain PUT with it.
      return status == 200 || status == 201 || status == 204;
  }
  return false;
}

WebDavStatus::Outcome WebDavStatus::classify(Operation operation, int status) {
  if (isSuccess(operation, status)) return Outcome::Success;

  // Auth is checked before the operation-specific codes because it means the same
  // thing everywhere: the request never had a chance to do anything.
  if (status == 401 || status == 403) return Outcome::AuthFailed;
  if (status == 404) return Outcome::NotFound;

  return Outcome::ServerError;
}

}  // namespace anx
