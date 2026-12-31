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

#include <gtest/gtest.h>

#include "VersionCompare.hxx"

namespace {

  TEST(VersionCompare, ComparesPartsAsNumbers) {
    EXPECT_TRUE(isNewerVersion("8.0", "7.0"));
    EXPECT_TRUE(isNewerVersion("8.1", "8.0"));
    EXPECT_TRUE(isNewerVersion("10.0", "9.0"));
    EXPECT_TRUE(isNewerVersion("8.0.10", "8.0.2"));
    EXPECT_FALSE(isNewerVersion("7.0", "8.0"));
    EXPECT_FALSE(isNewerVersion("9.0", "10.0"));
  }

  TEST(VersionCompare, HandlesPointReleases) {
    EXPECT_TRUE(isNewerVersion("8.0.1", "8.0"));
    EXPECT_FALSE(isNewerVersion("8.0", "8.0.1"));
    EXPECT_TRUE(isNewerVersion("8.1", "8.0.1"));
  }

  TEST(VersionCompare, SameVersionIsNotNewer) {
    EXPECT_FALSE(isNewerVersion("8.0", "8.0"));
    EXPECT_FALSE(isNewerVersion("8.0_pre", "8.0_pre"));
    EXPECT_FALSE(isNewerVersion("8.0", "8.0.0"));
  }

  TEST(VersionCompare, PreReleaseIsOlderThanItsRelease) {
    EXPECT_TRUE(isNewerVersion("8.0", "8.0_pre"));
    EXPECT_FALSE(isNewerVersion("8.0_pre", "8.0"));
    EXPECT_FALSE(isNewerVersion("7.0", "8.0_pre"));
    EXPECT_TRUE(isNewerVersion("8.1_pre", "8.0"));
  }

  TEST(VersionCompare, IgnoresUnusableVersions) {
    EXPECT_FALSE(isNewerVersion("", "8.0"));
    EXPECT_FALSE(isNewerVersion("nightly", "8.0"));
    EXPECT_FALSE(isNewerVersion("99999999999999999999", "8.0"));
  }

}  // namespace
