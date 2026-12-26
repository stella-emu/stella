//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2026 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include <chrono>

#include "Windows.hxx"
#include <winhttp.h>

#include "HttpsClientWINDOWS.hxx"

#pragma comment(lib, "winhttp.lib")

namespace {
  // The first applies to each step of a request, the second to reading the reply
  constexpr int STEP_TIMEOUT_MSEC = 5000;
  constexpr std::chrono::seconds READ_TIMEOUT{10};
  constexpr size_t MAX_REPLY_SIZE = 1024_KB;

  struct HandleCloser {
    void operator()(HINTERNET handle) const { WinHttpCloseHandle(handle); }
  };
  using Handle = std::unique_ptr<void, HandleCloser>;
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string HttpsClientWINDOWS::get(const string& url) const
{
  // Our URLs are plain ASCII, so each character can be widened as is
  const std::wstring wideUrl(url.begin(), url.end());

  // A length of -1 asks for a pointer into the URL itself
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  parts.dwHostNameLength = parts.dwUrlPathLength = static_cast<DWORD>(-1);
  if(!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
    return {};
  const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);

  const Handle session(WinHttpOpen(L"Stella", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
  if(!session || !WinHttpSetTimeouts(session.get(), STEP_TIMEOUT_MSEC,
      STEP_TIMEOUT_MSEC, STEP_TIMEOUT_MSEC, STEP_TIMEOUT_MSEC))
    return {};

  const Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
  if(!connection)
    return {};

  const Handle request(WinHttpOpenRequest(connection.get(), L"GET", parts.lpszUrlPath,
      nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
  if(!request ||
     !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                         WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
     !WinHttpReceiveResponse(request.get(), nullptr))
    return {};

  DWORD status = 0, statusSize = sizeof(status);
  if(!WinHttpQueryHeaders(request.get(),
      WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
      WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) ||
     status != 200)
    return {};

  string body;
  std::array<char, 8_KB> buffer;
  const auto deadline = std::chrono::steady_clock::now() + READ_TIMEOUT;
  for(;;)
  {
    DWORD bytes = 0;
    if(!WinHttpReadData(request.get(), buffer.data(),
                        static_cast<DWORD>(buffer.size()), &bytes))
      return {};
    if(bytes == 0)  // the reply is complete
      return body;

    body.append(buffer.data(), bytes);
    if(body.size() > MAX_REPLY_SIZE || std::chrono::steady_clock::now() > deadline)
      return {};
  }
}
