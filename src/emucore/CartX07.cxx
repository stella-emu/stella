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

#include "System.hxx"
#include "M6532.hxx"
#include "TIA.hxx"
#include "CartX07.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeX07::CartridgeX07(ByteSpan image, string_view md5,
                           const Settings& settings, size_t bsSize)
  : CartridgeEnhanced(image, md5, settings, bsSize)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeX07::install(System& system)
{
  CartridgeEnhanced::install(system);

  // Set the page accessing methods for the hot spots
  // The hotspots use almost all addresses below 0x1000, so we simply grab them
  // all and forward the TIA/RIOT calls from the peek and poke methods.
  const System::PageAccess access(this, System::PageAccessType::READWRITE);
  for(uInt16 addr = 0x00; addr < 0x1000; addr += System::PAGE_SIZE)
    mySystem->setPageAccess(addr, access);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeX07::checkSwitchBank(uInt16 address, uInt8)
{
  // Switch banks if necessary
  if((address & 0x180fU) == 0x080d)
  {
    bank((address & 0xf0U) >> 4U);
    return true;
  }
  else if((address & 0x1880U) == 0 && (getBank() & 0xeU) == 0xe)
  {
    bank(((address & 0x40U) >> 6U) | 0xeU);
    return true;
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeX07::peek(uInt16 address)
{
  uInt8 value = 0; // JTZ: is this correct?
  // Check for RAM or TIA mirroring
  const uInt16 lowAddress = address & 0x3ffU;

  if(lowAddress & 0x80U)
    value = mySystem->m6532().peek(address);
  else if(!(lowAddress & 0x200U))
    value = mySystem->tia().peek(address);

  checkSwitchBank(address, 0);

  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeX07::poke(uInt16 address, uInt8 value)
{
  // Check for RAM or TIA mirroring
  const uInt16 lowAddress = address & 0x3ffU;

  if(lowAddress & 0x80U)
    mySystem->m6532().poke(address, value);
  else if(!(lowAddress & 0x200U))
    mySystem->tia().poke(address, value);

  checkSwitchBank(address, 0);

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeX07::peekOob(uInt16 address)
{
  // Skip the hotspots; the TIA and RIOT need out-of-band accesses too
  const uInt16 lowAddress = address & 0x3ffU;

  if(lowAddress & 0x80U)
    return mySystem->m6532().peekOob(address);
  else if(!(lowAddress & 0x200U))
    return mySystem->tia().peekOob(address);

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeX07::pokeOob(uInt16 address, uInt8 value)
{
  const uInt16 lowAddress = address & 0x3ffU;

  if(lowAddress & 0x80U)
    mySystem->m6532().pokeOob(address, value);
  else if(!(lowAddress & 0x200U))
    mySystem->tia().pokeOob(address, value);

  return false;
}
