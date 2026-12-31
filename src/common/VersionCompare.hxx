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

#ifndef VERSION_COMPARE_HXX
#define VERSION_COMPARE_HXX

#include "bspf.hxx"

/**
  Is one Stella version newer than another?  Each part is compared as a
  number, and a suffixed version (8.0_pre) is older than the same one
  without (8.0).

  @param version  The version to test
  @param current  The version to compare against
*/
inline bool isNewerVersion(string_view version, string_view current)
{
  const auto parse = [](string_view v) {
    const size_t suffix = v.find('_');
    std::array<int, 4> parts{};
    size_t i = 0;
    for(const auto part: v.substr(0, suffix) | std::views::split('.'))
      if(i < parts.size())
        std::from_chars(part.data(), part.data() + part.size(), parts[i++]);

    return std::pair{parts, suffix == string_view::npos};
  };

  return parse(version) > parse(current);
}

#endif  // VERSION_COMPARE_HXX
