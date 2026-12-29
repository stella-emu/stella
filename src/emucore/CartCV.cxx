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

#include "CartCV.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeCV::CartridgeCV(ByteSpan image, string_view md5,
                         const Settings& settings, size_t bsSize)
  : CartridgeEnhanced(image, md5, settings, bsSize)
{
  myRamSize = RAM_SIZE;
  myRamWpHigh = RAM_HIGH_WP;

  const size_t size = image.size();
  if(size <= 2_KB)
  {
    for(auto i = 0UZ; i < 2_KB; i += size)
      // Copy the ROM of <=2K files to the 2nd half of the 4K ROM
      // The 1st half is used for RAM
      // A non-power-of-2 size won't tile [2K, 4K) evenly, so clamp the
      // final partial copy to avoid writing past the end of myImage
      std::copy_n(image.data(), std::min(size, 2_KB - i), myImage.data() + 2_KB + i);

    // The RAM half wasn't in the file
    myImageScopes[ImageScope::FULL] = ByteSpan(myImage.data() + 2_KB, 2_KB);
  }
  else if(size == 4_KB)
  {
    // The game has something saved in the RAM
    // Useful for MagiCard program listings

    // Copy the RAM image into a buffer for use in reset()
    myInitialRAM.assign(image.begin(), image.begin() + 1_KB);
  }

  // Limit program ROM to be returned to the original small ROM
  myImageScopes[ImageScope::PROGRAM] = ByteSpan(myImage.data() + 2_KB, 2_KB);
#ifdef DEBUGGER_SUPPORT
  myRomOffsets[ImageScope::PROGRAM] = U32(2_KB);
#endif
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCV::install(System& system)
{
  CartridgeEnhanced::install(system);
  // Overwrite offsets done by CartridgeEnhanced to only see the original
  // image data in the memory viewer:
  myRomAccessOffsets[ImageScope::PROGRAM] = 0;
}
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCV::reset()
{
  if(!myInitialRAM.empty())
  {
    // Copy the RAM image into my buffer
    std::copy_n(myInitialRAM.begin(), 1_KB, myRAM.begin());
  }
  else
    initializeRAM(myRAM);

  myBankChanged = true;
}
