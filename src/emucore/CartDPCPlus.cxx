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

#ifdef DEBUGGER_SUPPORT
  #include "Debugger.hxx"
#endif
#include "MD5.hxx"
#include "Settings.hxx"
#include "System.hxx"
#include "CartDPCPlus.hxx"
#include "exception/FatalEmulationError.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeDPCPlus::CartridgeDPCPlus(ByteSpan image, string_view md5,
                                   const Settings& settings)
  : CartridgeARM(settings, md5),
    mySize{std::min(image.size(), 32_KB)}
{
  // A forced type bypasses the detection, so the 3K driver may be missing
  if(mySize < 3_KB)
    throw std::runtime_error("CartridgeDPCPlus: invalid image size");

  // Image is always 32K, but in the case of ROM < 32K, the image is
  // copied to the end of the buffer
  // Use mySize (capped at 32K) as the length so an over-sized image can
  // never write past the 32K myImage buffer
  std::copy_n(image.data(), mySize, myImage.data() + (32_KB - mySize));
  createRomAccessArrays(24_KB);

  // Subspan for the program ROM (24K @ 3K offset; ignore first 3K)
  myProgramImage = ByteMSpan{myImage}.subspan(3_KB);

  // Subspan for the display RAM (4K @ 3K offset)
  myDisplayImage = ByteMSpan{myDPCRAM}.subspan(3_KB, 4_KB);

  // Subspan for the frequency table (1K @ 7K offset)
  myFrequencyImage = ByteSpan{myDPCRAM}.subspan(7_KB, 1_KB);

  // Create Thumbulator ARM emulator
  const bool devSettings = settings.getBool("dev.settings");
  myThumbEmulator = std::make_unique<Thumbulator>
      (reinterpret_cast<uInt16*>(myImage.data()),
       reinterpret_cast<uInt16*>(myDPCRAM.data()),
       U32(32_KB),
       0x00000C00,
       0x00000C08,
       0x40001FFC,
       devSettings ? settings.getBool("dev.thumb.trapfatal") : false,
       devSettings ? DBL(settings.getFloat("dev.thumb.cyclefactor")) : 1.0,
       Thumbulator::ConfigureFor::DPCplus,
       this);

  // Currently 4 DPC+ driver versions have been identified:
  //   17884ec14f9b1d06fe8d617a1fbdcf47  Jitter  Encore Compatible
  //   5f80b5a5adbe483addc3f6e6f1b472f8  Stable  Encore Compatible
  //   8dd73b44fd11c488326ce507cbeb19d1  Stable  NOT Encore Compatible
  //   b328dbdf787400c0f0e2b88b425872a5  Jitter  Encore Compatible
  //
  // Jitter/Stable refers to the appearance of the playfield in bB games if
  // the DFxFRACINC registers are not updated before every drawscreen.
  //
  // The default mask for DFxFRACLOW implements the Jitter behavior. This
  // changes the mask to implement the Stable behavior.
  myDriverMD5 = MD5::hash(image.first(3_KB));
  if(myDriverMD5 == "5f80b5a5adbe483addc3f6e6f1b472f8" ||
     myDriverMD5 == "8dd73b44fd11c488326ce507cbeb19d1" )
    myFractionalLowMask = 0x0F0000;

  // Store image scopes to be accessible by getImage()
  myImageScopes[ImageScope::FULL] = ByteSpan{myImage}.first(mySize);
  myImageScopes[ImageScope::PROGRAM] = myProgramImage;

  this->setInitialState();  // NOLINT(clang-analyzer-optin.cplusplus.VirtualCall)

  myPlusROM = std::make_unique<PlusROM>(mySettings);

  // Determine whether we have a PlusROM cart
  myPlusROM->initialize(ByteSpan{myImage}.first(mySize));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeDPCPlus::reset()
{
  setInitialState();

  // DPC+ always starts in bank 5
  initializeStartBank(5);

  // Upon reset we switch to the startup bank
  bank(startBank());

  CartridgeARM::reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeDPCPlus::setInitialState()
{
  // Reset various ROM and RAM locations
  myDPCRAM.fill(0);

  // Copy initial DPC display data and Frequency table state to Harmony RAM
  std::copy_n(myProgramImage.data() + 24_KB, 5_KB, myDisplayImage.begin());

  // Initialize the DPC data fetcher registers
  myTops.fill(0);
  myBottoms.fill(0);
  myFractionalIncrements.fill(0);
  myFractionalCounters.fill(0);
  myCounters.fill(0);

  // Set waveforms to first waveform entry
  myMusicWaveforms.fill(0);

  // Initialize the DPC's random number generator register (must be non-zero)
  myRandomNumber = 0x2B435044; // "DPC+"

  // Initialize various other parameters
  myFastFetch = false;
  myLDAimmediateOperandAddress = LDA_OVERRIDE_INACTIVE;
  myLDAarmCycle = 0;
  myAudioCycles = myARMCycles = 0;
  myFractionalClocks = 0.0;

  CartridgeARM::setInitialState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeDPCPlus::install(System& system)
{
  mySystem = &system;

  // Map all of the accesses to call peek and poke
  const System::PageAccess access(this, System::PageAccessType::READ);
  for(uInt16 addr = 0x1000; addr < 0x1080; addr += System::PAGE_SIZE)
    mySystem->setPageAccess(addr, access);

  // Install pages for the startup bank
  bank(startBank());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void CartridgeDPCPlus::clockRandomNumberGenerator()
{
  // Update random number generator (32-bit LFSR)
  myRandomNumber = ((myRandomNumber & (1U<<10U)) ? 0x10adab1eU: 0x00U) ^
                   ((myRandomNumber >> 11U) | (myRandomNumber << 21U));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void CartridgeDPCPlus::priorClockRandomNumberGenerator()
{
  // Update random number generator (32-bit LFSR, reversed)
  myRandomNumber = ((myRandomNumber & (1U<<31U)) ?
    ((0x10adab1eU^myRandomNumber) << 11U) | ((0x10adab1eU^myRandomNumber) >> 21U) :
    (myRandomNumber << 11U) | (myRandomNumber >> 21U));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void CartridgeDPCPlus::updateMusicModeDataFetchers()
{
  // Calculate the number of cycles since the last update
  const auto cycles = U32(mySystem->cycles() - myAudioCycles);
  myAudioCycles = mySystem->cycles();

  // Calculate the number of DPC+ OSC clocks since the last update
  const double clocks = ((20000.0 * cycles) / myClockRate) + myFractionalClocks;
  const auto wholeClocks = U32(clocks);
  myFractionalClocks = clocks - DBL(wholeClocks);

  // Let's update counters and flags of the music mode data fetchers
  if(wholeClocks > 0)
    for(auto x = 0UZ; x < myMusicCounters.size(); ++x)
      myMusicCounters[x] += myMusicFrequencies[x] * wholeClocks;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
inline void CartridgeDPCPlus::callFunction(uInt8 value)
{
  // myParameter
  const uInt16 ROMdata = (myParameter[1] << 8U) + myParameter[0];
  switch (value)
  {
    case 0: // Parameter Pointer reset
      myParameterPointer = 0;
      break;
    case 1: // Copy ROM to fetcher
    {
      const uInt16 destBase = myCounters[myParameter[2] & 0x7U];
      if(ROMdata < myProgramImage.size() && destBase < myDisplayImage.size())
      {
        const uInt32 count = std::min({
          U32(myParameter[3]),
          U32(myProgramImage.size() - ROMdata),
          U32(myDisplayImage.size() - destBase)
        });
        for(uInt32 i = 0; i < count; ++i)
          myDisplayImage[destBase + i] = myProgramImage[ROMdata + i];
      }
      myParameterPointer = 0;
      break;
    }
    case 2: // Copy value to fetcher
    {
      const uInt16 destBase = myCounters[myParameter[2] & 0x7U];
      if(destBase < myDisplayImage.size())
      {
        const uInt32 count = std::min(
          U32(myParameter[3]),
          U32(myDisplayImage.size() - destBase)
        );
        for(uInt32 i = 0; i < count; ++i)
          myDisplayImage[destBase + i] = myParameter[0];
      }
      myParameterPointer = 0;
      break;
    }
      // Call user written ARM code (most likely be C compiled for ARM)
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
        {
          FatalEmulationError::raise(e.what());
        }
      }
      break;
    default:  // reserved
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeDPCPlus::peek(uInt16 address)
{
  // Is this a PlusROM?
  if(myPlusROM->isValid())
  {
    uInt8 value = 0;
    if(myPlusROM->peekHotspot(address, value))
      return value;
  }

  address &= 0x0FFFU;

  const uInt8 peekvalue = myProgramImage[myBankOffset + address];

  // Check if we're in Fast Fetch mode and peeking the operand of an LDA #value
  if(myFastFetch && myLDAimmediateOperandAddress == address
     && mySystem->cycles() == myLDAarmCycle + 1 && peekvalue < 0x0028)
    // if #value is a read-register then we want to use that as the address
    address = peekvalue;
  myLDAimmediateOperandAddress = LDA_OVERRIDE_INACTIVE;

  if(address < 0x0028)
  {
    uInt8 result = 0;

    // Get the index of the data fetcher that's being accessed
    const uInt32 index = address & 0x07U;
    const uInt32 function = (U32(address) >> 3U) & 0x07U;

    // Update flag for selected data fetcher
    const uInt8 flag =
      ((myTops[index]-(myCounters[index] & 0x00ffU)) & 0xFFU) >
      (U32(myTops[index]-myBottoms[index]) & 0xFFU)
      ? 0xFF : 0;

    switch(function)
    {
      case 0x00:
      {
        switch(index)
        {
          case 0x00:  // RANDOM0NEXT - advance and return byte 0 of random
            clockRandomNumberGenerator();
            result = myRandomNumber & 0xFFU;
            break;

          case 0x01:  // RANDOM0PRIOR - return to prior and return byte 0 of random
            priorClockRandomNumberGenerator();
            result = myRandomNumber & 0xFFU;
            break;

          case 0x02:  // RANDOM1
            result = (myRandomNumber>>8U) & 0xFFU;
            break;

          case 0x03:  // RANDOM2
            result = (myRandomNumber>>16U) & 0xFFU;
            break;

          case 0x04:  // RANDOM3
            result = (myRandomNumber>>24U) & 0xFFU;
            break;

          case 0x05: // AMPLITUDE
          {
            // Update the music data fetchers (counter & flag)
            updateMusicModeDataFetchers();

            // using myDisplayImage[] instead of myProgramImage[] because waveforms
            // can be modified during runtime.
            const uInt32 i =
                myDisplayImage[(myMusicWaveforms[0] << 5U) + (myMusicCounters[0] >> 27U)] +
                myDisplayImage[(myMusicWaveforms[1] << 5U) + (myMusicCounters[1] >> 27U)] +
                myDisplayImage[(myMusicWaveforms[2] << 5U) + (myMusicCounters[2] >> 27U)];

            result = U8(i);
            break;
          }

          case 0x06:  // reserved
          case 0x07:  // reserved
            break;

          default:
            break;
        }
        break;
      }

      // DFxDATA - display data read
      case 0x01:
      {
        result = myDisplayImage[myCounters[index]];
        myCounters[index] = (U32(myCounters[index]) + 0x1) & 0x0fffU;
        break;
      }

      // DFxDATAW - display data read AND'd w/flag ("windowed")
      case 0x02:
      {
        result = myDisplayImage[myCounters[index]] & flag;
        myCounters[index] = (U32(myCounters[index]) + 0x1) & 0x0fffU;
        break;
      }

      // DFxFRACDATA - display data read w/fractional increment
      case 0x03:
      {
        result = myDisplayImage[myFractionalCounters[index] >> 8U];
        myFractionalCounters[index] = (myFractionalCounters[index] + myFractionalIncrements[index]) & 0x0fffffU;
        break;
      }

      case 0x04:
      {
        switch (index)
        {
          case 0x00:  // DF0FLAG
          case 0x01:  // DF1FLAG
          case 0x02:  // DF2FLAG
          case 0x03:  // DF3FLAG
          {
            result = flag;
            break;
          }
          case 0x04:  // reserved
          case 0x05:  // reserved
          case 0x06:  // reserved
          case 0x07:  // reserved
            break;
          default:
            break;
        }
        break;
      }

      default:
      {
        result = 0;
      }
    }

    return result;
  }
  else
  {
    // Switch banks if necessary
    switch(address)
    {
      case 0x0FF6:
        // Set the current bank to the first 4k bank
        bank(0);
        break;

      case 0x0FF7:
        // Set the current bank to the second 4k bank
        bank(1);
        break;

      case 0x0FF8:
        // Set the current bank to the third 4k bank
        bank(2);
        break;

      case 0x0FF9:
        // Set the current bank to the fourth 4k bank
        bank(3);
        break;

      case 0x0FFA:
        // Set the current bank to the fifth 4k bank
        bank(4);
        break;

      case 0x0FFB:
        // Set the current bank to the last 4k bank
        bank(5);
        break;

      default:
        break;
    }

    if(myFastFetch && peekvalue == 0xA9)
    {
      myLDAimmediateOperandAddress = address + 1;
      myLDAarmCycle = mySystem->cycles();
    }

    return peekvalue;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeDPCPlus::peekOob(uInt16 address)
{
  return myProgramImage[myBankOffset + (address & 0x0FFFU)];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::poke(uInt16 address, uInt8 value)
{
  // Is this a PlusROM?
  if(myPlusROM->isValid() && myPlusROM->pokeHotspot(address, value))
    return true;

  address &= 0x0FFFU;

  if((address >= 0x0028) && (address < 0x0080))
  {
    // Get the index of the data fetcher that's being accessed
    const uInt32 index = address & 0x07U;
    const uInt32 function = (U32(address - 0x28) >> 3U) & 0x0fU;

    switch(function)
    {
      // DFxFRACLOW - fractional data pointer low byte
      case 0x00:
        myFractionalCounters[index] =
          (myFractionalCounters[index] & myFractionalLowMask) | (U32(value) << 8U);
        break;

      // DFxFRACHI - fractional data pointer high byte
      case 0x01:
        myFractionalCounters[index] = ((U16(value) & 0x0FU) << 16U) |
                                       (myFractionalCounters[index] & 0x00ffffU);
        break;

      //DFxFRACINC - Fractional Increment amount
      case 0x02:
        myFractionalIncrements[index] = value;
        myFractionalCounters[index] = myFractionalCounters[index] & 0x0FFF00U;
        break;

      // DFxTOP - set top of window (for reads of DFxDATAW)
      case 0x03:
        myTops[index] = value;
        break;

      // DFxBOT - set bottom of window (for reads of DFxDATAW)
      case 0x04:
        myBottoms[index] = value;
        break;

      // DFxLOW - data pointer low byte
      case 0x05:
        myCounters[index] = (myCounters[index] & 0x0F00U) | value;
        break;

      // Control registers
      case 0x06:
        switch (index)
        {
          case 0x00:  // FASTFETCH - turns on LDA #<DFxDATA mode of value is 0
            myFastFetch = (value == 0);
            break;

          case 0x01:  // PARAMETER - set parameter used by CALLFUNCTION (not all functions use the parameter)
            if(myParameterPointer < 8)
              myParameter[myParameterPointer++] = value;
            break;

          case 0x02:  // CALLFUNCTION
            callFunction(value);
            break;

          case 0x03:  // reserved
          case 0x04:  // reserved
            break;

          case 0x05:  // WAVEFORM0
          case 0x06:  // WAVEFORM1
          case 0x07:  // WAVEFORM2
            myMusicWaveforms[index - 5] = value & 0x7fU;
            break;
          default:
            break;
        }
        break;

      // DFxPUSH - Push value into data bank
      case 0x07:
      {
        myCounters[index] = (U32(myCounters[index]) - 0x1) & 0x0fffU;
        myDisplayImage[myCounters[index]] = value;
        break;
      }

      // DFxHI - data pointer high byte
      case 0x08:
      {
        myCounters[index] = ((U16(value) & 0x0FU) << 8U) | (myCounters[index] & 0x00ffU);
        break;
      }

      case 0x09:
      {
        switch (index)
        {
          case 0x00:  // RRESET - Random Number Generator Reset
          {
            myRandomNumber = 0x2B435044; // "DPC+"
            break;
          }
          case 0x01:  // RWRITE0 - update byte 0 of random number
          {
            myRandomNumber = (myRandomNumber & 0xFFFFFF00) | value;
            break;
          }
          case 0x02:  // RWRITE1 - update byte 1 of random number
          {
            myRandomNumber = (myRandomNumber & 0xFFFF00FF) | (U32(value)<<8U);
            break;
          }
          case 0x03:  // RWRITE2 - update byte 2 of random number
          {
            myRandomNumber = (myRandomNumber & 0xFF00FFFF) | (U32(value)<<16U);
            break;
          }
          case 0x04:  // RWRITE3 - update byte 3 of random number
          {
            myRandomNumber = (myRandomNumber & 0x00FFFFFFU) | (U32(value)<<24U);
            break;
          }
          case 0x05:  // NOTE0
          case 0x06:  // NOTE1
          case 0x07:  // NOTE2
            myMusicFrequencies[index-5] = getUInt32(myFrequencyImage.data(), value << 2U);
            break;
          default:
            break;
        }
        break;
      }

      // DFxWRITE - write into data bank
      case 0x0a:
      {
        myDisplayImage[myCounters[index]] = value;
        myCounters[index] = (U32(myCounters[index]) + 0x1) & 0x0fffU;
        break;
      }

      default:
        break;
    }
  }
  else
  {
    // Switch banks if necessary
    switch(address)
    {
      case 0x0FF6:
        // Set the current bank to the first 4k bank
        bank(0);
        break;

      case 0x0FF7:
        // Set the current bank to the second 4k bank
        bank(1);
        break;

      case 0x0FF8:
        // Set the current bank to the third 4k bank
        bank(2);
        break;

      case 0x0FF9:
        // Set the current bank to the fourth 4k bank
        bank(3);
        break;

      case 0x0FFA:
        // Set the current bank to the fifth 4k bank
        bank(4);
        break;

      case 0x0FFB:
        // Set the current bank to the last 4k bank
        bank(5);
        break;

      default:
        break;
    }
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::pokeOob(uInt16 address, uInt8 value)
{
  // The registers can be changed by the user, but skip the hotspots
  const uInt16 romAddress = address & 0x0FFFU;

  return romAddress >= 0x0028 && romAddress < 0x0080 && poke(address, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::bank(uInt16 bank, uInt16)
{
  // Remember what bank we're in
  // Constrain to a valid bank so a corrupt bank value (e.g. from a
  // tampered save state) can never offset myProgramImage[] out of bounds
  myBankOffset = U32(bank % romBankCount()) << 12U;

  // Setup the page access methods for the current bank
  System::PageAccess access(this, System::PageAccessType::READ);

  // Map Program ROM image into the system
  for(uInt16 addr = 0x1080; addr < 0x2000; addr += System::PAGE_SIZE)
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
uInt16 CartridgeDPCPlus::getBank(uInt16) const
{
  return myBankOffset >> 12U;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeDPCPlus::romBankCount() const
{
  return 6;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge::AddressWindows CartridgeDPCPlus::addressWindows() const
{
  // The registers hide the start of the bank
  return {
    {0x1000, 0x80},
    {0x1080, 0xF80, WindowSource::PROGRAM, myBankOffset + 0x80U, true, false}
  };
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::patch(uInt16 address, uInt8 value)
{
  address &= 0x0FFFU;

  // For now, we ignore attempts to patch the DPC address space
  if(address >= 0x0080)
  {
    myProgramImage[myBankOffset + (address & 0x0FFFU)] = value;
    return myBankChanged = true;
  }
  else
    return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 CartridgeDPCPlus::internalRamGetValue(uInt16 addr) const
{
  if(addr < internalRamSize())
    return myDPCRAM[addr];
  else
    return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::save(Serializer& out) const
{
  try
  {
    // Indicates which bank is currently active
    out.putShort(myBankOffset);

    // Harmony RAM
    out.putByteArray(myDPCRAM);

    // The top registers for the data fetchers
    out.putByteArray(myTops);

    // The bottom registers for the data fetchers
    out.putByteArray(myBottoms);

    // The counter registers for the data fetchers
    out.putShortArray(myCounters);

    // The counter registers for the fractional data fetchers
    out.putIntArray(myFractionalCounters);

    // The fractional registers for the data fetchers
    out.putByteArray(myFractionalIncrements);

    // The Fast Fetcher Enabled flag
    out.putBool(myFastFetch);
    out.putShort(myLDAimmediateOperandAddress);
    out.putLong(myLDAarmCycle);

    // Control Byte to update
    out.putByteArray(myParameter);

    // The music counters
    out.putIntArray(myMusicCounters);

    // The music frequencies
    out.putIntArray(myMusicFrequencies);

    // The music waveforms
    out.putShortArray(myMusicWaveforms);

    // The random number generator register
    out.putInt(myRandomNumber);

    // Get system cycles and fractional clocks
    out.putLong(myAudioCycles);
    out.putDouble(myFractionalClocks);

    // Clock info for Thumbulator
    out.putLong(myARMCycles);

    CartridgeARM::save(out);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeDPCPlus::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartridgeDPCPlus::load(Serializer& in)
{
  try
  {
    // Indicates which bank is currently active
    myBankOffset = in.getShort();

    // Harmony RAM
    in.getByteArray(myDPCRAM);

    // The top registers for the data fetchers
    in.getByteArray(myTops);

    // The bottom registers for the data fetchers
    in.getByteArray(myBottoms);

    // The counter registers for the data fetchers
    in.getShortArray(myCounters);
    // Counters are 12-bit in hardware and index the 4K display image; mask so
    // a corrupt save file can't index out of bounds (in peek() or the poke()
    // write path, which uses the counter before re-masking it)
    for(auto& counter: myCounters)
      counter &= 0x0fffU;

    // The counter registers for the fractional data fetchers
    in.getIntArray(myFractionalCounters);
    // Fractional counters are 20-bit; (counter >> 8) indexes the display image
    for(auto& counter: myFractionalCounters)
      counter &= 0x0fffffU;

    // The fractional registers for the data fetchers
    in.getByteArray(myFractionalIncrements);

    // The Fast Fetcher Enabled flag
    myFastFetch = in.getBool();
    myLDAimmediateOperandAddress = in.getShort();
    myLDAarmCycle = in.getLong();

    // Control Byte to update
    in.getByteArray(myParameter);

    // The music mode counters for the data fetchers
    in.getIntArray(myMusicCounters);

    // The music mode frequency addends for the data fetchers
    in.getIntArray(myMusicFrequencies);

    // The music waveforms
    in.getShortArray(myMusicWaveforms);
    // Waveforms are 7-bit; (waveform << 5) indexes the display image
    for(auto& waveform: myMusicWaveforms)
      waveform &= 0x7fU;

    // The random number generator register
    myRandomNumber = in.getInt();

    // Get audio cycles and fractional clocks
    myAudioCycles = in.getLong();
    myFractionalClocks = in.getDouble();

    // Clock info for Thumbulator
    myARMCycles = in.getLong();

    CartridgeARM::load(in);
  }
  catch(...)
  {
    cerr << "ERROR: CartridgeDPCPlus::load\n";
    return false;
  }

  // Now, go to the current bank
  bank(myBankOffset >> 12U);

  return true;
}
