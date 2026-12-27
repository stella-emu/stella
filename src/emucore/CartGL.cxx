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
#include "CartGL.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeGL::CartridgeGL(ByteSpan image, string_view md5,
                         const Settings& settings, size_t bsSize)
  : CartridgeEnhanced(image, md5, settings, bsSize)
{
  myBankShift = myRamBankShift = BANK_SHIFT;
  myRamSize = RAM_SIZE;
  myRamBankCount = RAM_BANKS;

  if(image.size() == 6_KB) // ROM containing RAM data?
  {
    // Copy the RAM image into a buffer for use in reset()
    myInitialRAM.assign(image.begin() + 4_KB, image.end());
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeGL::reset()
{
  myEnablePROM = false;

  CartridgeEnhanced::reset();

  // Initially bank 0 is mapped into all four segments
  bank(0, 0);
  bank(0, 1);
  bank(0, 2);
  bank(0, 3);
  myBankChanged = true;

  initializeRAM(myRAM);
  if(!myInitialRAM.empty())
  {
    // Copy the RAM image into my RAM buffer
    std::copy_n(myInitialRAM.begin(), 2_KB, myRAM.begin());
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeGL::install(System& system)
{
  CartridgeEnhanced::install(system);

  const System::PageAccess access(this, System::PageAccessType::READ);

  mySystem->setPageAccess(0x480, access);
  mySystem->setPageAccess(0x580, access);
  mySystem->setPageAccess(0x680, access);
  mySystem->setPageAccess(0x880, access);
  mySystem->setPageAccess(0x980, access);
  mySystem->setPageAccess(0xc80, access);
  mySystem->setPageAccess(0xd80, access);

  myReadOffset = myWriteOffset = 0;

#ifdef DEBUGGER_SUPPORT
  myRamPeekAccessOffset = U32(4_KB);
  myRamPokeAccessOffset = U32(4_KB);
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeGL::addressWindows() const
{
  AddressWindows windows = CartridgeEnhanced::addressWindows();

  // The PROM claims the last page
  if(myEnablePROM)
  {
    windows.back().size -= System::PAGE_SIZE;
    windows.push_back({0x1FC0, System::PAGE_SIZE, WindowSource::OTHER, 0, true, false});
  }
  return windows;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeGL::bank(uInt16 bank, uInt16 segment)
{
  const bool changed = CartridgeEnhanced::bank(bank, segment);

  // The PROM stays visible in the last segment, whatever is mapped there
  if(myEnablePROM && segment == 3)
    mySystem->setPageAccess(0x1fc0, System::PageAccess(this, System::PageAccessType::READ));

  return changed;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeGL::checkSwitchBank(uInt16 address, uInt8)
{
  int slice = -1;
  bool control = false;

  // Switch banks if necessary
  switch(address & 0x1f80U)
  {
    case 0x480:
      slice = 0;
      break;
    case 0x580:
      slice = 1;
      break;
    case 0x880:
      slice = 2;
      break;
    case 0x980:
      slice = 3;
      break;
    case 0xc80:
      control = true;
      break;
    default:
      break;  // satisfy compiler
  }
  if(slice >= 0)
  {
    //const bool isWrite = address & 0x20; // could be checked, but not necessary for known GL ROMs
    bank(address & 0xfU, slice);
    return true;
  }
  if(control)
  {
    myEnablePROM = (address & 0x30U) == 0x30;
    bank(getSegmentBank(3), 3);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeGL::peek(uInt16 address)
{
  if(myEnablePROM && ((address & ADDR_MASK) >= 0x1fc0) && ((address & ADDR_MASK) <= 0x1fdf))
  {
    return 0; // sufficient for PROM check
  }

  checkSwitchBank(address, 0);

  return myRWPRandomValues[address & 0xFFU];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeGL::peekOob(uInt16 address)
{
  // Same values as peek(), but skip the hotspots
  if(myEnablePROM && ((address & ADDR_MASK) >= 0x1fc0) && ((address & ADDR_MASK) <= 0x1fdf))
    return 0;

  return myRWPRandomValues[address & 0xFFU];
}

#ifdef DEBUGGER_SUPPORT
// Note: In theory a RAM bank could be mapped to multiple addresses at the
// same time and we could return a vector. For now, I am keeping it simple
// and only return the first found mapped address for display.
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress CartridgeGL::ramBankOrigin(uInt16 bank, uInt16 PC) const
{
  // Bring to RAM bank range (behind the ROM ones)
  bank += romBankCount();

  // Look if this bank is currently mapped on any segment
  for (unsigned int segment = 0; segment < segmentCount(); segment++)
  {
    if (getSegmentBank(segment) == bank)
    {
      const uInt16 segmentAddress = ROM_OFFSET + (segment << myBankShift);
      return {true, segmentAddress};
    }
  }

  return {false, ROM_OFFSET};
}
#endif
