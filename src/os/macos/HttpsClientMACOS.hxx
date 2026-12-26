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

#ifndef HTTPS_CLIENT_MACOS_HXX
#define HTTPS_CLIENT_MACOS_HXX

#include "HttpsClient.hxx"

/**
  Implement HTTPS requests under macOS, using Apple's NSURLSession.

  @author  Stephen Anthony
*/
class HttpsClientMACOS : public HttpsClient
{
  public:
    HttpsClientMACOS() = default;
    ~HttpsClientMACOS() override = default;

    bool isSupported() const override { return true; }

    string get(const string& url) const override;

  private:
    // Following constructors and assignment operators not supported
    HttpsClientMACOS(const HttpsClientMACOS&) = delete;
    HttpsClientMACOS(HttpsClientMACOS&&) = delete;
    HttpsClientMACOS& operator=(const HttpsClientMACOS&) = delete;
    HttpsClientMACOS& operator=(HttpsClientMACOS&&) = delete;
};

#endif  // HTTPS_CLIENT_MACOS_HXX
