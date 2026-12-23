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

#include "Console.hxx"
#include "Settings.hxx"
#include "Switches.hxx"
#include "System.hxx"
#include "Base.hxx"

#include "M6532.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
M6532::M6532(const ConsoleIO& console, const Settings& settings)
  : myConsole{console},
    mySettings{settings}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::reset()
{
  static constexpr std::array<uInt8, 128> RAM_7800 = {
    0xA9, 0x00, 0xAA, 0x85, 0x01, 0x95, 0x03, 0xE8, 0xE0, 0x2A, 0xD0, 0xF9, 0x85, 0x02, 0xA9, 0x04,
    0xEA, 0x30, 0x23, 0xA2, 0x04, 0xCA, 0x10, 0xFD, 0x9A, 0x8D, 0x10, 0x01, 0x20, 0xCB, 0x04, 0x20,
    0xCB, 0x04, 0x85, 0x11, 0x85, 0x1B, 0x85, 0x1C, 0x85, 0x0F, 0xEA, 0x85, 0x02, 0xA9, 0x00, 0xEA,
    0x30, 0x04, 0x24, 0x03, 0x30, 0x09, 0xA9, 0x02, 0x85, 0x09, 0x8D, 0x12, 0xF1, 0xD0, 0x1E, 0x24,
    0x02, 0x30, 0x0C, 0xA9, 0x02, 0x85, 0x06, 0x8D, 0x18, 0xF1, 0x8D, 0x60, 0xF4, 0xD0, 0x0E, 0x85,
    0x2C, 0xA9, 0x08, 0x85, 0x1B, 0x20, 0xCB, 0x04, 0xEA, 0x24, 0x02, 0x30, 0xD9, 0xA9, 0xFD, 0x85,
    0x08, 0x6C, 0xFC, 0xFF, 0xEA, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
  };

  // Initialize the 128 bytes of memory
  const bool devSettings = mySettings.getBool("dev.settings");
  if(mySettings.getString(devSettings ? "dev.console" : "plr.console") == "7800")
    std::ranges::copy(RAM_7800, myRAM.begin());
  else if(mySettings.getBool(devSettings ? "dev.ramrandom" : "plr.ramrandom"))
    std::ranges::generate(myRAM, [this]{ return mySystem->randGenerator().next(); });
  else
    myRAM.fill(0);

  myTimer = mySystem->randGenerator().next() & 0xffU;
  myDivider = 1024;
  myDividerShift = 10;
  mySubTimer = 0;
  myWrappedThisCycle = false;

  mySetTimerCycle = myLastCycle = 0;

  // Zero the I/O registers
  myDDRA = myDDRB = myOutA = myOutB = 0x00;

  // Zero the timer registers
  myOutTimer.fill(0x00);

  // Zero the interrupt flag register and mark D7 as invalid
  myInterruptFlag = 0x00;

  // Edge-detect set to negative (high to low)
  myEdgeDetectPositive = false;

  myPA7Sync1 = true;
  myPA7LastStable = true;

  // Let the controllers know about the reset
  bindToControllers();
  myLeftPort->reset();
  myRightPort->reset();

#ifdef DEBUGGER_SUPPORT
  createAccessBases();
#endif  // DEBUGGER_SUPPORT
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::update()
{
  // Update entire port state
  myLeftPort->update();
  myRightPort->update();
  myConsole.switches().update();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::bindToControllers()
{
  myLeftPort = &myConsole.leftController();
  myRightPort = &myConsole.rightController();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool M6532::samplePA7Raw() const
{
  // If PA7 configured as output, RIOT drives the line
  if(myDDRA & 0x80U) [[unlikely]]
    return (myOutA & 0x80U) != 0;

  // Otherwise sample external input
  return myLeftPort->getPin(Controller::DigitalPin::Four);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void M6532::updatePA7EdgeDetect()
{
  // --------------------------------------------------------------------------
  // Synchronizer model:
  //
  // raw input -> sync1 -> sync2 -> edge detector
  //
  // This approximates hardware flip-flop synchronization and prevents
  // controller jitter or frame-rate dependent edge artifacts.
  // --------------------------------------------------------------------------

  // Simple 2-stage synchronizer (cheap, stable, deterministic)
  const bool stablePA7 = myPA7Sync1;
  myPA7Sync1 = samplePA7Raw();

  // Detect transition on the stable (post-sync) signal only
  const bool edge = (myPA7LastStable != stablePA7) &&
                    (stablePA7 == myEdgeDetectPositive);

  if(edge) [[unlikely]]
    myInterruptFlag |= PA7Bit;

  myPA7LastStable = stablePA7;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::updateEmulation()
{
  const uInt64 currentCycle = mySystem->cycles();
  auto cycles = U32(currentCycle - myLastCycle);
  const uInt32 subTimer = mySubTimer;

  // Guard against further state changes if the debugger alread forwarded emulation
  // state (in particular myWrappedThisCycle)
  if(cycles == 0) [[unlikely]] return;

  myWrappedThisCycle = false;
  mySubTimer = (cycles + mySubTimer) & (myDivider - 1);

  if((myInterruptFlag & TimerBit) == 0) [[likely]]
  {
    const uInt32 timerTicks = (cycles + subTimer) >> myDividerShift;

    if(timerTicks > myTimer) [[unlikely]]
    {
      cycles -= ((U32(myTimer) + 1) << myDividerShift) - subTimer;

      myWrappedThisCycle = cycles == 0;
      myTimer = 0xFF;
      myInterruptFlag |= TimerBit;
    }
    else
    {
      myTimer -= timerTicks;
      cycles = 0;
    }
  }

  if((myInterruptFlag & TimerBit) != 0) [[unlikely]]
  {
    myTimer = (myTimer - cycles) & 0xFFU;
    myWrappedThisCycle = myTimer == 0xFF;
  }

  myLastCycle = currentCycle;

#ifdef DEBUGGER_SUPPORT
  myTimWrappedOnRead = myTimWrappedOnWrite = false;
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::install(System& system)
{
  installDelegate(system, *this);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::installDelegate(System& system, Device& device)
{
  // Remember which system I'm installed in
  mySystem = &system;

  // All accesses are to the given device
  const System::PageAccess access(&device, System::PageAccessType::READWRITE);

  // Map all peek/poke to mirrors of RIOT address space to this class
  // That is, all mirrors of ZP RAM ($80 - $FF) and IO ($280 - $29F) in the
  // lower 4K of the 2600 address space are mapped here
  // The two types of addresses are differentiated in peek/poke as follows:
  //    (addr & 0x0200) == 0x0200 is IO     (A9 is 1)
  //    (addr & 0x0300) == 0x0100 is Stack  (A8 is 1, A9 is 0)
  //    (addr & 0x0300) == 0x0000 is ZP RAM (A8 is 0, A9 is 0)
  for(uInt16 addr = 0; addr < 0x1000; addr += System::PAGE_SIZE)
    if((addr & 0x0080U) == 0x0080)
      mySystem->setPageAccess(addr, access);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 M6532::peek(uInt16 addr)
{
  return peekImpl<false>(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 M6532::peekOob(uInt16 addr)
{
  return peekImpl<true>(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool oob>
FORCE_INLINE uInt8 M6532::peekImpl(uInt16 addr)
{
  updateEmulation();

  // Only accesses by the program clock the synchronizer
  if constexpr(!oob)
    updatePA7EdgeDetect();

  // A9 distinguishes I/O registers from ZP RAM
  // A9 = 1 is read from I/O
  // A9 = 0 is read from RAM
  if((addr & 0x0200U) == 0x0000) [[likely]]
    return myRAM[addr & 0x007fU];

  switch(addr & 0x07U)
  {
    case 0x00:    // SWCHA - Port A I/O Register (Joystick)
    {
      const uInt8 value = (U32(myLeftPort->read()) << 4U) | myRightPort->read();

      // Each pin is high (1) by default and will only go low (0) if either
      //  (a) External device drives the pin low
      //  (b) Corresponding bit in SWACNT = 1 and SWCHA = 0
      // Thanks to A. Herbert for this info
      return (U32(myOutA) | ~U32(myDDRA)) & value;
    }

    case 0x01:    // SWACNT - Port A Data Direction Register
    {
      return myDDRA;
    }

    case 0x02:    // SWCHB - Port B I/O Register (Console switches)
    {
      // Sample the console switches at the current position within the input
      // window so a momentary Select/Reset press is seen between reads
      return (U32(myOutB) | ~U32(myDDRB)) &
             (U32(myConsole.switches().read(mySystem->cycles())) | myDDRB);
    }

    case 0x03:    // SWBCNT - Port B Data Direction Register
    {
      return myDDRB;
    }

    case 0x04:    // INTIM - Timer Output
    case 0x06:
    {
      if constexpr(!oob)
      {
        // Timer Flag is always cleared when accessing INTIM
        if(!myWrappedThisCycle)
          myInterruptFlag &= ~U32(TimerBit);
      #ifdef DEBUGGER_SUPPORT
        myTimWrappedOnRead = myWrappedThisCycle;
        myTimReadCycles += 7;
      #endif
      }
      return myTimer;
    }

    case 0x05:    // TIMINT/INSTAT - Interrupt Flag
    case 0x07:
    {
      const uInt8 result = myInterruptFlag;
      if constexpr(!oob)
      {
        // PA7 Flag is always cleared after accessing TIMINT
        myInterruptFlag &= ~U32(PA7Bit);
      #ifdef DEBUGGER_SUPPORT
        myTimReadCycles += 7;
      #endif
      }
      return result;
    }

    default:
      std::unreachable();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool M6532::pokeOob(uInt16 addr, uInt8 value)
{
  // I/O writes act as the program's would, but RAM can be changed silently
  if((addr & 0x0200U) != 0x0000)
    return poke(addr, value);

  myRAM[addr & 0x007fU] = value;
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool M6532::poke(uInt16 addr, uInt8 value)
{
  updateEmulation();
  updatePA7EdgeDetect();

  // A9 distinguishes I/O registers from ZP RAM
  // A9 = 1 is write to I/O
  // A9 = 0 is write to RAM
  if((addr & 0x0200U) == 0x0000) [[likely]]
  {
    myRAM[addr & 0x007fU] = value;
    return true;
  }

  // A2 distinguishes I/O registers from the timer
  // A2 = 1 is write to timer
  // A2 = 0 is write to I/O
  if((addr & 0x04U) != 0)
  {
    // A4 = 1 is write to TIMxT (x = 1, 8, 64, 1024)
    // A4 = 0 is write to edge detect control
    if((addr & 0x10U) != 0)
      setTimerRegister(value, addr & 0x03U);  // A1A0 determines interval
    else
      myEdgeDetectPositive = addr & 0x01U;    // A0 determines direction
  }
  else
  {
    switch(addr & 0x03U)
    {
      case 0:     // SWCHA - Port A I/O Register (Joystick)
        myOutA = value;
        setPinState(true);
        break;

      case 1:     // SWACNT - Port A Data Direction Register
        myDDRA = value;
        setPinState(false);
        break;

      case 2:     // SWCHB - Port B I/O Register (Console switches)
        myOutB = value;
        break;

      case 3:     // SWBCNT - Port B Data Direction Register
        myDDRB = value;
        break;

      default:
        std::unreachable();
    }
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::setTimerRegister(uInt8 value, uInt8 interval)
{
  static constexpr std::array<uInt32, 4> divider = { 1, 8, 64, 1024 };
  static constexpr std::array<uInt8,  4> dividerShift = { 0, 3, 6, 10 };

  myDivider = divider[interval];
  myDividerShift = dividerShift[interval];
  myOutTimer[interval] = value;

  myTimer = value;
  mySubTimer = myDivider - 1;

  // Interrupt timer flag is cleared (and invalid) when writing to the timer
  if(!myWrappedThisCycle)
    myInterruptFlag &= ~U32(TimerBit);
#ifdef DEBUGGER_SUPPORT
  myTimWrappedOnWrite = myWrappedThisCycle;
#endif

  mySetTimerCycle = mySystem->cycles();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::setPinState(bool swcha)
{
  /*
    When a bit in the DDR is set as input, +5V is placed on its output
    pin.  When it's set as output, either +5V or 0V (depending on the
    contents of SWCHA) will be placed on the output pin.
    The standard macros for the AtariVox and SaveKey use this fact to
    send data to the port.  This is represented by the following algorithm:

      if(DDR bit is input)       set output as 1
      else if(DDR bit is output) set output as bit in ORA
  */
  const uInt8 ioport = U32(myOutA) | ~U32(myDDRA);

  myLeftPort->write (Controller::DigitalPin::One,   ioport & 0b00010000U);
  myLeftPort->write (Controller::DigitalPin::Two,   ioport & 0b00100000U);
  myLeftPort->write (Controller::DigitalPin::Three, ioport & 0b01000000U);
  myLeftPort->write (Controller::DigitalPin::Four,  ioport & 0b10000000U);
  myRightPort->write(Controller::DigitalPin::One,   ioport & 0b00000001U);
  myRightPort->write(Controller::DigitalPin::Two,   ioport & 0b00000010U);
  myRightPort->write(Controller::DigitalPin::Three, ioport & 0b00000100U);
  myRightPort->write(Controller::DigitalPin::Four,  ioport & 0b00001000U);

  if(swcha)
  {
    myLeftPort->controlWrite(ioport);
    myRightPort->controlWrite(ioport);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool M6532::save(Serializer& out) const
{
  try
  {
    out.putByteArray(myRAM);

    out.putInt(myTimer);
    out.putInt(mySubTimer);
    out.putInt(myDivider);
    out.putBool(myWrappedThisCycle);
    out.putLong(myLastCycle);
    out.putLong(mySetTimerCycle);
  #ifdef DEBUGGER_SUPPORT
    out.putInt(myTimReadCycles);
    out.putBool(myTimWrappedOnRead);
    out.putBool(myTimWrappedOnWrite);
    out.putLong(myBusyRateTimReadCycles);
  #endif

    out.putByte(myDDRA);
    out.putByte(myDDRB);
    out.putByte(myOutA);
    out.putByte(myOutB);

    out.putByte(myInterruptFlag);
    out.putBool(myEdgeDetectPositive);
    out.putBool(myPA7Sync1);
    out.putBool(myPA7LastStable);

    out.putByteArray(myOutTimer);
  }
  catch(...)
  {
    cerr << "ERROR: M6532::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool M6532::load(Serializer& in)
{
  try
  {
    in.getByteArray(myRAM);

    myTimer = in.getInt();
    mySubTimer = in.getInt();
    myDivider = in.getInt();
    // myDivider must be one of the four legal timer intervals; anything else
    // (e.g. 0) corrupts myDividerShift (shift-by-255) and the (myDivider - 1)
    // bit masks used on the hot path
    if(myDivider != 1 && myDivider != 8 && myDivider != 64 && myDivider != 1024)
      return false;
    myDividerShift = U8(std::bit_width(myDivider) - 1);
    myWrappedThisCycle = in.getBool();
    myLastCycle = in.getLong();
    mySetTimerCycle = in.getLong();
  #ifdef DEBUGGER_SUPPORT
    myTimReadCycles = in.getInt();
    myTimWrappedOnRead = in.getBool();
    myTimWrappedOnWrite = in.getBool();
    myBusyRateTimReadCycles = in.getLong();
  #endif

    myDDRA = in.getByte();
    myDDRB = in.getByte();
    myOutA = in.getByte();
    myOutB = in.getByte();

    myInterruptFlag = in.getByte();
    myEdgeDetectPositive = in.getBool();
    myPA7Sync1 = in.getBool();
    myPA7LastStable = in.getBool();

    in.getByteArray(myOutTimer);
  }
  catch(...)
  {
    cerr << "ERROR: M6532::load\n";
    return false;
  }

  return true;
}

#ifdef DEBUGGER_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 M6532::intim()
{
  updateEmulation();

  return myTimer;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 M6532::timint()
{
  updateEmulation();

  return myInterruptFlag;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Int32 M6532::intimClocks()
{
  updateEmulation();

  // This method is similar to intim(), except instead of giving the actual
  // INTIM value, it will give the current number of CPU clocks since the last
  // TIMxxT write

  return ((myInterruptFlag & TimerBit) != 0) ? 1 : (myDivider - mySubTimer);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 M6532::timerClocks() const
{
  return U32(mySystem->cycles() - mySetTimerCycle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::createAccessBases()
{
  myRAMAccessBase.fill(Device::NONE);
  myStackAccessBase.fill(Device::NONE);
  myIOAccessBase.fill(Device::NONE);
  myRAMCodePeekCounter.fill(0);
  myRAMDataPeekCounter.fill(0);
  myRAMPokeCounter.fill(0);
  myStackPeekCounter.fill(0);
  myStackPokeCounter.fill(0);
  myIOPeekCounter.fill(0);
  myIOPokeCounter.fill(0);
  myZPAccessDelay.fill(ZP_DELAY);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessType M6532::getAccessFlags(uInt16 address) const
{
  if(address & IO_BIT)
    return myIOAccessBase[address & IO_MASK];
  else if(address & STACK_BIT)
    return myStackAccessBase[address & STACK_MASK];
  else
    return myRAMAccessBase[address & RAM_MASK];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::setAccessFlags(uInt16 address, Device::AccessType flags)
{
  // ignore none flag
  if(flags != Device::NONE)
  {
    if(address & IO_BIT)
      myIOAccessBase[address & IO_MASK] |= flags;
    else
    {
      // The first access, either by direct RAM or stack access is assumed as initialization
      if(myZPAccessDelay[address & RAM_MASK])
        myZPAccessDelay[address & RAM_MASK]--;
      else if(address & STACK_BIT)
        myStackAccessBase[address & STACK_MASK] |= flags;
      else
        myRAMAccessBase[address & RAM_MASK] |= flags;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void M6532::increaseAccessCounter(uInt16 address, Device::AccessType flag)
{
  const bool isWrite = (flag == Device::WRITE);
  if(address & IO_BIT)
  {
    if(isWrite)
      myIOPokeCounter[address & IO_MASK]++;
    else
      myIOPeekCounter[address & IO_MASK]++;
  }
  else
  {
    static_assert(STACK_MASK == RAM_MASK, "Mask mismatch");
    const uInt16 maskedAddr = address & RAM_MASK;
    // The first access, either by direct RAM or stack access is assumed as initialization
    if(myZPAccessDelay[maskedAddr])
      myZPAccessDelay[maskedAddr]--;
    else
    {
      if(isWrite)
      {
        if(address & STACK_BIT)
          myStackPokeCounter[maskedAddr]++;
        // The stack accesses will also be counted in myRAMPokeCounter
        // and must later be subtracted if needed
        myRAMPokeCounter[maskedAddr]++;
      }
      else
      {
        if(address & STACK_BIT)
          myStackPeekCounter[maskedAddr]++;
        // The stack accesses will also be counted in myRAMCodePeekCounter
        // or myRAMDataPeekCounter and must later be subtracted if needed
        if(flag == Device::CODE)
          myRAMCodePeekCounter[maskedAddr]++;
        else
          myRAMDataPeekCounter[maskedAddr]++;
      }
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string M6532::getAccessCounters() const
{
  string out;

  // Helper: append one address+counter entry
  const auto addEntry = [&out](uInt16 addr, Device::AccessCounter counter) {
    out += std::format("{},{}, ",
      Common::Base::toString(addr, Common::Base::Fmt::_16_4),
      Common::Base::toString(counter, Common::Base::Fmt::_10_8));
  };

  // Helper: append a labeled section
  const auto addSection = [&](string_view label, uInt16 baseAddr,
                              uInt16 size, const auto& counters)
  {
    out += label;
    out += '\n';
    for(uInt16 addr = 0x00; addr < size; ++addr)
      addEntry(addr | baseAddr, counters[addr]);
    out += '\n';
  };

  // Create temporary access counter buffers with the stack subtracted from the RAM accesses
  // (because we have counted stack accesses in both)
  static_assert(RAM_SIZE == STACK_SIZE, "Size mismatch");
  std::array<Device::AccessCounter, SZT(RAM_SIZE)> ramPeekCounterWOStack{};
  std::array<Device::AccessCounter, SZT(RAM_SIZE)> ramPokeCounterWOStack{};
  for (unsigned int i = 0; i < RAM_SIZE; i++)
  {
    ramPeekCounterWOStack[i] = myRAMCodePeekCounter[i] + myRAMDataPeekCounter[i] - myStackPeekCounter[i];
    ramPokeCounterWOStack[i] = myRAMPokeCounter[i] - myStackPokeCounter[i];
  }

  addSection("RAM reads:\n",   0x080, RAM_SIZE,   ramPeekCounterWOStack);
  addSection("RAM writes:\n",  0x080, RAM_SIZE,   ramPokeCounterWOStack);
  addSection("Stack reads:\n", 0x180, STACK_SIZE, myStackPeekCounter);
  addSection("Stack writes:\n",0x180, STACK_SIZE, myStackPokeCounter);
  addSection("IO reads:\n",    0x280, IO_SIZE,    myIOPeekCounter);
  addSection("IO writes:\n",   0x280, IO_SIZE,    myIOPokeCounter);

  return out;
}

#endif  // DEBUGGER_SUPPORT
