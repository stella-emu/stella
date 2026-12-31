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

#ifndef HTTPS_CLIENT_UNIX_HXX
#define HTTPS_CLIENT_UNIX_HXX

#include "HttpsClient.hxx"

/**
  Implement HTTPS requests under UNIX, using the system's libcurl.  It is
  loaded at runtime, so Stella also runs on systems without it.

  @author  Stephen Anthony
*/
class HttpsClientUNIX : public HttpsClient
{
  public:
    HttpsClientUNIX() = default;
    ~HttpsClientUNIX() override = default;

    /** Was a usable libcurl found? */
    bool isSupported() const override;

    string get(const string& url) const override;

  private:
    // Following constructors and assignment operators not supported
    HttpsClientUNIX(const HttpsClientUNIX&) = delete;
    HttpsClientUNIX(HttpsClientUNIX&&) = delete;
    HttpsClientUNIX& operator=(const HttpsClientUNIX&) = delete;
    HttpsClientUNIX& operator=(HttpsClientUNIX&&) = delete;
};

#endif  // HTTPS_CLIENT_UNIX_HXX
