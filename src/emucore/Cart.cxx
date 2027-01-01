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

#include "FSNode.hxx"
#include "Settings.hxx"
#include "System.hxx"
#ifdef DEBUGGER_SUPPORT
  #include "Debugger.hxx"
  #include "Base.hxx"
  #include "M6502.hxx"
  #include "M6532.hxx"
  #include "TIA.hxx"
#endif

#include "Cart.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::Cartridge(const Settings& settings, string_view md5)
  : mySettings{settings}
{
  const bool devSettings = mySettings.getBool("dev.settings");
  myRandomHotspots = devSettings ? mySettings.getBool("dev.randomhs") : false;
  myRamReadAccesses.reserve(5);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::reset()
{
  for(uInt32 i = 0; i < 256; ++i)
    myRWPRandomValues[i] = mySystem->randGenerator().next();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::setAbout(string_view about, string_view type, string_view id)
{
  myAbout = about;
  myDetectedType = type;
  myMultiCartID = id;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge::saveROM(const FSNode& out) const
{
  try
  {
    if(getImage().empty())
    {
      cerr << "save not supported\n";
      return false;
    }
    out.write(ByteSpan{getFile()});
  }
  catch(...)
  {
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge::bankChanged()
{
  const bool changed = myBankChanged;
  myBankChanged = false;
  return changed;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Cartridge::bankSize(uInt16 bank) const
{
  return U16(
    std::min(getImage().size() / romBankCount(), 4_KB)); // assuming that each bank has the same size
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteSpan Cartridge::getImage(ImageScope scope) const
{
  // Look for desired scope
  auto it = myImageScopes.find(scope);
  if (it != myImageScopes.end())
    return it->second;
  if (scope == ImageScope::PROGRAM)
  {
    // Try to return FULL scope instead
    it = myImageScopes.find(ImageScope::FULL);
    if (it != myImageScopes.end())
      return it->second;
  }
  // Nothing found
  return {};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::setFile(ByteSpan file, size_t offset)
{
  offset += myFileOffset;
  myFileOffset = 0;

  const ByteSpan image = getImage(), part = file.subspan(offset);
  const size_t common = std::min(image.size(), part.size());

  // Some types rearrange files of an unusual size
  if(image.size() == file.size() ||
     !std::ranges::equal(image.first(common), part.first(common)))
    return;

  myFile.assign(file.begin(), file.end());
  myFile.insert(myFile.end(), image.begin() + common, image.end());
  myFileSize = file.size();
  myFileOffset = offset;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteArray Cartridge::getFile() const
{
  const ByteSpan image = getImage();
  if(myFile.empty())
    return {image.begin(), image.end()};

  ByteArray file{myFile};
  std::ranges::copy(image, file.begin() + myFileOffset);

  // Leave out the padding of the image, unless it was changed
  if(std::equal(file.begin() + myFileSize, file.end(), myFile.begin() + myFileSize))
    file.resize(myFileSize);

  return file;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows Cartridge::addressWindows() const
{
  // Nothing is known about the contents
  return {{.start = 0x1000, .size = 0x1000}};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::optional<Cartridge::AddressWindow> Cartridge::findWindow(uInt16 address) const
{
  address &= mySystem->addressMask();

  for(const auto& window: addressWindows())
    if(address >= window.start && address - window.start < window.size)
      return window;

  return std::nullopt;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 Cartridge::peekRAM(uInt8& dest, uInt16 address)
{
  const uInt8 value = myRWPRandomValues[address & 0xFFU];

  // Reading from the write port triggers an unwanted write
  // But this only happens when in normal emulation mode
#ifdef DEBUGGER_SUPPORT
  if(!mySystem->autodetectMode())
  {
    // Record access here; final determination will happen in ::pokeRAM()
    myRamReadAccesses.push_back(address);
    dest = value;
  }
#else
  if(!mySystem->autodetectMode())
    dest = value;
#endif
  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::pokeRAM(uInt8& dest, uInt16 address, uInt8 value)
{
#ifdef DEBUGGER_SUPPORT
  // Compare with target address and with one page before (in case of page crossed while indexing)
  if(const auto it = std::ranges::find_if(myRamReadAccesses,
      [address](uInt16 a) { return a == address || a == address - 256; });
      it != myRamReadAccesses.end())
  {
    myRamReadAccesses.erase(it);
  }
#endif
  dest = value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::createRomAccessArrays(size_t size)
{
  myAccessSize = U32(size);

#ifdef DEBUGGER_SUPPORT
  // These parameters must be overwritten by derived carts with RAM or
  // special offsets to get correct result in the memory viewer
  // (everything not set defaults to zero):
  myRomAccessSizes[ImageScope::FULL] = myAccessSize;
  myRomAccessSizes[ImageScope::PROGRAM] = myAccessSize;
  myRomAccessOffsets[ImageScope::FULL] = 0;
  myRomAccessOffsets[ImageScope::PROGRAM] = 0;

  myRamAccessSize = 0;
  myRamPeekAccessOffset = 0;
  myRamPokeAccessOffset = 0;
#endif

  // Always create ROM access base even if DEBUGGER_SUPPORT is disabled,
  // since other parts of the code depend on it existing
  myRomAccessBase = std::make_unique<Device::AccessType[]>(size);
  std::fill_n(myRomAccessBase.get(), size, Device::ROW);
  myRomCodePeekCounter = std::make_unique<Device::AccessCounter[]>(size);
  std::fill_n(myRomCodePeekCounter.get(), size, 0);
  myRomDataPeekCounter = std::make_unique<Device::AccessCounter[]>(size);
  std::fill_n(myRomDataPeekCounter.get(), size, 0);
  myRomPokeCounter = std::make_unique<Device::AccessCounter[]>(size);
  std::fill_n(myRomPokeCounter.get(), size, 0);
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::increaseAccessCounter(uInt16 address, AccessType flag)
{
  // Carts claiming TIA or RIOT pages pass those accesses through,
  // so their access counters must be passed on as well
  if((address & 0x1080U) == 0x0080U)
    mySystem->m6532().increaseAccessCounter(address, flag);
  else if((address & 0x1080U) == 0x0000U)
    mySystem->tia().increaseAccessCounter(address, flag);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Cartridge::getAccessCounters() const
{
  string out;
  uInt32 offset = 0;

  const string lastBank = Common::Base::toString(romBankCount() - 1,
    Common::Base::Fmt::_10_8);

  // A larger ROM without banks is listed as a whole, using the ROM offsets
  const uInt32 romSize = std::min(U32(getImage(ImageScope::PROGRAM).size()),
                                  getRomCounterSize(ImageScope::PROGRAM));
  const bool useOffsets = romBankCount() == 1 && romSize > bankSize();
  const auto addrFmt = useOffsets ? Common::Base::Fmt::_16_8 : Common::Base::Fmt::_16_4;

  for(uInt16 bank = 0; bank < romBankCount(); ++bank)
  {
    const uInt32 bankSz  = useOffsets ? romSize : bankSize(bank);
    const uInt16 origin  = useOffsets ? 0 : bankAddress(bank);
    const string bankStr = Common::Base::toString(bank, Common::Base::Fmt::_10_8);
    const string header  = std::format("Bank {} / 0..{}", bankStr, lastBank);

    out += header + " reads:\n";
    for(uInt32 addr = 0; addr < bankSz; ++addr)
      out += std::format("{},{}, ",
        Common::Base::toString(I32(addr | origin), addrFmt),
        Common::Base::toString(myRomCodePeekCounter[offset + addr] +
                              myRomDataPeekCounter[offset + addr],
                              Common::Base::Fmt::_10_8));
    out += '\n';

    out += header + " writes:\n";
    for(uInt32 addr = 0; addr < bankSz; ++addr)
      out += std::format("{},{}, ",
        Common::Base::toString(I32(addr | origin), addrFmt),
        Common::Base::toString(myRomPokeCounter[offset + addr],
                              Common::Base::Fmt::_10_8));
    out += '\n';

    offset += bankSz;
  }
  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Cartridge::bankMirror(uInt16 bank, uInt16 PC) const
{
  // Isolate the high 3 address bits, count them, include the PC if provided
  // and select the most frequent to define the mirror.  Code counts first,
  // since a bank's data may be read by other banks using another mirror
  constexpr int origins = 8;  // number of possible origins (top 3 bits)
  uInt32 offset = bank * bankSize(), size = bankSize(bank);
  std::array<uInt16, origins> code{}, other{};

  // The RAM banks follow the ROM, and have their own size
  if(const uInt16 romBanks = romBankCount(); bank >= romBanks && ramBankCount() > 0)
  {
    size = internalRamSize() / ramBankCount();
    offset = romBanks * bankSize() + (bank - romBanks) * size;
  }

  if(PC)
    code[PC >> 13U]++;
  for(uInt32 addr = 0; addr < size && offset + addr < myAccessSize; ++addr)
  {
    const Device::AccessType flags = myRomAccessBase[offset + addr];
    if(Bitmask::Enum{flags}.any_of(Device::CODE))
      code[Device::haddrIndex(flags)]++;
    // only count really accessed addresses
    else if(Bitmask::Enum{flags}.any_of(~(Device::ROW | Device::TCODE | Device::HADDR)))
      other[Device::haddrIndex(flags)]++;
  }
  const auto& count = std::ranges::max(code) > 0 ? code : other;
  // Without any access, assume the mirror which most ROMs use ($F000)
  int maxIdx = PC ? PC >> 13U : origins - 1;
  for(int idx = 0; idx < origins; ++idx)
    if(count[idx] > count[maxIdx])
      maxIdx = idx;
  return U16(U32(maxIdx) << 13U);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Cartridge::bankAddress(uInt16 bank, uInt16 PC) const
{
  const uInt16 bankSz = bankSize(bank);

  // A 16-bit cart has no mirrors, and all its windows belong to the same bank
  if(mySystem->addressBits() == 16)
  {
    const auto window = findWindow(PC);
    return window ? window->start : addressWindows().front().start;
  }

  // Smaller banks can be in any segment, so only the PC tells where
  if(PC && bankSz < 4_KB)
    return U16(PC - (PC % bankSz));

  uInt16 segment = 0;
  if(const uInt16 segments = segmentCount(); !PC && segments > 1 && bank < romBankCount())
  {
    // Use the middle of the bank, since RAM or registers can hide its ends
    const uInt32 middle = bankSz / 2;
    const auto address = addressOf(WindowSource::PROGRAM, bank * bankSize() + middle);
    if(address.valid)
      return U16(address.read - middle);

    while(segment + 1U < segments && !canMapBank(bank, segment))
      ++segment;
  }
  return U16((bankMirror(bank, PC) | 0x1000U) + segment * bankSz);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress Cartridge::addressOf(WindowSource source, uInt32 offset) const
{
  Common::RwAddress address;

  // The windows are sorted, so the last ones are the highest
  for(const auto& window: addressWindows())
    if(window.source == source && offset >= window.offset &&
       offset - window.offset < window.size)
    {
      const uInt32 addr = window.start + (offset - window.offset);

      address.valid = true;
      if(window.read)
        address.read = addr;
      if(window.write || source == WindowSource::PROGRAM)
        address.write = addr;
    }

  if(!address.valid)
    address = unmappedAddress(source, offset);

  if(address.valid)
  {
    // RAM is usually accessed in the mirror the code runs in
    const uInt16 PC = mySystem->m6502().getPC();
    const uInt16 origin = source == WindowSource::PROGRAM
      ? bankMirror(U16(offset / bankSize()))
      : (PC & 0x1000U) ? PC : 0xF000;
    const uInt32 mirror = origin & ~U32(mySystem->addressMask());

    address.read |= mirror;
    address.write |= mirror;
  }
  return address;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::RwAddress Cartridge::unmappedAddress(WindowSource source, uInt32 offset) const
{
  if(source != WindowSource::PROGRAM || bankSize() != 4_KB)
    return {};

  // RAM and registers hide the same part of each 4K bank
  const uInt16 address = 0x1000U | (offset & 0x0FFFU);
  const auto window = findWindow(address);

  return {window && window->source == WindowSource::PROGRAM, address};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessType Cartridge::getBankAccessFlags(uInt16 bank, uInt16 offset) const
{
  const size_t index = SZT(bank) * bankSize() + offset;

  return index < myAccessSize ? myRomAccessBase[index] : Device::NONE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter Cartridge::getBankAccessCounter(uInt16 bank, uInt16 offset) const
{
  const size_t index = SZT(bank) * bankSize() + offset;

  return index < myAccessSize
    ? myRomCodePeekCounter[index] + myRomDataPeekCounter[index] : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRomCodePeekCounter(ImageScope scope) const
{
  return myRomCodePeekCounter.get() + getRomCounterOffset(scope) + getRomScopeOffset(scope);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRomDataPeekCounter(ImageScope scope) const
{
  return myRomDataPeekCounter.get() + getRomCounterOffset(scope) + getRomScopeOffset(scope);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRomPokeCounter(ImageScope scope) const
{
  return myRomPokeCounter.get() + getRomCounterOffset(scope) + getRomScopeOffset(scope);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Cartridge::getRomCounterSize(ImageScope scope) const
{
  const auto it = myRomAccessSizes.find(scope);
  return (it != myRomAccessSizes.end()) ? it->second : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Cartridge::getRomCounterOffset(ImageScope scope) const
{
  const auto it = myRomAccessOffsets.find(scope);
  return (it != myRomAccessOffsets.end()) ? it->second : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Cartridge::getRomScopeOffset(ImageScope scope) const {
  const auto it = myRomOffsets.find(scope);
  return (it != myRomOffsets.end()) ? it->second : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRamCodePeekCounter() const
{
  return myRomCodePeekCounter.get() + myRamPeekAccessOffset;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRamDataPeekCounter() const
{
  return myRomDataPeekCounter.get() + myRamPeekAccessOffset;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter* Cartridge::getRamPokeCounter() const
{
  return myRomPokeCounter.get() + myRamPokeAccessOffset;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Cartridge::getRamCounterSize() const
{
  return myRamAccessSize;
}
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge::initializeRAM(ByteMSpan arr, uInt8 val) const
{
  if(randomInitialRAM())
    std::ranges::generate(arr,
      [this]{ return mySystem->randGenerator().next(); });
  else
    std::ranges::fill(arr, val);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Cartridge::initializeStartBank(uInt16 defaultBank)
{
  const int propsBank = myStartBankFromPropsFunc();

  if(randomStartBank())
    return myStartBank = mySystem->randGenerator().next() % romBankCount();
  else if(propsBank >= 0)
    return myStartBank = BSPF::clamp(propsBank, 0, romBankCount() - 1);
  else
    return myStartBank = BSPF::clamp(I32(defaultBank), 0, romBankCount() - 1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge::randomInitialRAM() const
{
  return mySettings.getBool(mySettings.getBool("dev.settings") ? "dev.ramrandom" : "plr.ramrandom");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge::randomStartBank() const
{
  return mySettings.getBool(mySettings.getBool("dev.settings") ? "dev.bankrandom" : "plr.bankrandom");
}
