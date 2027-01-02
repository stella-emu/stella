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

#include "TIA.hxx"
#include "M6502.hxx"
#include "System.hxx"
#include "CartWD.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeWD::CartridgeWD(ByteSpan image, string_view md5,
                         const Settings& settings, size_t bsSize)
  : CartridgeEnhanced(image, md5, settings, bsSize)
{
  // Copy the ROM image into my buffer
  if(image.size() == 8_KB + 3)
  {
    // swap banks 2 & 3 of bad dump and correct size
    std::copy_n(image.data() + 1_KB * 3, 1_KB * 1, myImage.data() + 1_KB * 2);
    std::copy_n(image.data() + 1_KB * 2, 1_KB * 1, myImage.data() + 1_KB * 3);
  }
  myDirectPeek = false;

  myBankShift = BANK_SHIFT;
  myRamSize = RAM_SIZE;
  myRamWpHigh = RAM_HIGH_WP;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeWD::reset()
{
  CartridgeEnhanced::reset();

  myCyclesAtBankswitchInit = 0;
  myPendingConfiguration = 0xF0;  // one more than the allowable #

  // The start bank is a configuration
  bankConfiguration(startBank());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeWD::install(System& system)
{
  CartridgeEnhanced::install(system);

  const System::PageAccess access(this, System::PageAccessType::READ);

  // The hotspots are in TIA address space, so we claim it here
  for(uInt16 addr = 0x00; addr < 0x40; addr += System::PAGE_SIZE)
    mySystem->setPageAccess(addr, access);

  // Mirror all access in TIA; by doing so we're taking responsibility
  // for that address space in peek and poke below.
  //mySystem->tia().installDelegate(system, *this);

  bankConfiguration(startBank());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeWD::peek(uInt16 address)
{
  // Is it time to do an actual bankswitch?
  if(myPendingConfiguration != 0xF0 &&
     mySystem->cycles() > (myCyclesAtBankswitchInit + 3))
  {
    bankConfiguration(myPendingConfiguration);
    myPendingConfiguration = 0xF0;
  }

  if(!(address & 0x1000U))   // Hotspots below 0x1000 are also TIA addresses
  {
    // Hotspots at $30 - $3F
    // Note that a hotspot read triggers a bankswitch after at least 3 cycles
    // have passed, so we only initiate the switch here
    // TODO: research the source of the 3 cycles
    if((address & 0x00FFU) >= 0x30 && (address & 0x00FFU) <= 0x3F)
    {
      myCyclesAtBankswitchInit = mySystem->cycles();
      myPendingConfiguration = address & 0x000FU;
    }
    return mySystem->tia().peek(address);
  }
  else
    return CartridgeEnhanced::peek(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::poke(uInt16 address, uInt8 value)
{
  if(address < 0x40)
    return mySystem->tia().poke(address, value);

  return CartridgeEnhanced::poke(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeWD::peekOob(uInt16 address)
{
  // Skip the hotspots; the TIA and RIOT need out-of-band accesses too
  if(!(address & 0x1000U))
    return mySystem->tia().peekOob(address);

  return CartridgeEnhanced::peekOob(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::pokeOob(uInt16 address, uInt8 value)
{
  if(address < 0x40)
    return mySystem->tia().pokeOob(address, value);

  return CartridgeEnhanced::pokeOob(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::bank(uInt16 bank, uInt16 segment)
{
  const auto& current = ourBankOrg[myConfiguration];

  segment %= current.size();
  if(current[segment] == bank)
    return false;

  // Find the configuration with that bank which keeps most of the others
  int found = -1, foundKept = -1;
  for(int i = 0; std::cmp_less(i, ourBankOrg.size()); ++i)
  {
    if(ourBankOrg[i][segment] != bank)
      continue;

    int kept = 0;
    for(size_t s = 0; s < current.size(); ++s)
      kept += ourBankOrg[i][s] == current[s] ? 1 : 0;
    if(kept > foundKept)
    {
      found = i;
      foundKept = kept;
    }
  }
  if(found < 0)
    return false;

  bankConfiguration(U16(found));
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeWD::bankConfiguration(uInt16 configuration)
{
  myConfiguration = configuration % ourBankOrg.size();

  for(uInt16 s = 0; const uInt16 bank: ourBankOrg[myConfiguration])
    CartridgeEnhanced::bank(bank, s++);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::save(Serializer& out) const
{
  if(!CartridgeEnhanced::save(out))
    return false;
  try
  {
    out.putShort(myConfiguration);
    out.putLong(myCyclesAtBankswitchInit);
    out.putShort(myPendingConfiguration);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeWD::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::load(Serializer& in)
{
  if(!CartridgeEnhanced::load(in))
    return false;
  try
  {
    const uInt16 configuration = in.getShort();
    myCyclesAtBankswitchInit = in.getLong();
    myPendingConfiguration = in.getShort();

    bankConfiguration(configuration);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeWD::load\n";
    return false;
  }

  return true;
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeWD::canMapBank(uInt16 bank, uInt16 segment) const
{
  return std::ranges::any_of(ourBankOrg,
    [&](const auto& banks) { return banks[segment % banks.size()] == bank; });
}
#endif
