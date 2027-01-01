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

#include <cstring>

#ifdef DEBUGGER_SUPPORT
  #include "Debugger.hxx"
  #include "CartCDFWidget.hxx"
  #include "CartCDFInfoWidget.hxx"
#endif

#include "Settings.hxx"
#include "System.hxx"
#include "CartCDF.hxx"
#include "exception/FatalEmulationError.hxx"

namespace {
  constexpr bool FAST_FETCH_ON(uInt8 mode)    { return (mode & 0x0FU) == 0; }
  constexpr bool DIGITAL_AUDIO_ON(uInt8 mode) { return (mode & 0xF0U) == 0; }

  Thumbulator::ConfigureFor thumulatorConfiguration(CartridgeCDF::CDFSubtype subtype)
  {
    switch (subtype) {
      using enum CartridgeCDF::CDFSubtype;
      case CDF0:      return Thumbulator::ConfigureFor::CDF;
      case CDF1:      return Thumbulator::ConfigureFor::CDF1;
      case CDFJ:      return Thumbulator::ConfigureFor::CDFJ;
      case CDFJplus:  return Thumbulator::ConfigureFor::CDFJplus;
      default:        std::unreachable();
    }
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeCDF::CartridgeCDF(ByteSpan image, string_view md5,
                           const Settings& settings)
  : CartridgeARM(settings, md5)
{
  // Copy the ROM image into my buffer; the smallest type uses 32K
  const size_t romSize = std::min(image.size(), 512_KB);
  myImage.assign(std::max(romSize, 32_KB), 0);
  std::copy_n(image.data(), romSize, myImage.data());

  // Detect cart version
  setupVersion();

  // The lowest 2K is not accessible to the debugger
  createRomAccessArrays(isCDFJplus() ? myImage.size() - 2_KB : 28_KB);

  // Subspan for the program ROM
  // which starts after the 2K driver (and 2K C Code for CDF)
  // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer)
  myProgramImage = ByteMSpan{myImage}.subspan(isCDFJplus() ? 2_KB : 4_KB);

  // Subspan for the CDF driver in RAM
  myDriverImage = ByteMSpan{myRAM};

  // Subspan for the display RAM (starts after 2K driver)
  myDisplayImage = ByteMSpan{myRAM}.subspan(2_KB);

  // C addresses
  uInt32 cBase = 0, cStart = 0, cStack = 0;
  if (isCDFJplus()) {
    cBase = getUInt32(myImage.data(), 0x17F8) & 0xFFFFFFFE;    // C Base Address
    cStart = cBase;                                           // C Start Address
    cStack = getUInt32(myImage.data(), 0x17F4);                // C Stack
  } else {
    cBase = 0x800;          // C Base Address
    cStart = 0x808;         // C Start Address (skip ARM header)
    cStack = 0x40001FFC;    // C Stack
  }

  // Create Thumbulator ARM emulator
  const bool devSettings = settings.getBool("dev.settings");
  myThumbEmulator = std::make_unique<Thumbulator>(
    reinterpret_cast<uInt16*>(myImage.data()),
    reinterpret_cast<uInt16*>(myRAM.data()),
    U32(myImage.size()),
    cBase, cStart, cStack,
    devSettings ? settings.getBool("dev.thumb.trapfatal") : false,
    devSettings ? DBL(settings.getFloat("dev.thumb.cyclefactor")) : 1.0,
    thumulatorConfiguration(myCDFSubtype),
    this);

  // Store image scopes to be accessible by getImage()
  myImageScopes[ImageScope::FULL] = myImage;
  myImageScopes[ImageScope::PROGRAM] = myProgramImage;

  this->setInitialState();  // NOLINT(clang-analyzer-optin.cplusplus.VirtualCall)

  myPlusROM = std::make_unique<PlusROM>(mySettings);

  // Determine whether we have a PlusROM cart
  myPlusROM->initialize(myImage);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCDF::reset()
{
  initializeRAM(ByteMSpan{myRAM}.subspan(2_KB));

  // CDF always starts in bank 6, CDFJ+ in bank 0
  initializeStartBank(isCDFJplus() ? 0 : 6);

  myAudioCycles = myARMCycles = 0;
  myFractionalClocks = 0.0;

  setInitialState();

  // Upon reset we switch to the startup bank
  bank(startBank());

  CartridgeARM::reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCDF::setInitialState()
{
  // Copy initial CDF driver to Harmony RAM
  std::copy_n(myImage.data(), 2_KB, myDriverImage.begin());

  myMusicWaveformSize.fill(27);

  // Assuming mode starts out with Fast Fetch off and 3-Voice music,
  // need to confirm with Chris
  myMode = 0xFF;

  myBankOffset = myJMPoperandAddress = 0;
  myFastJumpActive = myFastJumpStream = 0;
  myLDAXYimmediateOperandAddress = LDAXY_OVERRIDE_INACTIVE;

  CartridgeARM::setInitialState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCDF::install(System& system)
{
  mySystem = &system;

  // Map all of the accesses to call peek and poke
  const System::PageAccess access(this, System::PageAccessType::READ);
  for(uInt16 addr = 0x1000; addr < 0x1040; addr += System::PAGE_SIZE)
    mySystem->setPageAccess(addr, access);

  // Install pages for the startup bank
  bank(startBank());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void CartridgeCDF::updateMusicModeDataFetchers()
{
  // Calculate the number of cycles since the last update
  const auto cycles = U32(mySystem->cycles() - myAudioCycles);
  myAudioCycles = mySystem->cycles();

  // Calculate the number of CDF OSC clocks since the last update
  const double clocks = ((20000.0 * cycles) / myClockRate) + myFractionalClocks;
  const auto wholeClocks = U32(clocks);
  myFractionalClocks = clocks - DBL(wholeClocks);

  // Let's update counters and flags of the music mode data fetchers
  if(wholeClocks > 0)
    for(auto x = 0UZ; x < myMusicCounters.size(); ++x)
      myMusicCounters[x] += myMusicFrequencies[x] * wholeClocks;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
inline void CartridgeCDF::callFunction(uInt8 value)
{
  switch (value)
  {
    // Call user written ARM code (will most likely be C compiled for ARM)
    case 254: // call with IRQ driven audio, no special handling needed at this
              // time for Stella as ARM code "runs in zero 6507 cycles".
    case 255: // call without IRQ driven audio
      try {
        auto cycles = U32(mySystem->cycles() - myARMCycles);

        myARMCycles = mySystem->cycles();
        myThumbEmulator->run(cycles, value == 254);
        updateCycles(cycles);
      }
      catch(const std::runtime_error& e) {
        if(!mySystem->autodetectMode())
          FatalEmulationError::raise(e.what());
      }
      break;
    default:
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeCDF::peek(uInt16 address)
{
  // Is this a PlusROM?
  if(myPlusROM->isValid())
  {
    uInt8 value = 0;
    if(myPlusROM->peekHotspot(address, value))
      return value;
  }

  address &= 0x0FFFU;
  uInt8 peekvalue = myProgramImage[myBankOffset + address];

  // implement JMP FASTJMP which fetches the destination address from stream 33
  if (myFastJumpActive
      && myJMPoperandAddress == address)
  {
    --myFastJumpActive;
    ++myJMPoperandAddress;

    uInt32 pointer = getDatastreamPointer(myFastJumpStream);
    uInt8 value = 0;
    if (isCDFJplus()) {
      const uInt32 idx = pointer >> 16U;
      value = (idx < myDisplayImage.size()) ? myDisplayImage[idx] : 0;
      pointer += 0x00010000;  // always increment by 1
    } else {
      value = myDisplayImage[ pointer >> 20U ];
      pointer += 0x00100000;  // always increment by 1
    }

    setDatastreamPointer(myFastJumpStream, pointer);

    return value;
  }

  // test for JMP FASTJUMP where FASTJUMP = $0000
  if (FAST_FETCH_ON(myMode)
      && peekvalue == 0x4C
      && (myProgramImage[myBankOffset + address+1] & myFastjumpStreamIndexMask) == 0
      && myProgramImage[myBankOffset + address+2] == 0)
  {
    myFastJumpActive = 2; // return next two peeks from datastream 31
    myJMPoperandAddress = address + 1;
    myFastJumpStream = myProgramImage[myBankOffset + address+1] + JUMPSTREAM_BASE;
    return peekvalue;
  }

  myJMPoperandAddress = 0;

  // Do a FAST FETCH LDA# if:
  //  1) in Fast Fetch mode
  //  2) peeking the operand of an LDA # instruction
  //  3) peek value is between myDSfetcherOffset and myDSfetcherOffset+34 inclusive
  bool fastfetch = false;
  if (myFastFetcherOffset)
    fastfetch = (FAST_FETCH_ON(myMode) && myLDAXYimmediateOperandAddress == address
                 && mySystem->cycles() == myLDAXYarmCycle + 1
                 && peekvalue >= myRAM[myFastFetcherOffset]
                 && peekvalue <= myRAM[myFastFetcherOffset]+myAmplitudeStream);
  else
    fastfetch = (FAST_FETCH_ON(myMode) && myLDAXYimmediateOperandAddress == address
                 && mySystem->cycles() == myLDAXYarmCycle + 1
                 && peekvalue <= myAmplitudeStream);
  if (fastfetch)
  {
    myLDAXYimmediateOperandAddress = LDAXY_OVERRIDE_INACTIVE;
    if (myFastFetcherOffset)
      peekvalue -= myRAM[myFastFetcherOffset]; // normalize peekvalue to 0 - 35
    if (peekvalue == myAmplitudeStream)
    {
      updateMusicModeDataFetchers();

      if (DIGITAL_AUDIO_ON(myMode))
      {
        // retrieve packed sample (max size is 2K, or 4K of unpacked data)

        const uInt32 sampleaddress = getSample() + (myMusicCounters[0] >> (isCDFJplus() ? 13U : 21U));

        // get sample value from ROM or RAM
        if (sampleaddress < myImage.size())
          peekvalue = myImage[sampleaddress];
        else if (sampleaddress >= 0x40000000 && sampleaddress < 0x40008000) // check for RAM
          peekvalue = myRAM[sampleaddress - 0x40000000];
        else
          peekvalue = 0;

        // make sure current volume value is in the lower nybble
        if ((myMusicCounters[0] & (1U<<(isCDFJplus() ? 12U : 20U))) == 0)
          peekvalue >>= 4U;
        peekvalue &= 0x0fU;
      }
      else
      {
        // myMusicCounters/myMusicWaveformSize can grow or be corrupted (via
        // save states, or a driver that simply doesn't reset the counter
        // often enough) beyond what getWaveform()'s own bounding accounts
        // for. Real hardware would alias into the Harmony RAM chip rather
        // than fault, so wrap into myDisplayImage rather than fabricate a
        // value; the shift is also clamped since 32+ is UB.
        const auto waveformSample = [this](uInt8 index) -> uInt8 {
          const uInt8 shift = std::min<uInt8>(myMusicWaveformSize[index], 31);
          const uInt64 idx = U64(getWaveform(index)) + (myMusicCounters[index] >> shift);
          return myDisplayImage[idx % myDisplayImage.size()];
        };
        peekvalue = waveformSample(0) + waveformSample(1) + waveformSample(2);
      }
      return peekvalue;
    }
    else
    {
      return readFromDatastream(peekvalue);
    }
  }
  myLDAXYimmediateOperandAddress = LDAXY_OVERRIDE_INACTIVE;

  // Switch banks if necessary
  switch(address)
  {
    case 0x0FF4:
      bank(isCDFJplus() ? 0 : 6);
      break;

    case 0x0FF5:
      bank(isCDFJplus() ? 1 : 0);
      break;

    case 0x0FF6:
      bank(isCDFJplus() ? 2 : 1);
      break;

    case 0x0FF7:
      bank(isCDFJplus() ? 3 : 2);
      break;

    case 0x0FF8:
      bank(isCDFJplus() ? 4 : 3);
      break;

    case 0x0FF9:
      bank(isCDFJplus() ? 5 : 4);
      break;

    case 0x0FFA:
      bank(isCDFJplus() ? 6 : 5);
      break;

    case 0x0FFB:
      bank(isCDFJplus() ? 0 : 6);
      break;

    default:
      break;
  }

  if (FAST_FETCH_ON(myMode) &&
      ((peekvalue == 0xA9) ||
       (myLDXenabled && peekvalue == 0xA2 ) ||
       (myLDYenabled && peekvalue == 0xA0)))
  {
    myLDAXYimmediateOperandAddress = address + 1;
    myLDAXYarmCycle = mySystem->cycles();
  }

  return peekvalue;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeCDF::peekOob(uInt16 address)
{
  return myProgramImage[myBankOffset + (address & 0x0FFFU)];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::poke(uInt16 address, uInt8 value)
{
  return pokeImpl<false>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::pokeOob(uInt16 address, uInt8 value)
{
  return pokeImpl<true>(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
bool CartridgeCDF::pokeImpl(uInt16 address, uInt8 value)
{
  uInt32 pointer = 0;

  if constexpr(!oob)
  {
    // Is this a PlusROM?
    if(myPlusROM->isValid() && myPlusROM->pokeHotspot(address, value))
      return true;
  }

  address &= 0x0FFFU;

  // The hotspots for bankswitching follow the registers
  if constexpr(oob)
    if(address >= 0x0FF4)
      return false;

  switch(address)
  {
    case 0x0FF0:   // DSWRITE
      pointer = getDatastreamPointer(COMMSTREAM);
      if (isCDFJplus()) {
        const uInt32 idx = pointer >> 16U;
        if (idx < myDisplayImage.size())
          myDisplayImage[idx] = value;
        pointer += 0x00010000;  // always increment by 1 when writing
      } else {
        myDisplayImage[ pointer >> 20U ] = value;
        pointer += 0x00100000;  // always increment by 1 when writing
      }
      setDatastreamPointer(COMMSTREAM, pointer);
      break;

    case 0x0FF1:   // DSPTR
      pointer = getDatastreamPointer(COMMSTREAM);
      pointer <<= 8U;
      if (isCDFJplus()) {
        pointer &= 0xff000000;
        pointer |= (U32(value) << 16U);
      } else {
        pointer &= 0xf0000000;
        pointer |= (U32(value) << 20U);
      }
      setDatastreamPointer(COMMSTREAM, pointer);
      break;

    case 0x0FF2:   // SETMODE
      myMode = value;
      break;

    case 0x0FF3:   // CALLFN
      callFunction(value);
      break;

    case 0x0FF4:
      bank(isCDFJplus() ? 0 : 6);
      break;

    case 0x0FF5:
      bank(isCDFJplus() ? 1 : 0);
      break;

    case 0x0FF6:
      bank(isCDFJplus() ? 2 : 1);
      break;

    case 0x0FF7:
      bank(isCDFJplus() ? 3 : 2);
      break;

    case 0x0FF8:
      bank(isCDFJplus() ? 4 : 3);
      break;

    case 0x0FF9:
      bank(isCDFJplus() ? 5 : 4);
      break;

    case 0x0FFA:
      bank(isCDFJplus() ? 6 : 5);
      break;

    case 0x0FFB:
      bank(isCDFJplus() ? 0 : 6);
      break;

    default:
      break;
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::bank(uInt16 bank, uInt16)
{
  // Remember what bank we're in
  // Constrain to a valid bank so a corrupt bank value (e.g. from a
  // tampered save state) can never offset myProgramImage[] out of bounds
  myBankOffset = U32(bank % romBankCount()) << 12U;

  // Setup the page access methods for the current bank
  System::PageAccess access(this, System::PageAccessType::READ);

  // Map Program ROM image into the system
  for(uInt16 addr = 0x1040; addr < 0x2000; addr += System::PAGE_SIZE)
  {
    access.romAccessBase = &myRomAccessBase[myBankOffset + (addr & 0x0FFFU)];
    access.romCodePeekCounter = &myRomCodePeekCounter[myBankOffset + (addr & 0x0FFFU)];
    access.romDataPeekCounter = &myRomDataPeekCounter[myBankOffset + (addr & 0x0FFFU)];
    access.romPokeCounter = &myRomPokeCounter[myBankOffset + (addr & 0x0FFFU)];
    mySystem->setPageAccess(addr, access);
  }
  return myBankChanged = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeCDF::getBank(uInt16) const
{
  return myBankOffset >> 12U;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeCDF::romBankCount() const
{
  return 7;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeCDF::addressWindows() const
{
  // The registers hide the start of the bank
  return {
    {0x1000, 0x40},
    {0x1040, 0xFC0, WindowSource::PROGRAM, myBankOffset + 0x40U, true, false}
  };
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::patch(uInt16 address, uInt8 value)
{
  address &= 0x0FFFU;

  // For now, we ignore attempts to patch the CDF address space
  if(address >= 0x0040)
  {
    myProgramImage[myBankOffset + (address & 0x0FFFU)] = value;
    return myBankChanged = true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::thumbCallback(uInt8 function, uInt32 value1, uInt32 value2)
{
  // Functions 0-3 use value1 as a music-voice index.  It arrives directly from
  // an ARM register, so reject out-of-range values to avoid indexing the
  // fixed-size music arrays out of bounds.
  if(value1 >= myMusicFrequencies.size())
    return 0;

  switch(function)
  {
    case 0:
      // _SetNote - set the note/frequency
      myMusicFrequencies[value1] = value2;
      break;

    case 1:
      // _ResetWave - reset counter,
      // used to make sure digital samples start from the beginning
      myMusicCounters[value1] = 0;
      break;

    case 2:
      // _GetWavePtr - return the counter
      return myMusicCounters[value1];

    case 3:
      // _SetWaveSize - set size of waveform buffer
      myMusicWaveformSize[value1] = value2;
      break;

    default:
      break;
  }

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::armBranch(uInt32 pc, Thumbulator& core)
{
  // The CDF driver exposes a 32-bit ARM subroutine interface; the entry
  // addresses differ between the original CDF driver and the later
  // CDF1/CDFJ/CDFJ+ drivers.  The address tested is +4 due to pipelining.
  static constexpr uInt32 ExitCustom = 0x0000083a;

  if(myCDFSubtype == CDFSubtype::CDF0)
  {
    // CDF driver, subroutine interface starts at 0x000006e0
    static constexpr uInt32
        SetNote     = 0x000006e2 + 4,
        ResetWave   = 0x000006e6 + 4,
        GetWavePtr  = 0x000006ea + 4,
        SetWaveSize = 0x000006ee + 4;

    switch(pc)
    {
      case SetNote:
        thumbCallback(0, core.reg(2), core.reg(3));
        return true;

      case ResetWave:
        thumbCallback(1, core.reg(2), 0);
        return true;

      case GetWavePtr:
        core.setReg(2, thumbCallback(2, core.reg(2), 0));
        return true;

      case SetWaveSize:
        thumbCallback(3, core.reg(2), core.reg(3));
        return true;

      case ExitCustom:
        // exiting Custom ARM code, returning to CDF Driver control
        return false;

      default:
        // run Custom ARM code, then stop
        thumbCallback(255, 0, 0);
        return false;
    }
  }
  else
  {
    // CDF1/CDFJ/CDFJ+ driver, subroutine interface starts at 0x00000750
    static constexpr uInt32
        SetNote     = 0x00000752 + 4,
        ResetWave   = 0x00000756 + 4,
        GetWavePtr  = 0x0000075a + 4,
        SetWaveSize = 0x0000075e + 4;
    const uInt32 fc = core.flashCycles();

    switch(pc)
    {
      case SetNote:
        thumbCallback(0, core.reg(2), core.reg(3));
        // approximated cycles
        core.incArmCycles(fc + 1);      // this instruction
        core.incArmCycles(6);           // ARM code NoteStore
        core.incArmCycles(2 + fc + 2);  // ARM code ReturnC
        return true;

      case ResetWave:
        thumbCallback(1, core.reg(2), 0);
        // approximated cycles
        core.incArmCycles(fc + 1);      // this instruction
        core.incArmCycles(6 + fc + 2);  // ARM code ResetWaveStore
        core.incArmCycles(2 + fc + 2);  // ARM code ReturnC
        return true;

      case GetWavePtr:
        core.setReg(2, thumbCallback(2, core.reg(2), 0));
        // approximated cycles
        core.incArmCycles(fc + 1);      // this instruction
        core.incArmCycles(6 + fc + 2);  // ARM code WavePtrFetch
        core.incArmCycles(2 + fc + 2);  // ARM code ReturnC
        return true;

      case SetWaveSize:
        thumbCallback(3, core.reg(2), core.reg(3));
        // approximated cycles
        core.incArmCycles(fc + 1);          // this instruction
        core.incArmCycles(18 + fc * 3 + 2); // ARM code WaveSizeStore
        core.incArmCycles(2 + fc + 2);      // ARM code ReturnC
        return true;

      case ExitCustom:
        // exiting Custom ARM code, returning to CDFJ Driver control
        return false;

      default:
        // run Custom ARM code, then stop
        thumbCallback(255, 0, 0);
        return false;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeCDF::internalRamGetValue(uInt16 addr) const
{
  return (addr < internalRamSize()) ? myRAM[addr] : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::save(Serializer& out) const
{
  try
  {
    // Indicates which bank is currently active
    out.putShort(myBankOffset);

    // Indicates current mode
    out.putByte(myMode);

    // State of FastJump
    out.putByte(myFastJumpActive);

    // operand addresses
    out.putShort(myLDAXYimmediateOperandAddress);
    out.putLong(myLDAXYarmCycle);
    out.putShort(myJMPoperandAddress);

    // Harmony RAM
    out.putByteArray(myRAM);

    // Audio info
    out.putIntArray(myMusicCounters);
    out.putIntArray(myMusicFrequencies);
    out.putByteArray(myMusicWaveformSize);

    // Save cycles and clocks
    out.putLong(myAudioCycles);
    out.putDouble(myFractionalClocks);
    out.putLong(myARMCycles);

    CartridgeARM::save(out);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeCDF::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::load(Serializer& in)
{
  try
  {
    // Indicates which bank is currently active
    myBankOffset = in.getShort();

    // Indicates current mode
    myMode = in.getByte();

    // State of FastJump
    myFastJumpActive = in.getByte();

    // Address of LDA # operand
    myLDAXYimmediateOperandAddress = in.getShort();
    myLDAXYarmCycle = in.getLong();
    myJMPoperandAddress = in.getShort();

    // Harmony RAM
    in.getByteArray(myRAM);

    // Audio info
    in.getIntArray(myMusicCounters);
    in.getIntArray(myMusicFrequencies);
    in.getByteArray(myMusicWaveformSize);

    // Get cycles and clocks
    myAudioCycles = in.getLong();
    myFractionalClocks = in.getDouble();
    myARMCycles = in.getLong();

    CartridgeARM::load(in);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeCDF::load\n";
    return false;
  }

  // Now, go to the current bank
  bank(myBankOffset >> 12U);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::getDatastreamPointer(uInt8 index) const
{
  return getUInt32(myRAM.data(), myDatastreamBase + index * 4);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCDF::setDatastreamPointer(uInt8 index, uInt32 value)
{
  putUInt32(myRAM.data(), myDatastreamBase + index * 4, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::getDatastreamIncrement(uInt8 index) const
{
  return getUInt32(myRAM.data(), myDatastreamIncrementBase + index * 4);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::getWaveform(uInt8 index) const
{
  uInt32 result = getUInt32(myRAM.data(), myWaveformBase + index * 4);

  result -= (0x40000000 + U32(2_KB));

  if (!isCDFJplus()) {
    if (result >= 4096)
      result &= 4095U;
  } else {
    if (result >= myDisplayImage.size())
      result = 0;
  }
  return result;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::getSample()
{
  return getUInt32(myRAM.data(), myWaveformBase);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::getWaveformSize(uInt8 index) const
{
  return myMusicWaveformSize[index];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeCDF::readFromDatastream(uInt8 index)
{
  // Pointers are stored as:
  // PPPFF---
  //
  // Increments are stored as
  // ----IIFF
  //
  // P = Pointer
  // I = Increment
  // F = Fractional

  uInt32 pointer = getDatastreamPointer(index);
  const uInt16 increment = getDatastreamIncrement(index);

  uInt8 value = 0;
  if (isCDFJplus())
  {
    const uInt32 idx = pointer >> 16U;
    value = (idx < myDisplayImage.size()) ? myDisplayImage[idx] : 0;
    pointer += (increment << 8U);
  }
  else
  {
    value = myDisplayImage[ pointer >> 20U ];
    pointer += (increment << 12U);
  }

  setDatastreamPointer(index, pointer);
  return value;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// params:
//  - searchValue: uInt32 value to search for; assumes it is on a DWORD boundary
//
// returns:
//  - offset in image where value was found
//  - 0xFFFFFFFF if not found
uInt32 CartridgeCDF::scanCDFDriver(uInt32 searchValue)
{
  if (myImage.size() >= 2048)
  {
    for (int i = 0; i < 2048; i += 4)
      if (getUInt32(myImage.data(), i) == searchValue)
        return i;
  }
  return 0xFFFFFFFF;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeCDF::setupVersion()
{
  // CDFJ+ detection
  if (myImage.size() < 2048)
    return;  // can't detect version, leave defaults

  if (const uInt32 cdfjOffset = scanCDFDriver(0x53554c50); // offset of CDFJPlus ID
      cdfjOffset != 0xFFFFFFFF &&                               // Plus
      getUInt32(myImage.data(), cdfjOffset+4) == 0x4a464443 &&   // CDFJ
      getUInt32(myImage.data(), cdfjOffset+8) == 0x00000001) {   // V1
    myCDFSubtype = CDFSubtype::CDFJplus;
    myAmplitudeStream = 0x23;
    myFastjumpStreamIndexMask = 0xfe;
    myDatastreamBase = 0x0098;
    myDatastreamIncrementBase = 0x0124;
    myFastFetcherOffset = 0;
    myWaveformBase = 0x01b0;

    for (int i = 0; i < 2048; i += 4)
    {
      const uInt32 cdfjValue = getUInt32(myImage.data(), i);
      if (cdfjValue == 0x135200A2)
        myLDXenabled = true;
      if (cdfjValue == 0x135200A0)
        myLDYenabled = true;

      // search for Fast Fetcher Offset (default is 0)
      if ((cdfjValue & 0xFFFFFF00) == 0xE2422000)
        myFastFetcherOffset = i;
    }

    return;
  }

  uInt8 subversion = 0;
  for (uInt32 i = 0; i < 2048; i += 4)
  {
    // CDF signature occurs 3 times in a row, i+3 (+7 or +11) is version
    if (myImage[i+0] == 0x43 && myImage[i + 4] == 0x43 && myImage[i + 8] == 0x43 && // C
        myImage[i+1] == 0x44 && myImage[i + 5] == 0x44 && myImage[i + 9] == 0x44 && // D
        myImage[i+2] == 0x46 && myImage[i + 6] == 0x46 && myImage[i +10] == 0x46)   // F
    {
      subversion = myImage[i+3];
      break;
    }
  }

  switch (subversion)
  {
    case 0x4a:
      myCDFSubtype = CDFSubtype::CDFJ;

      myAmplitudeStream = 0x23;
      myFastjumpStreamIndexMask = 0xfe;
      myDatastreamBase = 0x0098;
      myDatastreamIncrementBase = 0x0124;
      myWaveformBase = 0x01b0;

      break;

    case 0:
      myCDFSubtype = CDFSubtype::CDF0;

      myAmplitudeStream = 0x22;
      myFastjumpStreamIndexMask = 0xff;
      myDatastreamBase = 0x06e0;
      myDatastreamIncrementBase = 0x0768;
      myWaveformBase = 0x07f0;

      break;

    default:
      myCDFSubtype = CDFSubtype::CDF1;

      myAmplitudeStream = 0x22;
      myFastjumpStreamIndexMask = 0xff;
      myDatastreamBase = 0x00a0;
      myDatastreamIncrementBase = 0x0128;
      myWaveformBase = 0x01b0;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartridgeCDF::name() const
{
  switch(myCDFSubtype)
  {
    case CDFSubtype::CDF0:      return "CartridgeCDF0";
    case CDFSubtype::CDF1:      return "CartridgeCDF1";
    case CDFSubtype::CDFJ:      return "CartridgeCDFJ";
    case CDFSubtype::CDFJplus:  return "CartridgeCDFJ+";
    default:                    return "Cart unknown";
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeCDF::isCDFJplus() const
{
  return (myCDFSubtype == CDFSubtype::CDFJplus);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::ramSize() const
{
  return U32(isCDFJplus() ? 32_KB : 8_KB);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 CartridgeCDF::romSize() const
{
  return U32(isCDFJplus() ? myImage.size() : 32_KB);
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
  CartDebugWidget* CartridgeCDF::debugWidget(GuiObject* boss,
      const GUI::Font& lfont, const GUI::Font& nfont)
  {
    return new CartridgeCDFWidget(boss, lfont, nfont, *this);
  }

  CartDebugWidget* CartridgeCDF::infoWidget(GuiObject* boss,
      const GUI::Font& lfont, const GUI::Font& nfont)
  {
    return new CartridgeCDFInfoWidget(boss, lfont, nfont, *this);
  }
#endif
