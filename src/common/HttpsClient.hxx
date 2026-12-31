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

#ifndef HTTPS_CLIENT_HXX
#define HTTPS_CLIENT_HXX

#include "bspf.hxx"

/**
  This class provides an interface for making simple HTTPS requests.  Each
  port uses whatever its system provides, so Stella needs no TLS library of
  its own.  A port without an implementation gets this class, which does
  nothing.

  @author  Stephen Anthony
*/
class HttpsClient
{
  public:
    HttpsClient() = default;
    virtual ~HttpsClient() = default;

    /**
      Can this system make HTTPS requests?  Call from the main thread before
      the first get().
    */
    virtual bool isSupported() const { return false; }

    /**
      Fetch a URL, blocking until it completes or times out.  Certificates
      are always verified.  Can be called from any thread.

      @param url  The URL to fetch

      @return  The body of a successful (200) reply, else an empty string
    */
    virtual string get(const string& url) const { return {}; }

  private:
    // Following constructors and assignment operators not supported
    HttpsClient(const HttpsClient&) = delete;
    HttpsClient(HttpsClient&&) = delete;
    HttpsClient& operator=(const HttpsClient&) = delete;
    HttpsClient& operator=(HttpsClient&&) = delete;
};

#endif  // HTTPS_CLIENT_HXX
