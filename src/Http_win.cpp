// license:GPLv3+
#include "Http.h"
#include <memory>
#include <stdexcept>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

namespace ScoreTracker {
namespace {
struct CloseRequest { void operator()(void* handle) const { WinHttpCloseHandle(handle); } };
using Handle = std::unique_ptr<void, CloseRequest>;
void Check(bool good) { if (!good) throw std::runtime_error("No connection"); }
// Without a key it is a GET.
HttpResponse Send(const std::string& url, const std::string& key, const std::string& body, const std::string& type) {
   const std::wstring address(url.begin(), url.end()); // Always ASCII.
   URL_COMPONENTS parts{};
   parts.dwStructSize = sizeof(parts);
   parts.dwHostNameLength = parts.dwUrlPathLength = DWORD(-1);
   Check(WinHttpCrackUrl(address.c_str(), 0, 0, &parts));
   const std::wstring host(parts.lpszHostName, parts.dwHostNameLength), path(parts.lpszUrlPath, parts.dwUrlPathLength);
   Handle session(WinHttpOpen(L"ScoreTracker", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
   Check(bool(session));
   WinHttpSetTimeouts(session.get(), 4000, 4000, 8000, 8000);
   Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
   Check(bool(connection));
   Handle request(WinHttpOpenRequest(connection.get(), key.empty() ? L"GET" : L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
   Check(bool(request));
   const std::wstring headers = key.empty() ? L"" : L"Content-Type: " + std::wstring(type.begin(), type.end())
      + L"\r\nAuthorization: Bearer " + std::wstring(key.begin(), key.end());
   Check(WinHttpSendRequest(request.get(), headers.c_str(), DWORD(-1), const_cast<char*>(body.data()), DWORD(body.size()), DWORD(body.size()), 0));
   Check(WinHttpReceiveResponse(request.get(), nullptr));
   DWORD status = 0, size = sizeof(status);
   Check(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
      &status, &size, WINHTTP_NO_HEADER_INDEX));
   HttpResponse response {int(status), {}};
   char buffer[4096];
   for (DWORD read = 0;;) {
      Check(WinHttpReadData(request.get(), buffer, sizeof(buffer), &read));
      if (!read) return response;
      response.body.append(buffer, read);
   }
}
}
HttpResponse HttpGet(const std::string& url) { return Send(url, {}, {}, {}); }
HttpResponse HttpPost(const std::string& url, const std::string& key, const std::string& body, const std::string& type) { return Send(url, key, body, type); }
}
