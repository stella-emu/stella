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
// Copyright (c) 1995-2027 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include "Cart3EX.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge3EX::Cartridge3EX(ByteSpan image, string_view md5,
                           const Settings& settings)
  : Cartridge3E(image, md5, settings)
{
  // 0xFFFA contains RAM bank count - 1;
  myRamBankCount = myImage[myImage.size() - 6] + 1;
  // Each RAM bank is half a ROM bank; myBankSize isn't set until install()
  myRamSize = SZT(myRamBankCount) << U32(BANK_SHIFT - 1);
}
