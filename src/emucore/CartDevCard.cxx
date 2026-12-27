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
#include "CartDevCard.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeDevCard::CartridgeDevCard(ByteSpan image, string_view md5,
                                   const Settings& settings)
  : Cartridge(settings, md5)
{
  const size_t len = std::min(image.size(), RAM_SIZE);
  // copy towards end of buffer (supports smaller ROMs):
  std::ranges::copy(image.first(len), myImage.end() - len);
  createRomAccessArrays(RAM_SIZE);

  // Store image scope to be accessible by getImage()
  myImageScopes[ImageScope::FULL] = myImage;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeDevCard::reset()
{
  Cartridge::reset();

  myRAM = myImage;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeDevCard::install(System& system)
{
  mySystem = &system;
  mySystem->setAddressBits(System::AddressSpace::M6502);

  System::PageAccess access(this, System::PageAccessType::READWRITE);

  for(auto win = 0UZ; win < NUM_WINDOWS; ++win)
  {
    const auto winBase = U32(win * WINDOW_SIZE);
    for(uInt32 addr = WINDOWS[win]; addr < WINDOWS[win] + WINDOW_SIZE;
        addr += System::PAGE_SIZE)
    {
      const uInt32 offset = winBase + (addr - WINDOWS[win]);
      access.directPeekBase = myRAM.data() + offset;
      access.directPokeBase = myRAM.data() + offset;
      access.romAccessBase  = myRomAccessBase.get() + offset;
      access.romCodePeekCounter = myRomCodePeekCounter.get() + offset;
      access.romDataPeekCounter = myRomDataPeekCounter.get() + offset;
      access.romPokeCounter = myRomPokeCounter.get() + offset;
      mySystem->setPageAccess(U16(addr), access);
    }
  }
}

//// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
//uInt16 CartridgeDevCard::bankSize(uInt16 bank) const
//{
//  return static_cast<uInt16>(
//    std::min(getImage().size(), RAM_SIZE)); // assuming that each bank has the same size
//}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeDevCard::addressWindows() const
{
  // The image is copied into RAM on reset, and can be modified there
  AddressWindows windows;
  for(const auto start: WINDOWS)
    windows.push_back({start, U16(WINDOW_SIZE), WindowSource::PROGRAM, ramOffset(start)});

  return windows;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDevCard::patch(uInt16 address, uInt8 value)
{
  myRAM[ramOffset(address)] = value;
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDevCard::save(Serializer& out) const
{
  try
  {
    out.putByteArray(myRAM);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeDevCard::save\n";
    return false;
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDevCard::load(Serializer& in)
{
  try
  {
    in.getByteArray(myRAM);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeDevCard::load\n";
    return false;
  }
  return true;
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeDevCard::bankOrigin(uInt16 /*bank*/, uInt16 PC) const
{
  const uInt32 win = (U32(PC >> 12U) - 5U) / 2U;
  return win < NUM_WINDOWS ? WINDOWS[win] : WINDOWS[0];
}
#endif
