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
#include "CartE7.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeE7::CartridgeE7(ByteSpan image, string_view md5,
                         const Settings& settings)
  : Cartridge(settings, md5)
{
  initialize(image);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::initialize(ByteSpan image)
{
  // Allocate array for the ROM image and copy it in
  myImage.assign(image.size(), 0);

  // E7 assumes the 8K/12K/16K layouts (4/6/8 2K banks) it was designed for;
  // below 3 banks the hardcoded hotspot-page offset in install() lands past
  // the end of myRomAccessBase and the ROM access counters, and romBankCount() == 0
  // divides by zero in bank(). A forced E7 type (extension/properties/-bs)
  // bypasses CartDetector's size gate, so this must be checked here.
  if(romBankCount() < 3)  // NOLINT(clang-analyzer-optin.cplusplus.VirtualCall)
    throw std::runtime_error("CartridgeE7: invalid image size");

  std::copy_n(image.data(), std::min<size_t>(romSize(), image.size()), myImage.data());
  createRomAccessArrays(romSize() + myRAM.size());

#ifdef DEBUGGER_SUPPORT
  myRamAccessSize = U32(RAM_SIZE);
  myRamPeekAccessOffset = U32(romSize());
  myRamPokeAccessOffset = U32(romSize());
#endif

  // Store image scope to be accessible by getImage()
  myImageScopes[ImageScope::FULL] = myImage;

  myRAM.fill(0xFF);
  myCurrentBank.fill(0);

  myRAMBank = romBankCount() - 1;  // NOLINT(clang-analyzer-optin.cplusplus.VirtualCall)

  myPlusROM = std::make_unique<PlusROM>(mySettings);

  // Determine whether we have a PlusROM cart
  myPlusROM->initialize(myImage);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::reset()
{
  Cartridge::reset();

  initializeRAM(myRAM);

  initializeStartBank(0);
  const uInt32 ramBank = randomStartBank() ?
    mySystem->randGenerator().next() % 4 : 0;

  // Install some default banks for the RAM and first segment
  bankRAM(ramBank);
  bankLower(startBank());

  myBankChanged = true;

  if(myPlusROM->isValid())
    (*myPlusROM).reset();  // Make sure to call ::reset, not smartptr reset
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::setAccess(uInt16 addrFrom, uInt16 size,
    uInt16 directOffset, uInt8* directData, uInt16 codeOffset,
    System::PageAccessType type, uInt16 addrMask)
{
  if(addrMask == 0)
    addrMask = size - 1;
  System::PageAccess access(this, type);

  for(uInt16 addr = addrFrom; addr < addrFrom + size; addr += System::PAGE_SIZE)
  {
    if(type == System::PageAccessType::READ)
      access.directPeekBase = &directData[directOffset + (addr & addrMask)];
    else if(type == System::PageAccessType::WRITE)  // all RAM writes mapped to ::poke()
      access.directPokeBase = nullptr;
    access.romAccessBase = &myRomAccessBase[codeOffset + (addr & addrMask)];
    access.romCodePeekCounter = &myRomCodePeekCounter[codeOffset + (addr & addrMask)];
    access.romDataPeekCounter = &myRomDataPeekCounter[codeOffset + (addr & addrMask)];
    access.romPokeCounter = &myRomPokeCounter[codeOffset + (addr & addrMask)];
    mySystem->setPageAccess(addr, access);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::install(System& system)
{
  mySystem = &system;

  System::PageAccess access(this, System::PageAccessType::READ);

  // The hotspots at $1FE0-$1FE7 live in the page starting here; that page is
  // handled separately below since it must dispatch through peek()/poke()
  constexpr uInt16 HOTSPOT_PAGE = 0x1FE0U & ~U32(System::PAGE_MASK);

  // Set the page accessing methods for the hot spots
  for(uInt16 addr = HOTSPOT_PAGE; addr < 0x2000; addr += System::PAGE_SIZE)
  {
    access.romAccessBase = &myRomAccessBase[0x1fc0];
    access.romCodePeekCounter = &myRomCodePeekCounter[0x1fc0];
    access.romDataPeekCounter = &myRomDataPeekCounter[0x1fc0];
    access.romPokeCounter = &myRomPokeCounter[0x1fc0];
    mySystem->setPageAccess(addr, access);
  }

  // Setup the second segment to always point to the last ROM bank
  const auto offset = U16(myRAMBank * BANK_SIZE);
  setAccess(0x1A00, HOTSPOT_PAGE - 0x1A00,
            offset, myImage.data(), offset,
            System::PageAccessType::READ, U16(BANK_SIZE - 1));
  myCurrentBank[1] = myRAMBank;

  // Install some default banks for the RAM and first segment
  bankRAM(0);
  bankLower(startBank());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::checkSwitchBank(uInt16 address)
{
  // Switch banks if necessary
  if(romBankCount() == 4 && (address >= 0x0FE4) && (address <= 0x0FE7))
  {
    bankLower(address & 0x0003U);
  }
  else if(romBankCount() == 6 && (address >= 0x0FE0) && (address <= 0x0FE7))
  {
    static constexpr std::array<int, 8> banks = {
      0, 1, 0, 1, 2, 3, 4, 5
    };

    bankLower(banks[address & 0x0007U]);
  }
  else if(romBankCount() == 8 && (address >= 0x0FE0) && (address <= 0x0FE7))
  {
    bankLower(address & 0x0007U);
  }
  else if((address >= 0x0FE8) && (address <= 0x0FEB))
  {
    bankRAM(address & 0x0003U);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeE7::peek(uInt16 address)
{
  return peekImpl<false>(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeE7::peekOob(uInt16 address)
{
  return peekImpl<true>(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
uInt8 CartridgeE7::peekImpl(uInt16 address)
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
  }

  address &= 0x0FFFU;

  // Switch banks if necessary
  if constexpr(!oob)
    checkSwitchBank(address);

  // Reading from the write port triggers an unwanted write (not out-of-band)
  const auto peekWritePort = [&](uInt8& dest) -> uInt8 {
    if constexpr(oob)
      return myRWPRandomValues[peekAddress & 0xFFU];
    else
      return peekRAM(dest, peekAddress);
  };

  if((myCurrentBank[0] == myRAMBank) && (address < BANK_SIZE / 2))
  {
    // 1K write port @ $1000
    return peekWritePort(myRAM[address & (BANK_SIZE / 2 - 1)]);
  }
  else if((address >= 0x0800) && (address <= 0x08FF))
  {
    // 256B write port @ $1800
    return peekWritePort(myRAM[0x0400 + (myCurrentRAM << 8U) + (address & 0x00FFU)]);
  }
  else
    return myImage[(myCurrentBank[address >> 11U] << 11U) + (address & (BANK_SIZE - 1))];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::poke(uInt16 address, uInt8 value)
{
  return pokeImpl<false>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::pokeOob(uInt16 address, uInt8 value)
{
  return pokeImpl<true>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
bool CartridgeE7::pokeImpl(uInt16 address, uInt8 value)
{
  if constexpr(!oob)
  {
    // Is this a PlusROM?
    if(myPlusROM->isValid() && myPlusROM->pokeHotspot(address, value))
      return true;
  }

  const uInt16 pokeAddress = address;
  address &= 0x0FFFU;

  // Switch banks if necessary
  if constexpr(!oob)
    checkSwitchBank(address);

  // Out-of-band writes don't count as RAM accesses by the program
  const auto pokeWritePort = [&](uInt8& dest) {
    if constexpr(oob)
      dest = value;
    else
      pokeRAM(dest, pokeAddress, value);
  };
  // Writing to the read port should be ignored, but trigger a break if option enabled
  const auto pokeReadPort = [&] {
    if constexpr(!oob)
    {
      uInt8 dummy{0};

      pokeRAM(dummy, pokeAddress, value);
      myRamWriteAccess = pokeAddress;
    }
  };

  // All RAM writes are mapped here
  if((myCurrentBank[0] == myRAMBank) && (address < BANK_SIZE / 2))
  {
    // RAM banks
    if(!(address & 0x0400U))
    {
      pokeWritePort(myRAM[address & (BANK_SIZE / 2 - 1)]);
      return true;
    }
    else
    {
      pokeReadPort();
      return false;
    }
  }
  else
  {
    // fixed 256 bytes of RAM
    if((address >= 0x0800) && (address <= 0x09FF))
    {
      if(!(address & 0x100U))
      {
        pokeWritePort(myRAM[0x0400 + (myCurrentRAM << 8U) + (address & 0x00FFU)]);
        return true;
      }
      else
      {
        pokeReadPort();
        return false;
      }
    }
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeE7::bankRAM(uInt16 bank)
{
  // Constrain to a valid RAM bank (there are 4, as in the 0x1800 hotspots)
  // so a corrupt value can't map page access outside myRAM
  bank &= 0x03U;

  // Remember what bank we're in
  myCurrentRAM = bank;
  const uInt16 offset = bank << 8U; // * RAM_BANK_SIZE (256)

  // Setup the page access methods for the current bank
  // Set the page accessing method for the 256 bytes of RAM reading pages
  setAccess(0x1800, 0x100, 0x0400 + offset, myRAM.data(), romSize() + BANK_SIZE / 2 + offset,
    System::PageAccessType::WRITE);
  // Set the page accessing method for the 256 bytes of RAM reading pages
  setAccess(0x1900, 0x100, 0x0400 + offset, myRAM.data(), romSize() + BANK_SIZE / 2 + offset,
    System::PageAccessType::READ);

  myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::bank(uInt16 bank, uInt16)
{
  // The last ROM bank is always mapped to the upper 2K, and only there
  if(bank == myRAMBank)
    return false;

  return bankLower(bank < romBankCount() ? bank : myRAMBank);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::bankLower(uInt16 index)
{
  // Constrain to a valid bank so a corrupt value (e.g. from a tampered save
  // state) can't map page access outside the ROM image
  index %= romBankCount();

  // Remember what bank we're in
  myCurrentBank[0] = index;

  // Setup the page access methods for the current bank
  if(index != myRAMBank)
  {
    const uInt16 offset = index << 11U; // * BANK_SIZE (2048)

    // Map ROM image into first segment
    setAccess(0x1000, BANK_SIZE, offset, myImage.data(), offset, System::PageAccessType::READ);
  }
  else
  {
    // Set the page accessing method for the 1K bank of RAM writing pages
    setAccess(0x1000,                 BANK_SIZE / 2, 0, myRAM.data(), romSize(), System::PageAccessType::WRITE);
    // Set the page accessing method for the 1K bank of RAM reading pages
    setAccess(0x1000 + BANK_SIZE / 2, BANK_SIZE / 2, 0, myRAM.data(), romSize(), System::PageAccessType::READ);
  }
  return myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeE7::getBank(uInt16 address) const
{
  const uInt16 segment = (address & 0xFFFU) >> 11U; // 2K segments

  return segment == 0 && myCurrentBank[0] == myRAMBank
    ? romBankCount() : myCurrentBank[segment];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeE7::getSegmentBank(uInt16 segment) const
{
  return getBank(0x800 * segment);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeE7::addressWindows() const
{
  using enum WindowSource;
  constexpr auto HALF_BANK = U16(BANK_SIZE / 2);
  const uInt32 ramOffset = HALF_BANK + (myCurrentRAM << 8U);
  AddressWindows windows;

  // Lower 2K: a ROM bank or 1K of RAM
  if(myCurrentBank[0] == myRAMBank)
  {
    windows.push_back({0x1000, HALF_BANK, RAM, 0, false, true});
    windows.push_back({0x1400, HALF_BANK, RAM, 0, true, false});
  }
  else
    windows.push_back({0x1000, BANK_SIZE, PROGRAM, U32(myCurrentBank[0] * BANK_SIZE), true, false});

  // Upper 2K: 256 bytes of RAM, followed by the last ROM bank
  windows.push_back({0x1800, 0x100, RAM, ramOffset, false, true});
  windows.push_back({0x1900, 0x100, RAM, ramOffset, true, false});
  windows.push_back({0x1A00, 0x600, PROGRAM, U32(myCurrentBank[1] * BANK_SIZE + 0x200), true, false});

  return windows;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::patch(uInt16 address, uInt8 value)
{
  address = address & 0x0FFFU;

  if(address < 0x0800)
  {
    if(myCurrentBank[0] == myRAMBank)
    {
      // Normally, a write to the read port won't do anything
      // However, the patch command is special in that ignores such
      // cart restrictions
      myRAM[address & 0x03FFU] = value;
    }
    else
      myImage[(myCurrentBank[0] << 11U) + (address & (BANK_SIZE-1))] = value;
  }
  else if(address < 0x0900)
  {
    // Normally, a write to the read port won't do anything
    // However, the patch command is special in that ignores such
    // cart restrictions
    myRAM[0x0400 + (myCurrentRAM << 8U) + (address & 0x00FFU)] = value;
  }
  else
    myImage[(myCurrentBank[address >> 11U] << 11U) + (address & (BANK_SIZE-1))] = value;

  return myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeE7::save(Serializer& out) const
{
  try
  {
    out.putShortArray(myCurrentBank);
    out.putShort(myCurrentRAM);
    out.putByteArray(myRAM);
    if (myPlusROM->isValid() && !myPlusROM->save(out))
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
bool CartridgeE7::load(Serializer& in)
{
  try
  {
    in.getShortArray(myCurrentBank);
    myCurrentRAM = in.getShort();
    in.getByteArray(myRAM);
    if (myPlusROM->isValid() && !myPlusROM->load(in))
        return false;
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::load\n";
    return false;
  }

  // Set up the previously used banks for the RAM and segment
  bankRAM(myCurrentRAM);
  bankLower(myCurrentBank[0]);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeE7::romBankCount() const
{
  return U16(myImage.size() >> 11U);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeE7::romSize() const
{
  return romBankCount() * BANK_SIZE;  // NOLINT(clang-analyzer-optin.cplusplus.VirtualCall)
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress CartridgeE7::unmappedAddress(WindowSource source, uInt32 offset) const
{
  // ROM banks (except for the last one) and 1K of RAM use the lower 2K
  if(source == WindowSource::PROGRAM)
    return {offset / BANK_SIZE != myRAMBank, U32(0x1000 + offset % BANK_SIZE)};
  if(offset < BANK_SIZE / 2)
    return {true, 0x1400 + offset, 0x1000 + offset};

  // The other 1K consists of 256 byte banks
  return {true, 0x1900 + (offset & 0xFFU), 0x1800 + (offset & 0xFFU)};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress CartridgeE7::ramBankOrigin(uInt16 bank, uInt16 PC) const
{
  switch (bank)
  {
    case 0:
      // Lower 1KB of total RAM can only be mapped
      // on the first 1KB of address space
      return {true, 0x1400, 0x1000};
    case 1:
      {
        // Note that this will show invalid addresses for the 3 RAM pages
        // within the second 1KB RAM section which are currently not mapped.
        // There is no easy way to improve this right now. It only affects
        // the Memory View address display though.
        const uInt16 negOffset = myCurrentRAM << 8U; // * RAM_BANK_SIZE (256)
        return {true, U32(0x1900 - negOffset), U32(0x1800 - negOffset)};
      }
    default:
      break;
  }

  // Bank currently not mapped / unknown
  return {false, 0x1000};
}
#endif
