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
  Minimal HTTPS client, implemented in src/os with whatever the platform
  itself provides, so Stella needs no TLS library of its own.

  @author  Stephen Anthony
*/
namespace HttpsClient
{
  /**
    Can this system make HTTPS requests?  Call from the main thread before
    the first get().
  */
  bool isSupported();

  /**
    Fetch a URL, blocking until it completes or times out.  Certificates are
    always verified.

    @param url  The URL to fetch

    @return  The body of a successful (200) reply, else an empty string
  */
  string get(const string& url);
}  // namespace HttpsClient

#endif  // HTTPS_CLIENT_HXX
