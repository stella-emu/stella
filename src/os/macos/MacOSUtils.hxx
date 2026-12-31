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

#ifndef MACOSUTILS_HXX
#define MACOSUTILS_HXX

#include <string>

namespace MacOSUtils
{
  // Returns ~/Library/Application Support, or empty string on failure
  std::string applicationSupportPath();

  // Returns ~/Desktop, or empty string on failure
  std::string desktopPath();

  // Stop macOS putting the given NSWindow into a fullscreen Space by itself
  // (green button, Ctrl-Cmd-F); fullscreen is then only entered by the app
  void disableNativeFullscreen(void* nsWindow);
}

#endif  // MACOSUTILS_HXX
