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

#include "Logger.hxx"
#include "System.hxx"
#include "PlusROM.hxx"
#include "CartEnhanced.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeEnhanced::CartridgeEnhanced(ByteSpan image, string_view md5,
                                     const Settings& settings, size_t bsSize)
  : Cartridge(settings, md5)
{
  // ROMs are not always at the 'legal' size for their associated
  // bankswitching scheme; here we deal with the differing sizes

  // Is the ROM too large?  If so, we cap it
  const size_t size = image.size();
  if(size > bsSize)
    Logger::info(std::format("ROM larger than expected ({} > {}), truncating {} bytes\n",
      size, bsSize, size - bsSize));
  else if(size < bsSize)
    Logger::info(std::format("ROM smaller than expected ({} < {}), appending {} bytes\n",
      size, bsSize, bsSize - size));

  // Initialize ROM with all 0's, to fill areas that the ROM may not cover
  myImage.assign(bsSize, 0);

  // Directly copy the ROM image into the buffer
  // Only copy up to the amount of data the ROM provides; extra unused
  // space will be filled with 0's from above
  std::copy_n(image.data(), std::min(bsSize, size), myImage.begin());
  // Store full image scope to be accessible by getImage()
  myImageScopes[ImageScope::FULL] = myImage;

  myPlusROM = std::make_unique<PlusROM>(mySettings);

  // Determine whether we have a PlusROM cart
  myPlusROM->initialize(myImage);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeEnhanced::install(System& system)
{
  if(!myRamBankShift)
    myRamBankShift = myBankShift - 1;

  // limit banked RAM size to the size of one RAM bank
  const uInt16 ramSize = myRamBankCount > 0 ? 1U << myRamBankShift :
    U16(myRamSize);

  // calculate bank switching and RAM sizes and masks
  myBankSize = 1U << myBankShift;                   // e.g. = 2 ^ 12 = 4K = 0x1000
  myBankMask = myBankSize - 1;                      // e.g. = 0x0FFF
  myBankSegs = calcNumSegments();
  // ROM has an offset if RAM inside a bank (e.g. for F8SC)
  myRomOffset = myRamBankCount > 0U ? 0U : U16(myRamSize * 2);
  myRamMask = ramSize - 1;                          // e.g. = 0xFFFF (doesn't matter for RAM size 0)
  myWriteOffset = myRamWpHigh ? ramSize : 0;        // e.g. = 0x0000
  myReadOffset  = myRamWpHigh ? 0 : ramSize;        // e.g. = 0x0080
  // Allocate more space only if RAM has its own bank(s)
  createRomAccessArrays(myImage.size() + (myRomOffset > 0 ? 0 : myRamSize));

#ifdef DEBUGGER_SUPPORT
  // Setup access counter parameters
  myRomAccessSizes[ImageScope::PROGRAM] = U32(myImage.size()) - myRomOffset;
  myRomAccessOffsets[ImageScope::PROGRAM] = myRomOffset;

  myRamAccessSize = U32(myRamSize);
  if(myRamBankCount > 0)
  {
    // Banked RAM counters follow the ROM's, shared by reads and writes (see bank())
    myRamPeekAccessOffset = myRamPokeAccessOffset = U32(myImage.size());
  }
  else
  {
    myRamPeekAccessOffset = myReadOffset;
    myRamPokeAccessOffset = myWriteOffset;
  }
#endif

  // Allocate array for the segment's current bank offset
  myCurrentSegOffset.resize(myBankSegs);

  // Allocate array for the RAM area
  if(myRamSize > 0)
    myRAM.resize(myRamSize);

  mySystem = &system;

  if(myRomOffset > 0)
  {
    // Setup page access for extended RAM; banked RAM will be setup in bank()
    System::PageAccess access(this, System::PageAccessType::READ);

    // Set the page accessing method for the RAM writing pages
    // Note: Writes are mapped to poke() (NOT using directPokeBase) to check for read from write port (RWP)
    access.type = System::PageAccessType::WRITE;
    for(size_t addr = ROM_OFFSET + myWriteOffset;
        addr < ROM_OFFSET + myWriteOffset + myRamSize;
        addr += System::PAGE_SIZE)
    {
      const uInt16 offset = addr & myRamMask;

      access.romAccessBase = &myRomAccessBase[myWriteOffset + offset];
      access.romCodePeekCounter = &myRomCodePeekCounter[myWriteOffset + offset];
      access.romDataPeekCounter = &myRomDataPeekCounter[myWriteOffset + offset];
      access.romPokeCounter = &myRomPokeCounter[myWriteOffset + offset];
      mySystem->setPageAccess(U16(addr), access);
    }

    // Set the page accessing method for the RAM reading pages
    access.type = System::PageAccessType::READ;
    for(size_t addr = ROM_OFFSET + myReadOffset; addr < ROM_OFFSET + myReadOffset + myRamSize; addr += System::PAGE_SIZE)
    {
      const size_t offset = addr & myRamMask;

      access.directPeekBase = &myRAM[offset];
      access.romAccessBase = &myRomAccessBase[myReadOffset + offset];
      access.romCodePeekCounter = &myRomCodePeekCounter[myReadOffset + offset];
      access.romDataPeekCounter = &myRomDataPeekCounter[myReadOffset + offset];
      access.romPokeCounter = &myRomPokeCounter[myReadOffset + offset];
      mySystem->setPageAccess(U16(addr), access);
    }
  }

  // Install pages for the startup bank (TODO: currently only in first bank segment)
  bank(startBank(), 0);
  if(myImage.size() >= 4_KB && myBankSegs > 1)
    // Setup the last bank segment to always point to the last ROM segment
    bank(romBankCount() - 1, myBankSegs - 1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeEnhanced::reset()
{
  Cartridge::reset();

  if(myRamSize > 0)
    initializeRAM(myRAM);

  initializeStartBank(getStartBank());

  // Upon reset we switch to the reset bank
  bank(startBank());

  if(myPlusROM->isValid())
    (*myPlusROM).reset();  // calls PlusROM::reset(), not unique_ptr::reset()
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeEnhanced::peek(uInt16 address)
{
  return peekImpl<false>(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeEnhanced::peekOob(uInt16 address)
{
  return peekImpl<true>(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
uInt8 CartridgeEnhanced::peekImpl(uInt16 address)
{
  const uInt16 peekAddress = address;

  if constexpr(!oob)
  {
    // Is this a PlusROM?
    if(myPlusROM->isValid())
    {
      uInt8 value = 0;
      if(myPlusROM->peekHotspot(address, value))
        return value;
    }

    // hotspots in TIA range are reacting to pokes only
    if(hotspot() >= 0x80 && checkSwitchBank(address & ADDR_MASK, 0) && myRandomHotspots)
      return myRWPRandomValues[address & 0xFFU];
  }

  // This is a read access to a write port!
  // Reading from the write port triggers an unwanted write (not out-of-band)
  const auto peekWritePort = [&](uInt8& dest) -> uInt8 {
    if constexpr(oob)
      return myRWPRandomValues[peekAddress & 0xFFU];
    else
      return peekRAM(dest, peekAddress);
  };

  if(isRamBank(address))
  {
    address &= myRamMask;

    // The RAM banks follow the ROM banks and are half the size of a ROM bank
    return peekWritePort(myRAM[ramAddressSegmentOffset(peekAddress) + address]);
  }
  address &= ROM_MASK;

  // Write port is e.g. at 0xF000 - 0xF07F (128 bytes)
  if(!myRamBankCount && address >= myWriteOffset && address < myWriteOffset + myRamSize)
    return peekWritePort(myRAM[address - myWriteOffset]);

  // myCurrentSegOffset (the base romAddressSegmentOffset() reads) is restored
  // unvalidated from save states; a corrupted, non-bank-aligned entry can
  // otherwise push this index past myImage
  const uInt32 romIdx = romAddressSegmentOffset(peekAddress) + (peekAddress & myBankMask);
  return romIdx < myImage.size() ? myImage[romIdx] : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::poke(uInt16 address, uInt8 value)
{
  return pokeImpl<false>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::pokeOob(uInt16 address, uInt8 value)
{
  return pokeImpl<true>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
bool CartridgeEnhanced::pokeImpl(uInt16 address, uInt8 value)
{
  if constexpr(oob)
  {
    // Hotspots outside the cart's address space have no RAM behind them
    if(!(address & ROM_OFFSET))
      return false;
  }
  else
  {
    // Is this a PlusROM?
    if(myPlusROM->isValid() && myPlusROM->pokeHotspot(address, value))
      return true;

    // Switch banks if necessary
    if (checkSwitchBank(address & ADDR_MASK, value))
      return false;
  }

  if(myRamSize > 0)
  {
    // Code should never get here (System::PageAccess::directPoke() handles this)
    const uInt16 pokeAddress = address;

    // Out-of-band writes don't count as RAM accesses by the program
    const auto pokeWritePort = [&](uInt8& dest) {
      if constexpr(oob)
        dest = value;
      else
        pokeRAM(dest, pokeAddress, value);
    };

    if(isRamBank(address))
    {
      if(static_cast<bool>(address & (U32(myBankSize) >> 1U)) == myRamWpHigh
        || myBankShift == myRamBankShift)
      {
        address &= myRamMask;
        // The RAM banks follow the ROM banks and are half the size of a ROM bank
        pokeWritePort(myRAM[ramAddressSegmentOffset(pokeAddress) + address]);
        return true;
      }
    }
    else
    {
      //address &= myBankMask;
      if(static_cast<bool>(address & myRamSize) == myRamWpHigh)
      {
        pokeWritePort(myRAM[address & myRamMask]);
        return true;
      }
    }
    // Writing to the read port should be ignored, but trigger a break if option enabled
    if constexpr(!oob)
    {
      uInt8 dummy{0};

      pokeRAM(dummy, pokeAddress, value);
      myRamWriteAccess = pokeAddress;
    }
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::bank(uInt16 bank, uInt16 segment)
{
  const uInt16 segmentOffset = segment << myBankShift;

  if(myRamBankCount == 0 || bank < romBankCount())
  {
    // Setup ROM bank
    const uInt16 romBank = bank % romBankCount();
    // Remember what bank is in this segment
    const uInt32 bankOffset = myCurrentSegOffset[segment] = romBank << myBankShift;
    const uInt16 hotspot = this->hotspot();
    const uInt16 hotSpotAddr = (hotspot & 0x1000U)
      ? (U32(hotspot) & ~U32(System::PAGE_MASK))
      : 0xFFFF;
    const uInt16 plusROMAddr = myPlusROM->isValid()
      ? (0x1FF0U & ~U32(System::PAGE_MASK))
      : 0xFFFF;

    // Skip extra RAM; if existing it is only mapped into first segment
    const uInt16 fromAddr = U32(ROM_OFFSET + segmentOffset + (segment == 0 ? myRomOffset : 0)) &
      ~U32(System::PAGE_MASK);
    // for ROMs < 4_KB, the whole address space will be mapped.
    const uInt16 toAddr   = U32(ROM_OFFSET + segmentOffset + (myImage.size() < 4_KB ? 4_KB : myBankSize)) &
      ~U32(System::PAGE_MASK);

    System::PageAccess access(this, System::PageAccessType::READ);
    // Setup the page access methods for the current bank
    for(uInt16 addr = fromAddr; addr < toAddr; addr += System::PAGE_SIZE)
    {
      const uInt32 offset = bankOffset + (addr & myBankMask);

      if(myDirectPeek && addr != hotSpotAddr && addr != plusROMAddr)
        access.directPeekBase = &myImage[offset];
      else
        access.directPeekBase = nullptr;
      access.romAccessBase = &myRomAccessBase[offset];
      access.romCodePeekCounter = &myRomCodePeekCounter[offset];
      access.romDataPeekCounter = &myRomDataPeekCounter[offset];
      access.romPokeCounter = &myRomPokeCounter[offset];
      mySystem->setPageAccess(addr, access);
    }
  }
  else
  {
    // Setup RAM bank
    const uInt16 ramBank = (bank - romBankCount()) % myRamBankCount;
    // The RAM banks follow the ROM banks and are half the size of a ROM bank
    const uInt32 bankOffset = U32(myImage.size()) +
      (ramBank << myRamBankShift);

    // Remember what bank is in this segment
    myCurrentSegOffset[segment] = U32(myImage.size()) +
      (ramBank << myBankShift);

    // Set the page accessing method for the RAM writing pages
    // Note: Writes are mapped to poke() (NOT using directPokeBase) to check for read from write port (RWP)
    uInt16 fromAddr = U32(ROM_OFFSET + segmentOffset + myWriteOffset) & ~U32(System::PAGE_MASK);
    uInt16 toAddr   = U32(ROM_OFFSET + segmentOffset + myWriteOffset
      + (myBankSize >> U32(myBankShift - myRamBankShift))) & ~U32(System::PAGE_MASK);
    System::PageAccess access(this, System::PageAccessType::WRITE);

    for(uInt16 addr = fromAddr; addr < toAddr; addr += System::PAGE_SIZE)
    {
      const uInt32 offset = bankOffset + (addr & myRamMask);

      access.romAccessBase = &myRomAccessBase[offset];
      access.romCodePeekCounter = &myRomCodePeekCounter[offset];
      access.romDataPeekCounter = &myRomDataPeekCounter[offset];
      access.romPokeCounter = &myRomPokeCounter[offset];
      mySystem->setPageAccess(addr, access);
    }

    // Set the page accessing method for the RAM reading pages
    fromAddr = U32(ROM_OFFSET + segmentOffset + myReadOffset) & ~U32(System::PAGE_MASK);
    toAddr   = U32(ROM_OFFSET + segmentOffset + myReadOffset
      + (myBankSize >> U32(myBankShift - myRamBankShift))) & ~U32(System::PAGE_MASK);
    access.type = System::PageAccessType::READ;

    for(uInt16 addr = fromAddr; addr < toAddr; addr += System::PAGE_SIZE)
    {
      const uInt32 offset = bankOffset + (addr & myRamMask);

      access.directPeekBase = &myRAM[offset - myImage.size()];
      access.romAccessBase = &myRomAccessBase[offset];
      access.romCodePeekCounter = &myRomCodePeekCounter[offset];
      access.romDataPeekCounter = &myRomDataPeekCounter[offset];
      access.romPokeCounter = &myRomPokeCounter[offset];
      mySystem->setPageAccess(addr, access);
    }
  }
  return myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeEnhanced::getBank(uInt16 address) const
{
  return romAddressSegmentOffset(address) >> myBankShift;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeEnhanced::getSegmentBank(uInt16 segment) const
{
  return myCurrentSegOffset[segment % myBankSegs] >> myBankShift;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeEnhanced::romBankCount() const
{
  return U16(myImage.size() >> myBankShift);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeEnhanced::ramBankCount() const
{
  return myRamBankCount;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeEnhanced::calcNumSegments() const
{
  // Either the bankswitching supports multiple segments
  //  or the ROM is < 4K (-> 1 segment)
  return std::min(1U << U32(MAX_BANK_SHIFT - myBankShift),
                  U32(myImage.size()) / myBankSize);  // e.g. = 1
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::isRamBank(uInt16 address) const
{
  return myRamBankCount > 0 && getBank(address) >= romBankCount();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeEnhanced::addressWindows() const
{
  // The PROGRAM scope can be just a part of the image (e.g. CV)
  const auto programStart = U32(getImage(ImageScope::PROGRAM).data() - myImage.data());
  const auto imageSize = U32(myImage.size());
  AddressWindows windows;

  const auto addPorts = [&](uInt16 start, uInt16 size, uInt32 offset) {
    windows.push_back({start, size, WindowSource::RAM, offset, myRamWpHigh, !myRamWpHigh});
    windows.push_back({U16(start + size), size, WindowSource::RAM, offset, !myRamWpHigh, myRamWpHigh});
  };

  // ROMs < 4K are mirrored, so there can be more slots than segments
  for(uInt16 addr = ROM_OFFSET; addr < ROM_OFFSET + 4_KB; addr += myBankSize)
  {
    const uInt32 bankOffset = romAddressSegmentOffset(addr);

    if(bankOffset >= imageSize)
    {
      const uInt32 ramOffset = ramAddressSegmentOffset(addr);

      if(myRamBankShift == myBankShift)
        windows.push_back({addr, myBankSize, WindowSource::RAM, ramOffset});
      else
        addPorts(addr, U16(1U << myRamBankShift), ramOffset);
    }
    else
    {
      // Extra RAM or registers are only mapped into the first segment
      const uInt16 romOffset = addr == ROM_OFFSET ? myRomOffset : 0;

      if(romOffset > 0 && myRamSize > 0)
        addPorts(addr, U16(myRamSize), 0);
      else if(romOffset > 0)
        windows.push_back({addr, romOffset});

      windows.push_back({U16(addr + romOffset), U16(myBankSize - romOffset),
        WindowSource::PROGRAM, bankOffset + romOffset - programStart, true, false});
    }
  }
  return windows;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::patch(uInt16 address, uInt8 value)
{
  if(!(address & ROM_OFFSET))
  {
    // Not in the cart, e.g. code running in RIOT RAM
    mySystem->pokeOob(address, value);
  }
  else if(isRamBank(address))
  {
    myRAM[ramAddressSegmentOffset(address) + (address & myRamMask)] = value;
  }
  else
  {
    if((address & ROM_MASK) < myRomOffset)
    {
      // Normally, a write to the read port won't do anything
      // However, the patch command is special in that ignores such
      // cart restrictions
      myRAM[address & myRamMask] = value;
    }
    else
      myImage[romAddressSegmentOffset(address) + (address & myBankMask)] = value;
  }

  return myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::save(Serializer& out) const
{
  try
  {
    out.putIntArray(myCurrentSegOffset);
    if(myRamSize > 0)
      out.putByteArray(myRAM);

    if(myPlusROM->isValid() && !myPlusROM->save(out))
      return false;
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeEnhanced::load(Serializer& in)
{
  // Segment offsets are committed only once the whole load has succeeded,
  // so a failed load can't leave unvalidated offsets in place
  uIntArray segOffset(myCurrentSegOffset.size());
  try
  {
    in.getIntArray(segOffset);
    if(myRamSize > 0)
      in.getByteArray(myRAM);

    if(myPlusROM->isValid() && !myPlusROM->load(in))
      return false;
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::load\n";
    return false;
  }
  // Restore bank segments; bank() re-derives each offset from a bounded bank
  myCurrentSegOffset = std::move(segOffset);
  for(uInt16 i = 0; i < myBankSegs; ++i)
    bank(getSegmentBank(i), i);

  return true;
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress CartridgeEnhanced::unmappedAddress(WindowSource source, uInt32 offset) const
{
  // With more than two segments, a bank can be mapped into several of them
  if(myBankSegs != 2)
    return Cartridge::unmappedAddress(source, offset);

  if(source == WindowSource::PROGRAM)
    return {true, ROM_OFFSET + (offset & myBankMask)};

  const uInt32 address = ROM_OFFSET + (offset & myRamMask);
  return {true, address + myReadOffset, address + myWriteOffset};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress CartridgeEnhanced::ramBankOrigin(uInt16 bank, uInt16 PC) const
{
  if (myRamSize == 0)
  {
    return {};
  }
  else
  {
    // Per default we assume that the RAM is located within the ROM banks
    const uInt16 origin = bankOrigin(bank, PC);
    return {true, U32(origin + myReadOffset), U32(origin + myWriteOffset)};
  }
}
#endif
