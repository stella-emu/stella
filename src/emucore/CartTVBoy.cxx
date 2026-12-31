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

#include "CartTVBoy.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeTVBoy::CartridgeTVBoy(ByteSpan image, string_view md5,
                               const Settings& settings, size_t bsSize)
  : CartridgeEnhanced(image, md5, settings,
                      bsSize != 0 ? bsSize : image.size() > 512_KB ? 1024_KB : 512_KB)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeTVBoy::reset()
{
  // Unlock first, otherwise we can't switch back to the menu
  myBankingDisabled = false;

  CartridgeEnhanced::reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeTVBoy::checkSwitchBank(uInt16 address, uInt8)
{
  // Switch banks if necessary
  const uInt16 lastBank = romBankCount() - 1;
  if((address & ADDR_MASK) >= 0x1800 && (address & ADDR_MASK) <= 0x1800 + lastBank)
    // Once locked, these are normal ROM addresses
    return bank(address & lastBank);

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeTVBoy::bank(uInt16 bank, uInt16)
{
  if(myBankingDisabled) return false;

  const bool banked = CartridgeEnhanced::bank(bank);

  // Any bankswitching locks further bankswitching, we check for bank 0
  // to avoid locking on cart init.
  if (banked && bank != 0)
    myBankingDisabled = true;

  return banked;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeTVBoy::save(Serializer& out) const
{
  if(!CartridgeEnhanced::save(out))
    return false;
  try
  {
    out.putBool(myBankingDisabled);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeTVBoy::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeTVBoy::load(Serializer& in)
{
  // Unlock first, otherwise we can't switch to the saved bank
  myBankingDisabled = false;

  if(!CartridgeEnhanced::load(in))
    return false;
  try
  {
    myBankingDisabled = in.getBool();
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeTVBoy::load\n";
    return false;
  }

  return true;
}
