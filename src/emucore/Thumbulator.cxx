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

//============================================================================
// This class provides Thumb emulation code ("Thumbulator")
//    by David Welch (dwelch@dwelch.com)
// Modified by Fred Quimby
// Code is public domain and used with the author's consent
//============================================================================

// NOLINTBEGIN(bugprone-signed-bitwise)

#include "bspf.hxx"
#include "Base.hxx"
#include "ThumbBusDelegate.hxx"
#include "Thumbulator.hxx"

using Common::Base;

// Uncomment the following to enable specific functionality
// WARNING!!! This slows the runtime to a crawl
// #define THUMB_DISS
// #define THUMB_DBUG

namespace {
#ifdef THUMB_CYCLE_COUNT
  // Cycles for a data access to a peripheral register, including the bus wait
  // states (measured on LPC2103 hardware with VPBDIV = 1)
  constexpr uInt32 PERIPHERAL_CYCLES = 6;

  // 6507 cycles needed by the driver to start and end an ARM call
  constexpr double DRIVER_CYCLES = 3.1;

  // While the ARM code runs, the 6507 executes NOPs, followed by a JMP
  // (from the CDF driver source; exact for all CDF and DPC+ calls measured)
  uInt32 stallCycles(double armCycles)
  {
    return 2 * (U32((armCycles + DRIVER_CYCLES) / 2) + 1) + 3;
  }
#endif

  // Disassembly/debug output, formatted only when the matching toggle is on.
  // The std::format call lives in a discarded if-constexpr branch of a template,
  // so when disabled nothing is built; the format string is still validated at
  // compile time via std::format_string's consteval check.
#ifdef THUMB_DISS
  constexpr bool THUMB_DISS_ENABLED = true;
#else
  constexpr bool THUMB_DISS_ENABLED = false;
#endif
  template<typename... Args>
  void doDiss(std::ostringstream& msg, std::format_string<Args...> fmt, Args&&... args)
  {
    if constexpr(THUMB_DISS_ENABLED)
      msg << std::format(fmt, std::forward<Args>(args)...);
  }
#ifdef THUMB_DBUG
  constexpr bool THUMB_DBUG_ENABLED = true;
#else
  constexpr bool THUMB_DBUG_ENABLED = false;
#endif
  template<typename... Args>
  void doDbug(std::ostringstream& msg, std::format_string<Args...> fmt, Args&&... args)
  {
    if constexpr(THUMB_DBUG_ENABLED)
      msg << std::format(fmt, std::forward<Args>(args)...);
  }

  constexpr uInt32 CONV_DATA(uInt32 d) {
    if constexpr(std::endian::native == std::endian::big)
      return (((d & 0xFFFF)>>8) | ((d & 0xFFFF)<<8)) & 0xFFFF;
    else
      return d & 0xFFFF;
  }
  constexpr uInt32 CONV_RAMROM(uInt32 d) {
    if constexpr(std::endian::native == std::endian::big)
      return ((d>>8) | (d<<8)) & 0xFFFF;
    else
      return d;
  }

#ifdef THUMB_STATS
  constexpr bool THUMB_STATS_ENABLED = true;
#else
  constexpr bool THUMB_STATS_ENABLED = false;
#endif

  // The checked accesses also do the logging and statistics
  constexpr bool FAST_ACCESS = !THUMB_DBUG_ENABLED && !THUMB_STATS_ENABLED;

  FORCE_INLINE void thumbStat(uInt32& stat)
  {
    if constexpr(THUMB_STATS_ENABLED)
      ++stat;
  }

}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::Thumbulator(const uInt16* rom_ptr, uInt16* ram_ptr, uInt32 rom_size,
                         uInt32 c_base, uInt32 c_start, uInt32 c_stack,
                         bool traponfatal, double cyclefactor,
                         Thumbulator::ConfigureFor configurefor,
                         ThumbBusDelegate* bus)
  : rom{rom_ptr},
    romSize{rom_size},
    cBase{c_base},
    cStart{c_start},
    cStack{c_stack},
    decodedRom{std::make_unique<Op[]>(romSize / 2)},
    // +1: a slot for decodeInstructionWord()'s uncached (RAM-resident code) path,
    // whose pc falls outside [0, romSize); see execute()
    decodedParam{std::make_unique<uInt32[]>(romSize / 2 + 1)},
    ram{ram_ptr},
    configuration{configurefor},
    myBus{bus}
{
  for(uInt32 i = 0; i < romSize / 2; ++i)
    decodedRom[i] = decodeInstructionWord(CONV_RAMROM(rom[i]), i * 2);

  romStart = configuration == ConfigureFor::DPCplus ? 0xc00 : 0x750; // was 0x800
  romSpan = std::max(romSize, romStart) - romStart;

  switch(romSize) // CDFJ+ allows more than 8 KB RAM depending on ROM sizes
  {
    case 64_KB:
    case 128_KB:
      ramSize = 16_KB;
      break;

    case 256_KB:
    case 512_KB:
      ramSize = 32_KB;
      break;

    default: // assuming 32 KB
      ramSize = 8_KB;
      break;
  }

  setConsoleTiming(ConsoleTiming::ntsc);
  trapFatalErrors(traponfatal);
#ifdef DEBUGGER_SUPPORT
  cycleFactor(cyclefactor);
#endif
  reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
bool Thumbulator::runLoop()
{
  do
  {
    if(execute<COUNT>())
      return true;
    if(_stats.instructions > 500000) // way more than would otherwise be possible
      throw std::runtime_error("instructions > 500000");
  }
  while(_countCycles == COUNT);

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// NOLINTNEXTLINE(modernize-use-string-view): THUMB_DISS/THUMB_DBUG below return a real built string
string Thumbulator::doRun(uInt32& cycles, bool irqDrivenAudio)
{
  _irqDrivenAudio = irqDrivenAudio;
  reset();
  while(!(_countCycles ? runLoop<true>() : runLoop<false>()));

#ifdef THUMB_CYCLE_COUNT
  _totalCycles *= _armCyclesFactor;

  // The driver's 20 kHz audio interrupt takes ~16% of the time, mostly waiting
  // for the 6507 bus (measured on LPC2103 hardware, matches the driver source)
  if(_irqDrivenAudio)
    _totalCycles *= 1.187;

  //_totalCycles = 127148; // VB during Turbo start sequence
  cycles = _countCycles ? stallCycles(_totalCycles / timing_factor) : 0;
#else
  cycles = 0;
#endif
#if defined(THUMB_DISS) || defined(THUMB_DBUG)
  dump_counters();
  cout << statusMsg.view() << '\n';
  return statusMsg.str();
#else
  return "";
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::setConsoleTiming(ConsoleTiming timing)
{
  // this sets how many ticks of the Harmony/Melody clock
  // will occur per tick of the 6507 clock
  constexpr double NTSC   = 1.19318166666667;  // NTSC  6507 clock rate
  constexpr double PAL    = 1.182298;          // PAL   6507 clock rate
  constexpr double SECAM  = 1.187500;          // SECAM 6507 clock rate

  _consoleTiming = timing;
  switch(timing)
  {
    case ConsoleTiming::ntsc:   timing_factor = _chipMHz / NTSC;   break;
    case ConsoleTiming::pal:    timing_factor = _chipMHz / PAL;    break;
    case ConsoleTiming::secam:  timing_factor = _chipMHz / SECAM;  break;
    default:  break;  // satisfy compiler
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::updateTimer(uInt32 cycles)
{
#ifdef TIMER_0
  if(T0TCR & 1) // bit 0 controls timer on/off
  {
    T0TC += U32(cycles * timing_factor);
    tim0Total = tim0Start = 0;
  }
#endif
  if(T1TCR & 1) // bit 0 controls timer on/off
  {
    T1TC += U32(cycles * timing_factor);
    tim1Total = tim1Start = 0;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Thumbulator::run(uInt32& cycles, bool irqDrivenAudio)
{
  updateTimer(cycles);
  return doRun(cycles, irqDrivenAudio);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Thumbulator::fatalError(string_view opcode, uInt32 v1, string_view msg)
{
  statusMsg << "Thumb ARM emulation fatal error:\n"
            << opcode << "(" << Base::HEX8 << v1 << "), " << msg << '\n';
  dump_regs();
  if(trapOnFatal)
    throw std::runtime_error(statusMsg.str());
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Thumbulator::fatalError(string_view opcode, uInt32 v1, uInt32 v2,
                            string_view msg)
{
  statusMsg << "Thumb ARM emulation fatal error:\n"
            << opcode << "(" << Base::HEX8 << v1 << "," << v2 << "), " << msg
            << '\n';
  dump_regs();
  if(trapOnFatal)
    throw std::runtime_error(statusMsg.str());
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::dump_counters() const
{
  cout << "\n\ninstructions " << _stats.instructions << '\n';
#ifdef THUMB_STATS
  cout << "reads        " << _stats.reads << '\n'
       << "writes       " << _stats.writes << '\n'
       << "memcycles    " << (_stats.instructions + _stats.reads + _stats.writes) << '\n';
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::dump_regs()
{
  for(int cnt = 0; cnt <= 12; ++cnt)
  {
    statusMsg << "R" << std::dec << std::setfill(' ') << std::setw(2) << std::left << cnt
      << "= " << Base::HEX8 << reg_norm[cnt];
    if((cnt + 1) % 4 == 0)
      statusMsg << '\n';
    else
      statusMsg << "  ";
  }
  statusMsg << "\nSP = " << Base::HEX8 << reg_norm[13] << "  "
            << "LR = " << Base::HEX8 << reg_norm[14] << "  "
            << "PC = " << Base::HEX8 << reg_norm[15] << '\n';
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::fetch16(uInt32 addr)
{
  uInt32 data = 0;

  // Valid ROM addresses are handled in execute()
  switch(addr & 0xF0000000)
  {
    case 0x40000000: //RAM
      if(isInvalidRAM(addr))
        return fatalError("fetch16", addr, "abort");

      addr &= RAMADDMASK;
      addr >>= 1;
      data = CONV_RAMROM(ram[addr]);
      doDbug(statusMsg, "fetch16({:08x})={:04x}\n", addr, data);
      return data;

    default:  // reserved
      break;
  }
  return fatalError("fetch16", addr, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::write16Checked(uInt32 addr, uInt32 data)
{
  if(addr & 1)
    fatalError("write16", addr, "abort - misaligned");

  thumbStat(_stats.writes);
  doDbug(statusMsg, "write16({:08x},{:08x})\n", addr, data);

  switch(addr & 0xF0000000)
  {
    case 0x40000000: //RAM
      if(isInvalidRAM(addr))
      {
        fatalError("write16", addr, "abort - out of range");
        return;
      }
      if(isProtectedRAM(addr))
      {
        fatalError("write16", addr, "to driver area");
        return;
      }

      addr &= RAMADDMASK;
      addr >>= 1;
      ram[addr] = CONV_DATA(data);
      return;

    case 0xE0000000: //MAMCR
    default:
      if(addr == 0xE01FC000)
      {
        doDbug(statusMsg, "write16(MAMCR,{:08x}) *\n", data);
        if(!_lockMamcr)
          mamcr = static_cast<MamModeType>(data & 0x3);
        return;
      }
  }
  fatalError("write16", addr, data, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::write32Checked(uInt32 addr, uInt32 data)
{
  if(addr & 3)
    fatalError("write32", addr, "abort - misaligned");

  doDbug(statusMsg, "write32({:08x},{:08x})\n", addr, data);

  switch(addr & 0xF0000000)
  {
    case 0xF0000000: //halt
      dump_counters();
      throw std::runtime_error("HALT");

    case 0xE0000000: //periph
      writePeripheral(addr, data);
      return;

    case 0xD0000000: //debug
      switch(addr & 0xFF)
      {
        case 0x00:
          statusMsg << "[" << Base::HEX8 << read_register(14) << "]["
                    << addr << "] " << data << '\n';
          return;

        case 0x10:
          statusMsg << Base::HEX8 << data << '\n';
          return;

        case 0x20:
          statusMsg << Base::HEX8 << data << '\n';
          return;

        default:
          break;
      }
      return;

    case 0x40000000: //RAM
      write16Checked(addr+0, (data >>  0) & 0xFFFF);
      write16Checked(addr+2, (data >> 16) & 0xFFFF);
      return;

    default:
      break;
  }
  fatalError("write32", addr, data, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isInvalidROM(uInt32 addr) const
{
  // Also true for addresses below romStart, due to the wraparound
  return addr - romStart >= romSpan;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isInvalidRAM(uInt32 addr) const
{
  // Also true for addresses below RAMBASE, due to the wraparound
  return addr - RAMBASE >= ramSize;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isProtectedRAM(uInt32 addr)
{
  // Protected is within the driver RAM.
  // For CDF variations parts of the driver RAM are reused to hold the
  // datastream information, so are not write protected.
  // Additionally for CDFJ+ the Fast Fetcher offset is not write protected.

  if (addr < 0x40000000) return false;
  addr -= 0x40000000;

  switch(configuration) {
    case ConfigureFor::DPCplus:
      return (addr < 0x0c00) && (addr > 0x0028);

    case ConfigureFor::CDF:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x06e0) && (addr < (0x0e60 + 284)));

    case ConfigureFor::CDF1:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x00a0) && (addr < (0x00a0 + 284)));

    case ConfigureFor::CDFJ:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x0098) && (addr < (0x0098 + 292)));

    case ConfigureFor::CDFJplus:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x0098) && (addr < (0x0098 + 292))) && addr != 0x3E0;

    case ConfigureFor::BUS:
      return (addr < 0x06d8) && (addr > 0x0028);

    default:
      break;  // Stop braindead compiler from complaining
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::read16Checked(uInt32 addr)
{
  uInt32 data = 0;
  if(addr & 1)
    fatalError("read16", addr, "abort - misaligned");
  thumbStat(_stats.reads);

  switch(addr & 0xF0000000)
  {
    case 0x00000000: //ROM
      if(isInvalidROM(addr))
        return fatalError("read16", addr, "abort - out of range");

      addr &= ROMADDMASK;
      addr >>= 1;
      data = CONV_RAMROM(rom[addr]);
      doDbug(statusMsg, "read16({:08x})={:04x}\n", addr, data);
      return data;

    case 0x40000000: //RAM
      if(isInvalidRAM(addr))
        return fatalError("read16", addr, "abort - out of range");

      addr &= RAMADDMASK;
      addr >>= 1;
      data = CONV_RAMROM(ram[addr]);
      doDbug(statusMsg, "read16({:08x})={:04x}\n", addr, data);
      return data;

  #ifdef THUMB_CYCLE_COUNT
    case 0xe0000000: //peripherals
      if(addr == 0xE01FC000) //MAMCR
      {
        doDbug(statusMsg, "read32(MAMCR{})={} *", addr, U32(mamcr));
        data = U32(mamcr);
        return data;
      }
      break;

    default:
      break;
  #else
    case 0xe0000000: //peripherals
    default:
      doDbug(statusMsg, "read32(MAMCR{})={} *", addr, U32(mamcr));
      data = U32(mamcr);
      return data;
  #endif
  }
  return fatalError("read16", addr, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::read32Checked(uInt32 addr)
{
  if(addr & 3)
    fatalError("read32", addr, "abort - misaligned");

  uInt32 data = 0;
  switch(addr & 0xF0000000)
  {
    case 0x00000000: //ROM
      if(isInvalidROM(addr))
        return fatalError("read32", addr, "abort - out of range");

      data = read16Checked(addr+0);
      data |= read16Checked(addr+2) << 16;
      doDbug(statusMsg, "read32({:08x})={:08x}\n", addr, data);
      return data;

    case 0x40000000: //RAM
      if(isInvalidRAM(addr))
        return fatalError("read32", addr, "abort - out of range");

      data = read16Checked(addr+0);
      data |= read16Checked(addr+2) << 16;
      doDbug(statusMsg, "read32({:08x})={:08x}\n", addr, data);
      return data;

    case 0xE0000000:
    default:
      return readPeripheral(addr);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::read16(uInt32 addr)
{
  if(FAST_ACCESS && (addr & 1) == 0)
  {
    if(!isInvalidRAM(addr))
      return CONV_RAMROM(ram[(addr - RAMBASE) >> 1]);
    if(!isInvalidROM(addr))
      return CONV_RAMROM(rom[addr >> 1]);
  }
  return read16Checked(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::read32(uInt32 addr)
{
  if(FAST_ACCESS && (addr & 3) == 0)
  {
    const uInt16* data = nullptr;

    if(!isInvalidRAM(addr))
      data = &ram[(addr - RAMBASE) >> 1];
    else if(!isInvalidROM(addr))
      data = &rom[addr >> 1];
    if(data)
      return CONV_RAMROM(data[0]) | (CONV_RAMROM(data[1]) << 16);
  }
  return read32Checked(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::write16(uInt32 addr, uInt32 data)
{
  // RAM above the driver is never protected
  if(FAST_ACCESS && (addr & 1) == 0 && addr >= RAMBASE + DRIVERSIZE && !isInvalidRAM(addr))
    ram[(addr - RAMBASE) >> 1] = CONV_DATA(data);
  else
    write16Checked(addr, data);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::write32(uInt32 addr, uInt32 data)
{
  if(FAST_ACCESS && (addr & 3) == 0 && addr >= RAMBASE + DRIVERSIZE && !isInvalidRAM(addr))
  {
    const uInt32 idx = (addr - RAMBASE) >> 1;

    ram[idx] = CONV_DATA(data);
    ram[idx + 1] = CONV_DATA(data >> 16);
  }
  else
    write32Checked(addr, data);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::readPeripheral(uInt32 addr)
{
  // The timers must include the cycles of the current instruction's fetch
  finishFetch();

  uInt32 data = 0;
  switch(addr)
  {
  #ifdef THUMB_CYCLE_COUNT
    case 0xE01FC000: //MAMCR
      doDbug(statusMsg, "read32(MAMCR{})={} *", addr, U32(mamcr));
      data = U32(mamcr);
      return data;
  #endif

  #ifdef TIMER_0
    case 0xE0004004:  // T0TCR - Timer 0 Control Register
      data = T0TCR;
      return data;

    case 0xE0004008:  // T0TC - Timer 0 Counter
    #ifdef THUMB_CYCLE_COUNT
      if(T0TCR & 1)
        // timer is counting
        data = T0TC + (tim0Total + (_totalCycles - tim0Start)) * _armCyclesFactor;
      else
        // timer is disabled
        data = T0TC + tim0Total * _armCyclesFactor;
    #else
      data = T0TC;
    #endif
      return data;
  #endif
    case 0xE0008004:  // T1TCR - Timer 1 Control Register
      data = T1TCR;
      return data;

    case 0xE0008008:  // T1TC - Timer 1 Counter
    #ifdef THUMB_CYCLE_COUNT
      if(T1TCR & 1)
        // timer is counting
        data = T1TC + (tim1Total + (_totalCycles - tim1Start)) * _armCyclesFactor;
      else
        // timer is disabled
        data = T1TC + tim1Total * _armCyclesFactor;
    #else
      data = T1TC;
    #endif
      return data;

    case 0xE000E010:
      data = systick_ctrl;
      systick_ctrl &= (~0x00010000);
      return data;

    case 0xE000E014:
      data = systick_reload;
      return data;

    case 0xE000E018:
      data = systick_count;
      return data;
  #ifdef THUMB_CYCLE_COUNT
    case 0xE01FC100: // APBDIV
      _countCycles = true; // enabe cycle counting
      return 1; // random value
  #endif

    case 0xE000E01C:
    default:
      data = systick_calibrate;
      return data;
  }
  return fatalError("read32", addr, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::writePeripheral(uInt32 addr, uInt32 data)
{
  // The timers must include the cycles of the current instruction's fetch
  finishFetch();

  switch(addr)
  {
    case 0xE0000000:
      doDiss(statusMsg, "uart: [{}]\n", static_cast<char>(data&0xFF));
      break;
#ifdef TIMER_0
    case 0xE0004004:  // T0TCR - Timer 0 Control Register
    #ifdef THUMB_CYCLE_COUNT
      if((T0TCR ^ data) & 1)
      {
        // timer changed counter state
        if(data & 1)
          // timer switched to counting
          tim0Start = _totalCycles;
        else
          // timer switched to disabled
          tim0Total += _totalCycles - tim0Start;
      }
    #endif
      T0TCR = data;
      break;

    case 0xE0004008:  // T0TC - Timer 0 Counter
    #ifdef THUMB_CYCLE_COUNT
      tim0Start = _totalCycles;
      tim0Total = data / _armCyclesFactor;
    #endif
      T0TC = data;
      break;
#endif
    case 0xE0008004:  // T1TCR - Timer 1 Control Register
    #ifdef THUMB_CYCLE_COUNT
      if((T1TCR ^ data) & 1)
      {
        // timer changed counter state
        if(data & 1)
          // timer switched to counting (one cycle later, measured on hardware)
          tim1Start = _totalCycles + (_countCycles ? 1 : 0);
        else
          // timer switched to disabled
          tim1Total += _totalCycles - tim1Start;
      }
    #endif
      T1TCR = data;
      break;

    case 0xE0008008:  // T1TC - Timer 1 Counter
    #ifdef THUMB_CYCLE_COUNT
      tim1Start = _totalCycles;
      tim1Total = data / _armCyclesFactor;
    #endif
      T1TC = data;
      break;

    case 0xE000E010:
    {
      const uInt32 old = systick_ctrl;
      systick_ctrl = data & 0x00010007;
      if(((old & 1) == 0) && (systick_ctrl & 1))
      {
        // timer started, load count
        systick_count = systick_reload;
      }
      break;
    }

    case 0xE000E014:
      systick_reload = data & 0x00FFFFFF;
      break;

    case 0xE000E018:
      systick_count = data & 0x00FFFFFF;
      break;

    case 0xE000E01C:
      systick_calibrate = data & 0x00FFFFFF;
      break;

  #ifdef THUMB_CYCLE_COUNT
    case 0xE01FC000: //MAMCR
      doDbug(statusMsg, "write32(MAMCR,{:08x}) *\n", data);
      if(!_lockMamcr)
        mamcr = static_cast<MamModeType>(data & 0x3);
      break;
  #endif
    default:
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::read_register(uInt32 reg)
{
  reg &= 0xF;
  const uInt32 data = reg_norm[reg];
  doDbug(statusMsg, "read_register({})={:08x}\n", reg, data);
  return data;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
FORCE_INLINE void Thumbulator::write_register(uInt32 reg, uInt32 data)
{
  reg &= 0xF;
  doDbug(statusMsg, "write_register({},{:08x})\n", reg, data);
  if(reg == 15)
  {
    data &= ~1;
    thumbStat(_stats.taken);
    // Refill the pipeline ('data' is the branch target + 2)
    incNCycles<COUNT>(data - 2, AccessType::branch);
    incSCycles<COUNT>(data, AccessType::branch);
  }
  reg_norm[reg] = data;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::reg(uInt32 n)
{
  return read_register(n);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::setReg(uInt32 n, uInt32 value)
{
  if(_countCycles)
    write_register<true>(n, value);
  else
    write_register<false>(n, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::do_cvflag(uInt32 a, uInt32 b, uInt32 c)
{
  const uInt32 rc = a + b + c;

  // Carry out of bit 31, and signed overflow
  cFlag = ((a & b) | ((a | b) & ~rc)) >> 31;
  vFlag = ((a ^ rc) & (b ^ rc)) >> 31;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::Op Thumbulator::decodeInstructionWord(uint16_t inst, uInt32 pc) {
  //ADC add with carry
  if((inst & 0xFFC0) == 0x4140) return Op::adc;

  //ADD(1) small immediate two registers
  if((inst & 0xFE00) == 0x1C00 && (inst >> 6) & 0x7) return Op::add1;

  //ADD(2) big immediate one register
  if((inst & 0xF800) == 0x3000) return Op::add2;

  //ADD(3) three registers
  if((inst & 0xFE00) == 0x1800) return Op::add3;

  //ADD(4) two registers one or both high no flags
  if((inst & 0xFF00) == 0x4400) return Op::add4;

  //ADD(5) rd = pc plus immediate
  if((inst & 0xF800) == 0xA000) return Op::add5;

  //ADD(6) rd = sp plus immediate
  if((inst & 0xF800) == 0xA800) return Op::add6;

  //ADD(7) sp plus immediate
  if((inst & 0xFF80) == 0xB000) return Op::add7;

  //AND
  if((inst & 0xFFC0) == 0x4000) return Op::and_;

  //ASR(1) two register immediate
  if((inst & 0xF800) == 0x1000) return Op::asr1;

  //ASR(2) two register
  if((inst & 0xFFC0) == 0x4100) return Op::asr2;

  //B(1) conditional branch, decoded into its variants
  if((inst & 0xF000) == 0xD000)
  {
    const uInt32 op = (inst >> 8) & 0xF;
    uInt32 rb = inst & 0xFF;

    if(rb & 0x80)
      rb |= (~0U) << 8;
    rb <<= 1;
    rb += pc;
    rb += 2;
    // pc can be outside the ROM (the uncached execute() path decodes RAM-
    // resident code too); an out-of-range pc shares the one reserved slot
    // at decodedParam[romSize / 2] with the matching clamp in execute()'s
    // read, since only one uncached decode is ever in flight at a time
    decodedParam[std::min(pc / 2, romSize / 2)] = rb + 4;

    switch(op)
    {
      case 0x0: //b eq  z set
        return Op::beq;

      case 0x1: //b ne  z clear
        return Op::bne;

      case 0x2: //b cs c set
        return Op::bcs;

      case 0x3: //b cc c clear
        return Op::bcc;

      case 0x4: //b mi n set
        return Op::bmi;

      case 0x5: //b pl n clear
        return Op::bpl;

      case 0x6: //b vs v set
        return Op::bvs;

      case 0x7: //b vc v clear
        return Op::bvc;

      case 0x8: //b hi c set z clear
        return Op::bhi;

      case 0x9: //b ls c clear or z set
        return Op::bls;

      case 0xA: //b ge N == V
        return Op::bge;

      case 0xB: //b lt N != V
        return Op::blt;

      case 0xC: //b gt Z==0 and N == V
        return Op::bgt;

      case 0xD: //b le Z==1 or N != V
        return Op::ble;

      default:
        return Op::invalid;
    }
  }

  //B(2) unconditional branch
  if((inst & 0xF800) == 0xE000)
  {
    uInt32 rb = (inst >> 0) & 0x7FF;

    if(rb & (1U << 10U))
      rb |= (~0U) << 11;
    rb <<= 1;
    rb += pc;
    rb += 2;
    // pc can be outside the ROM (the uncached execute() path decodes RAM-
    // resident code too); an out-of-range pc shares the one reserved slot
    // at decodedParam[romSize / 2] with the matching clamp in execute()'s
    // read, since only one uncached decode is ever in flight at a time
    decodedParam[std::min(pc / 2, romSize / 2)] = rb + 4;

    return Op::b2;
  }

  //BIC
  if((inst & 0xFFC0) == 0x4380) return Op::bic;

  //BKPT
  if((inst & 0xFF00) == 0xBE00) return Op::bkpt;

  //BL/BLX(1) decoded into its variants
  if((inst & 0xE000) == 0xE000)
  {
    if((inst & 0x1800) == 0x1000) return Op::bl;
    else if((inst & 0x1800) == 0x1800) return Op::blx_thumb;
    else if((inst & 0x1800) == 0x0800) return Op::blx_arm;
    return Op::invalid;
  }

  //BLX(2)
  if((inst & 0xFF87) == 0x4780) return Op::blx2;

  //BX
  if((inst & 0xFF87) == 0x4700) return Op::bx;

  //CMN
  if((inst & 0xFFC0) == 0x42C0) return Op::cmn;

  //CMP(1) compare immediate
  if((inst & 0xF800) == 0x2800) return Op::cmp1;

  //CMP(2) compare register
  if((inst & 0xFFC0) == 0x4280) return Op::cmp2;

  //CMP(3) compare high register
  if((inst & 0xFF00) == 0x4500) return Op::cmp3;

  //CPS
  if((inst & 0xFFE8) == 0xB660) return Op::cps;

  //CPY copy high register
  if((inst & 0xFFC0) == 0x4600) return Op::cpy;

  //EOR
  if((inst & 0xFFC0) == 0x4040) return Op::eor;

  //LDMIA
  if((inst & 0xF800) == 0xC800) return Op::ldmia;

  //LDR(1) two register immediate
  if((inst & 0xF800) == 0x6800) return Op::ldr1;

  //LDR(2) three register
  if((inst & 0xFE00) == 0x5800) return Op::ldr2;

  //LDR(3)
  if((inst & 0xF800) == 0x4800) return Op::ldr3;

  //LDR(4)
  if((inst & 0xF800) == 0x9800) return Op::ldr4;

  //LDRB(1)
  if((inst & 0xF800) == 0x7800) return Op::ldrb1;

  //LDRB(2)
  if((inst & 0xFE00) == 0x5C00) return Op::ldrb2;

  //LDRH(1)
  if((inst & 0xF800) == 0x8800) return Op::ldrh1;

  //LDRH(2)
  if((inst & 0xFE00) == 0x5A00) return Op::ldrh2;

  //LDRSB
  if((inst & 0xFE00) == 0x5600) return Op::ldrsb;

  //LDRSH
  if((inst & 0xFE00) == 0x5E00) return Op::ldrsh;

  //LSL(1)
  if((inst & 0xF800) == 0x0000) return Op::lsl1;

  //LSL(2) two register
  if((inst & 0xFFC0) == 0x4080) return Op::lsl2;

  //LSR(1) two register immediate
  if((inst & 0xF800) == 0x0800) return Op::lsr1;

  //LSR(2) two register
  if((inst & 0xFFC0) == 0x40C0) return Op::lsr2;

  //MOV(1) immediate
  if((inst & 0xF800) == 0x2000) return Op::mov1;

  //MOV(2) two low registers
  if((inst & 0xFFC0) == 0x1C00) return Op::mov2;

  //MOV(3)
  if((inst & 0xFF00) == 0x4600) return Op::mov3;

  //MUL
  if((inst & 0xFFC0) == 0x4340) return Op::mul;

  //MVN
  if((inst & 0xFFC0) == 0x43C0) return Op::mvn;

  //NEG
  if((inst & 0xFFC0) == 0x4240) return Op::neg;

  //ORR
  if((inst & 0xFFC0) == 0x4300) return Op::orr;

  //POP
  if((inst & 0xFE00) == 0xBC00) return Op::pop;

  //PUSH
  if((inst & 0xFE00) == 0xB400) return Op::push;

  //REV
  if((inst & 0xFFC0) == 0xBA00) return Op::rev;

  //REV16
  if((inst & 0xFFC0) == 0xBA40) return Op::rev16;

  //REVSH
  if((inst & 0xFFC0) == 0xBAC0) return Op::revsh;

  //ROR
  if((inst & 0xFFC0) == 0x41C0) return Op::ror;

  //SBC
  if((inst & 0xFFC0) == 0x4180) return Op::sbc;

  //SETEND
  if((inst & 0xFFF7) == 0xB650) return Op::setend;

  //STMIA
  if((inst & 0xF800) == 0xC000) return Op::stmia;

  //STR(1)
  if((inst & 0xF800) == 0x6000) return Op::str1;

  //STR(2)
  if((inst & 0xFE00) == 0x5000) return Op::str2;

  //STR(3)
  if((inst & 0xF800) == 0x9000) return Op::str3;

  //STRB(1)
  if((inst & 0xF800) == 0x7000) return Op::strb1;

  //STRB(2)
  if((inst & 0xFE00) == 0x5400) return Op::strb2;

  //STRH(1)
  if((inst & 0xF800) == 0x8000) return Op::strh1;

  //STRH(2)
  if((inst & 0xFE00) == 0x5200) return Op::strh2;

  //SUB(1)
  if((inst & 0xFE00) == 0x1E00) return Op::sub1;

  //SUB(2)
  if((inst & 0xF800) == 0x3800) return Op::sub2;

  //SUB(3)
  if((inst & 0xFE00) == 0x1A00) return Op::sub3;

  //SUB(4)
  if((inst & 0xFF80) == 0xB080) return Op::sub4;

  //SWI SoftWare Interupt
  if((inst & 0xFF00) == 0xDF00) return Op::swi;

  //SXTB
  if((inst & 0xFFC0) == 0xB240) return Op::sxtb;

  //SXTH
  if((inst & 0xFFC0) == 0xB200) return Op::sxth;

  //TST
  if((inst & 0xFFC0) == 0x4200) return Op::tst;

  //UXTB
  if((inst & 0xFFC0) == 0xB2C0) return Op::uxtb;

  //UXTH Zero extend Halfword
  if((inst & 0xFFC0) == 0xB280) return Op::uxth;

  return Op::invalid;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
FORCE_INLINE int Thumbulator::execute()  // NOLINT(readability-function-size,
                                         // google-readability-function-size,
                                         // hicpp-function-size)
{
  uInt32 sp{0}, inst{0}, ra{0}, rb{0}, rc{0}, rm{0}, rd{0}, rn{0}, rs{0};

  uInt32 pc = read_register(15);

  const uInt32 instructionPtr = pc - 2;
  const uInt32 instructionPtr2 = instructionPtr >> 1;
  uInt32 decodedParamIdx = instructionPtr2;
  Op decodedOp{};

#ifdef THUMB_CYCLE_COUNT
  // Due to the pipeline, an instruction at 'addr' fetches the one at addr + 4
  if constexpr(COUNT)
    startFetch(instructionPtr + 4);
#endif

  if(!isInvalidROM(instructionPtr)) [[likely]]
  {
    inst = CONV_RAMROM(rom[instructionPtr2]);
    decodedOp = decodedRom[instructionPtr2];
    doDbug(statusMsg, "fetch16({:08x})={:04x}\n", instructionPtr2, inst);

  #ifdef THUMB_CYCLE_COUNT
    if constexpr(COUNT)
    {
      // Other than all other branches, conditional ones always wait for the fetch
      if((inst & 0xF000) == 0xD000)
        finishFetch();
      _fetchBX = (inst & 0xFF80) == 0x4700;
    }
  #endif
  }
  else
  {
    inst = fetch16(instructionPtr);
    if(instructionPtr < romSize)
      decodedOp = decodedRom[instructionPtr2];
    else
    {
      // Code in RAM is decoded each time, and uses the one reserved slot which
      // decodeInstructionWord() clamps its uncached writes to
      decodedOp = decodeInstructionWord(U16(inst), instructionPtr);
      decodedParamIdx = romSize / 2;
    }
  }

  pc += 2;
  reg_norm[15] = pc;
  doDiss(statusMsg, "{:08x}: {:04x} ", (pc-5), inst);

  ++_stats.instructions;

#ifdef COUNT_OPS
  ++opCount[std::to_underlying(decodedOp)];
#endif
  switch (decodedOp) {
    //ADC
    case Op::adc: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      doDiss(statusMsg, "adc r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra + rb;
      if(cFlag)
        ++rc;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      if(cFlag) do_cvflag(ra, rb, 1);
      else      do_cvflag(ra, rb, 0);
      return 0;
    }

    //ADD(1) small immediate two registers
    case Op::add1: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rb = (inst >> 6) & 0x7;
      if(rb)
      {
        doDiss(statusMsg, "adds r{},r{},#0x{:02x}\n", rd, rn, rb);
        ra = read_register(rn);
        rc = ra + rb;
        //fprintf(stderr,"0x%08X = 0x%08X + 0x%08X\n",rc,ra,rb);
        write_register<COUNT>(rd, rc);
        znFlags = rc;
        do_cvflag(ra, rb, 0);
        return 0;
      }
      else
      {
        //this is a mov
      }
      break;
    }

    //ADD(2) big immediate one register
    case Op::add2: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      doDiss(statusMsg, "adds r{},#0x{:02x}\n", rd, rb);
      ra = read_register(rd);
      rc = ra + rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(ra, rb, 0);
      return 0;
    }

    //ADD(3) three registers
    case Op::add3: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "adds r{},r{},r{}\n", rd, rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra + rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(ra, rb, 0);
      return 0;
    }

    //ADD(4) two registers one or both high no flags
    case Op::add4: {
      if((inst >> 6) & 3)
      {
        //UNPREDICTABLE
      }
      rd  = (inst >> 0) & 0x7;
      rd |= (inst >> 4) & 0x8;
      rm  = (inst >> 3) & 0xF;
      doDiss(statusMsg, "add r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra + rb;
      if(rd == 15)
      {
        if((rc & 1) == 0)
          fatalError("add pc", pc, rc, " produced an arm address");

        //rc &= ~1; //write_register may f this as well
        rc += 2;  //The program counter is special
      }
      //fprintf(stderr,"0x%08X = 0x%08X + 0x%08X\n",rc,ra,rb);
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //ADD(5) rd = pc plus immediate
    case Op::add5: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      rb <<= 2;
      doDiss(statusMsg, "add r{},PC,#0x{:02x}\n", rd, rb);
      ra = read_register(15);
      rc = (ra & (~3U)) + rb;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //ADD(6) rd = sp plus immediate
    case Op::add6: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      rb <<= 2;
      doDiss(statusMsg, "add r{},SP,#0x{:02x}\n", rd, rb);
      ra = read_register(13);
      rc = ra + rb;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //ADD(7) sp plus immediate
    case Op::add7: {
      rb = (inst >> 0) & 0x7F;
      rb <<= 2;
      doDiss(statusMsg, "add SP,#0x{:02x}\n", rb);
      ra = read_register(13);
      rc = ra + rb;
      write_register<COUNT>(13, rc);
      return 0;
    }

    //AND
    case Op::and_: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "ands r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra & rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //ASR(1) two register immediate
    case Op::asr1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss(statusMsg, "asrs r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = read_register(rm);
      if(rb == 0)
      {
        if(rc & 0x80000000)
        {
          cFlag = 1;
          rc = ~0U;
        }
        else
        {
          cFlag = 0;
          rc = 0;
        }
      }
      else
      {
        cFlag = rc & (1 << (rb-1));
        ra = rc & 0x80000000;
        rc >>= rb;
        if(ra) //asr, sign is shifted in
          rc |= (~0U) << (32-rb);
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //ASR(2) two register
    case Op::asr2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss(statusMsg, "asrs r{},r{}\n", rd, rs);
      rc = read_register(rd);
      rb = read_register(rs);
      rb &= 0xFF;
      if(rb == 0)
      {
      }
      else if(rb < 32)
      {
        cFlag = rc & (1 << (rb-1));
        ra = rc & 0x80000000;
        rc >>= rb;
        if(ra) //asr, sign is shifted in
        {
          rc |= (~0U) << (32-rb);
        }
      }
      else
      {
        if(rc & 0x80000000)
        {
          cFlag = 1;
          rc = (~0U);
        }
        else
        {
          cFlag = 0;
          rc = 0;
        }
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      incICycles<COUNT>();
      return 0;
    }

    //B(1) conditional branch variants:
    // (beq, bne, bcs, bcc, bmi, bpl, bvs, bvc, bhi, bls, bge, blt, bgt, ble)
    case Op::beq: {
      thumbStat(_stats.branches);
      if(!znFlags)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bne: {
      thumbStat(_stats.branches);
      if(znFlags)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bcs: {
      thumbStat(_stats.branches);
      if(cFlag)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bcc: {
      thumbStat(_stats.branches);
      if(!cFlag)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bmi: {
      thumbStat(_stats.branches);
      if(znFlags & 0x80000000)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bpl: {
      thumbStat(_stats.branches);
      if(!(znFlags & 0x80000000))
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bvs: {
      thumbStat(_stats.branches);
      if(vFlag)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bvc: {
      thumbStat(_stats.branches);
      if(!vFlag)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bhi: {
      thumbStat(_stats.branches);
      if(cFlag && znFlags)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bls: {
      thumbStat(_stats.branches);
      if(!znFlags || !cFlag)
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bge: {
      thumbStat(_stats.branches);
      if(((znFlags & 0x80000000) && vFlag) ||
         ((!(znFlags & 0x80000000)) && !vFlag))
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::blt: {
      thumbStat(_stats.branches);
      if((!(znFlags & 0x80000000) && vFlag) ||
         ( (znFlags & 0x80000000) && !vFlag))
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::bgt: {
      thumbStat(_stats.branches);
      if(znFlags &&
         (((znFlags & 0x80000000) && vFlag) ||
          ((!(znFlags & 0x80000000)) && !vFlag)))
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    case Op::ble: {
      thumbStat(_stats.branches);
      if(!znFlags ||
         (!(znFlags & 0x80000000) && vFlag) ||
         ( (znFlags & 0x80000000) && !vFlag))
        write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    //B(2) unconditional branch
    case Op::b2: {
      thumbStat(_stats.branches);
      write_register<COUNT>(15, decodedParam[decodedParamIdx]);
      return 0;
    }

    //BIC
    case Op::bic: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "bics r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra & (~rb);
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //BKPT
    case Op::bkpt: {
      rb = (inst >> 0) & 0xFF;
      statusMsg << "bkpt 0x" << Base::HEX2 << rb << '\n';
      return 1;
    }

    //BL/BLX(1) variants
    // (bl, blx_thumb, blx_arm)
    case Op::bl: {
      // branch to label
      doDiss(statusMsg, "\n");
      rb = inst & ((1U << 11U) - 1U);
      if(rb & 1U << 10U) rb |= (~((1U << 11U) - 1U)); //sign extend
      rb <<= 12;
      rb += pc;
      write_register<COUNT>(14, rb);
      return 0;
    }

    case Op::blx_thumb: {
      // branch to label, switch to thumb
      rb = read_register(14);
      rb += (inst & ((1U << 11U) - 1U)) << 1U;
      rb += 2;
      doDiss(statusMsg, "bl 0x{:08x}\n", (rb-3));
      write_register<COUNT>(14, (pc-2) | 1);
      write_register<COUNT>(15, rb);
      return 0;
    }

    case Op::blx_arm: {
      // branch to label, switch to arm
      //fprintf(stderr,"cannot branch to arm 0x%08X 0x%04X\n",pc,inst);
      // fxq: this should exit the code without having to detect it
      // TJ: seems to be not used
      rb = read_register(14);
      rb += (inst & ((1U << 11U) - 1U)) << 1U;
      rb &= 0xFFFFFFFC;
      rb += 2;
      doDiss(statusMsg, "bl 0x{:08x}\n", (rb-3));
      write_register<COUNT>(14, (pc-2) | 1);
      write_register<COUNT>(15, rb);
      return 0;
    }

    //BLX(2)
    case Op::blx2: {
      rm = (inst >> 3) & 0xF;
      doDiss(statusMsg, "blx r{}\n", rm);
      rc = read_register(rm);
      //fprintf(stderr,"blx r%u 0x%X 0x%X\n",rm,rc,pc);
      rc += 2;
      if(rc & 1)
      {
        write_register<COUNT>(14, (pc-2) | 1);
        write_register<COUNT>(15, rc);
        return 0;
      }
      else
      {
        //fprintf(stderr,"cannot branch to arm 0x%08X 0x%04X\n",pc,inst);
        // fxq: this could serve as exit code
        return 1;
      }
    }

    //BX
    case Op::bx: {
      rm = (inst >> 3) & 0xF;
      doDiss(statusMsg, "bx r{}\n", rm);
      rc = read_register(rm);
      rc += 2;
      //fprintf(stderr,"bx r%u 0x%X 0x%X\n",rm,rc,pc);
      if(rc & 1)
      {
        // branch to odd address denotes 16 bit ARM code
        rc &= ~1;
        write_register<COUNT>(15, rc);
        return 0;
      }
      else
      {
        // branch to even address denotes 32 bit ARM code, which this core
        // cannot execute.  Hand it off to the bus delegate (the owning
        // cartridge), which emulates its own driver routines; it returns true
        // if it did so (execution resumes after the call) or false to stop.
        if(myBus && myBus->armBranch(pc, *this))
        {
          rc = read_register(14); // lr
          rc += 2;
          write_register<COUNT>(15, rc);
          return 0;
        }
        return 1;
      }
    }

    //CMN
    case Op::cmn: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "cmns r{},r{}\n", rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra + rb;
      znFlags = rc;
      do_cvflag(ra, rb, 0);
      return 0;
    }

    //CMP(1) compare immediate
    case Op::cmp1: {
      rb = (inst >> 0) & 0xFF;
      rn = (inst >> 8) & 0x07;
      doDiss(statusMsg, "cmp r{},#0x{:02x}\n", rn, rb);
      ra = read_register(rn);
      rc = ra - rb;
      //fprintf(stderr,"0x%08X 0x%08X\n",ra,rb);
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //CMP(2) compare register
    case Op::cmp2: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "cmps r{},r{}\n", rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra - rb;
      //fprintf(stderr,"0x%08X 0x%08X\n",ra,rb);
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //CMP(3) compare high register
    case Op::cmp3: {
      if(((inst >> 6) & 3) == 0x0)
      {
        //UNPREDICTABLE
      }
      rn = (inst >> 0) & 0x7;
      rn |= (inst >> 4) & 0x8;
      if(rn == 0xF)
      {
        //UNPREDICTABLE
      }
      rm = (inst >> 3) & 0xF;
      doDiss(statusMsg, "cmps r{},r{}\n", rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra - rb;
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //CPS
    case Op::cps: {
      doDiss(statusMsg, "cps TODO\n");
      return 1;
    }

    //CPY copy high register
    case Op::cpy: {
      //same as mov except you can use both low registers
      //going to let mov handle high registers
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "cpy r{},r{}\n", rd, rm);
      rc = read_register(rm);
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //EOR
    case Op::eor: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "eors r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra ^ rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //LDMIA
    case Op::ldmia: {
      rn = (inst >> 8) & 0x7;
    #ifdef THUMB_DISS
      statusMsg << "ldmia r" << std::dec << rn << "!,{";
      for(ra=0,rb=0x01,rc=0;rb;rb=(rb<<1)&0xFF,++ra)
      {
        if(inst&rb)
        {
          if(rc) statusMsg << ",";
          statusMsg << "r" << std::dec << ra;
          rc++;
        }
      }
      statusMsg << "}\n";
    #endif
      bool first = true;

      sp = read_register(rn);
      for(ra = 0, rb = 0x01; rb; rb = (rb << 1) & 0xFF, ++ra)
      {
        if(inst & rb)
        {
          write_register<COUNT>(ra, read32(sp));
          if(first)
          {
            incNCycles<COUNT>(sp, AccessType::data);
            first = false;
          }
          else
          {
            incSCycles<COUNT>(sp, AccessType::data);
          }
          sp += 4;
        }
      }
      incICycles<COUNT>(); // Note: destination PC not possible, see pop instead
      //there is a write back exception.
      if((inst & (1 << rn)) == 0)
        write_register<COUNT>(rn, sp);
      return 0;
    }

    //LDR(1) two register immediate
    case Op::ldr1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 2;
      doDiss(statusMsg, "ldr r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc = read32(rb);
      write_register<COUNT>(rd, rc);
      incLdrCycles(rb);
      return 0;
    }

    //LDR(2) three register
    case Op::ldr2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "ldr r{},[r{},r]\n", rd, rn);
      rb = read_register(rn) + read_register(rm);
      rc = read32(rb);
      write_register<COUNT>(rd, rc);
      incLdrCycles(rb);
      return 0;
    }

    //LDR(3)
    case Op::ldr3: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss(statusMsg, "ldr r{},[PC+#0x{:02x}] ", rd, rb);
      ra = read_register(15);
      ra &= ~3;
      rb += ra;
      doDiss(statusMsg, ";@ 0x{:02x}\n", rb);
      rc = read32(rb);
      write_register<COUNT>(rd, rc);
      incLdrCycles(rb);
      return 0;
    }

    //LDR(4)
    case Op::ldr4: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss(statusMsg, "ldr r{},[SP+#0x{:02x}]\n", rd, rb);
      ra = read_register(13);
      //ra&=~3;
      rb += ra;
      rc = read32(rb);
      write_register<COUNT>(rd, rc);
      incLdrCycles(rb);
      return 0;
    }

    //LDRB(1)
    case Op::ldrb1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss(statusMsg, "ldrb r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      else
      {
      }
      write_register<COUNT>(rd, rc & 0xFF);
      incLdrbCycles(rb);
      return 0;
    }

    //LDRB(2)
    case Op::ldrb2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "ldrb r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      write_register<COUNT>(rd, rc & 0xFF);
      incLdrbCycles(rb);
      return 0;
    }

    //LDRH(1)
    case Op::ldrh1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 1;
      doDiss(statusMsg, "ldrh r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc = read16(rb);
      write_register<COUNT>(rd, rc & 0xFFFF);
      incLdrCycles(rb);
      return 0;
    }

    //LDRH(2)
    case Op::ldrh2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "ldrh r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read16(rb);
      write_register<COUNT>(rd, rc & 0xFFFF);
      incLdrCycles(rb);
      return 0;
    }

    //LDRSB
    case Op::ldrsb: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "ldrsb r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      rc &= 0xFF;
      if(rc & 0x80)
        rc |= ((~0U) << 8);
      write_register<COUNT>(rd, rc);
      incLdrbCycles(rb);
      return 0;
    }

    //LDRSH
    case Op::ldrsh: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "ldrsh r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read16(rb);
      rc &= 0xFFFF;
      if(rc & 0x8000)
        rc |= ((~0U) << 16);
      write_register<COUNT>(rd, rc);
      incLdrCycles(rb);
      return 0;
    }

    //LSL(1)
    case Op::lsl1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss(statusMsg, "lsls r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = read_register(rm);
      if(rb == 0)
      {
        //if immed_5 == 0
        //C unaffected
        //result not shifted
      }
      else
      {
        //else immed_5 > 0
        cFlag = rc & (1 << (32-rb));
        rc <<= rb;
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //LSL(2) two register
    case Op::lsl2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss(statusMsg, "lsls r{},r{}\n", rd, rs);
      rc = read_register(rd);
      rb = read_register(rs);
      rb &= 0xFF;
      if(rb == 0)
      {
      }
      else if(rb < 32)
      {
        cFlag = rc & (1 << (32-rb));
        rc <<= rb;
      }
      else if(rb == 32)
      {
        cFlag = rc & 1;
        rc = 0;
      }
      else
      {
        cFlag = 0;
        rc = 0;
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      incICycles<COUNT>();
      return 0;
    }

    //LSR(1) two register immediate
    case Op::lsr1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss(statusMsg, "lsrs r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = read_register(rm);
      if(rb == 0)
      {
        cFlag = rc & 0x80000000;
        rc = 0;
      }
      else
      {
        cFlag = rc & (1 << (rb-1));
        rc >>= rb;
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //LSR(2) two register
    case Op::lsr2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss(statusMsg, "lsrs r{},r{}\n", rd, rs);
      rc = read_register(rd);
      rb = read_register(rs);
      rb &= 0xFF;
      if(rb == 0)
      {
      }
      else if(rb < 32)
      {
        cFlag = rc & (1 << (rb-1));
        rc >>= rb;
      }
      else if(rb == 32)
      {
        cFlag = rc & 0x80000000;
        rc = 0;
      }
      else
      {
        cFlag = 0;
        rc = 0;
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      incICycles<COUNT>();
      return 0;
    }

    //MOV(1) immediate
    case Op::mov1: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      doDiss(statusMsg, "movs r{},#0x{:02x}\n", rd, rb);
      write_register<COUNT>(rd, rb);
      znFlags = rb;
      return 0;
    }

    //MOV(2) two low registers
    case Op::mov2: {
      rd = (inst >> 0) & 7;
      rn = (inst >> 3) & 7;
      doDiss(statusMsg, "movs r{},r{}\n", rd, rn);
      rc = read_register(rn);
      //fprintf(stderr,"0x%08X\n",rc);
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      cFlag = 0;
      vFlag = 0;
      return 0;
    }

    //MOV(3)
    case Op::mov3: {
      rd  = (inst >> 0) & 0x7;
      rd |= (inst >> 4) & 0x8;
      rm  = (inst >> 3) & 0xF;
      doDiss(statusMsg, "mov r{},r{}\n", rd, rm);
      rc = read_register(rm);
      if((rd == 14) && (rm == 15))
      {
        //printf("mov lr,pc warning 0x%08X\n",pc-2);
        //rc|=1;
      }
      if(rd == 15)
      {
        //rc &= ~1; //write_register may do this as well
        rc += 2;  //The program counter is special
      }
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //MUL
    case Op::mul: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "muls r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
    #ifdef DEBUGGER_SUPPORT
      // The number of internal cycles depends on the original Rd value
      // (measured on LPC2103 hardware)
      if((ra & 0xffffff00) == 0 || (ra & 0xffffff00) == 0xffffff00)       // -2^8 <= ra < 2^8
      {
        incICycles<COUNT>();
      }
      else if((ra & 0xffff0000) == 0 || (ra & 0xffff0000) == 0xffff0000)  // -2^16 <= ra < 2^16
      {
        incICycles<COUNT>(2);
      }
      else if((ra & 0xff000000) == 0 || (ra & 0xff000000) == 0xff000000)  // -2^24 <= ra < 2^24
      {
        incICycles<COUNT>(3);
      }
      else
      {
        incICycles<COUNT>(4);
      }
    #endif
      rc = ra * rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //MVN
    case Op::mvn: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "mvns r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = (~ra);
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //NEG
    case Op::neg: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "negs r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = 0 - ra;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(0, ~ra, 1);
      return 0;
    }

    //ORR
    case Op::orr: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "orrs r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra | rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      return 0;
    }

    //POP
    case Op::pop: {
    #ifdef THUMB_DISS
      statusMsg << "pop {";
      for(ra=0,rb=0x01,rc=0;rb;rb=(rb<<1)&0xFF,++ra)
      {
        if(inst&rb)
        {
          if(rc) statusMsg << ",";
          statusMsg << "r" << std::dec << ra;
          rc++;
        }
      }
      if(inst&0x100)
      {
        if(rc) statusMsg << ",";
        statusMsg << "pc";
      }
      statusMsg << "}\n";
    #endif
      bool first = true;

      sp = read_register(13);
      for(ra = 0, rb = 0x01; rb; rb = (rb << 1) & 0xFF, ++ra)
      {
        if(inst & rb)
        {
          write_register<COUNT>(ra, read32(sp));
          if(first)
          {
            incNCycles<COUNT>(sp, AccessType::data);
            first = false;
          }
          else
          {
            incSCycles<COUNT>(sp, AccessType::data);
          }
          sp += 4;
        }
      }
      incICycles<COUNT>(); // load writeback (copied from ldmia)
      if(inst & 0x100)
      {
        rc = read32(sp);
        if(first)
        {
          incNCycles<COUNT>(sp, AccessType::data);
        }
        else
        {
          incSCycles<COUNT>(sp, AccessType::data);
        }
        rc += 2;
        write_register<COUNT>(15, rc);
        sp += 4;
      }
      write_register<COUNT>(13, sp);
      return 0;
    }

    //PUSH
    case Op::push: {
    #ifdef THUMB_DISS
      statusMsg << "push {";
      for(ra=0,rb=0x01,rc=0;rb;rb=(rb<<1)&0xFF,++ra)
      {
        if(inst&rb)
        {
          if(rc) statusMsg << ",";
          statusMsg << "r" << std::dec << ra;
          rc++;
        }
      }
      if(inst&0x100)
      {
        if(rc) statusMsg << ",";
        statusMsg << "lr";
      }
      statusMsg << "}\n";
    #endif

      sp = read_register(13);
      //fprintf(stderr,"sp 0x%08X\n",sp);
      for(ra = 0, rb = 0x01, rc = 0; rb; rb = (rb << 1) & 0xFF, ++ra)
      {
        if(inst & rb)
        {
          ++rc;
        }
      }
      if(inst & 0x100) ++rc;
      rc <<= 2;
      sp -= rc;
      bool first = true;

      rd = sp;
      for(ra = 0, rb = 0x01; rb; rb = (rb << 1) & 0xFF, ++ra)
      {
        if(inst & rb)
        {
          write32(rd, read_register(ra));
          if(first)
          {
            incNCycles<COUNT>(rd, AccessType::data);
            first = false;
          }
          else
          {
            incSCycles<COUNT>(rd, AccessType::data);
          }
          rd += 4;
        }
      }
      if(inst & 0x100)
      {
        rc = read_register(14);
        write32(rd, rc);
        if(first)
        {
          incNCycles<COUNT>(rd, AccessType::data);
        }
        else
        {
          incSCycles<COUNT>(rd, AccessType::data);
        }
        if((rc & 1) == 0)
        {
          // FIXME fprintf(stderr,"push {lr} with an ARM address pc 0x%08X popped 0x%08X\n",pc,rc);
        }
      }
      write_register<COUNT>(13, sp);
      fetchTypeN<COUNT>(); // ??? (copied from stmia)
      return 0;
    }

    //REV
    case Op::rev: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss(statusMsg, "rev r{},r{}\n", rd, rn);
      ra = read_register(rn);
      rc  = ((ra >>  0) & 0xFF) << 24;
      rc |= ((ra >>  8) & 0xFF) << 16;
      rc |= ((ra >> 16) & 0xFF) <<  8;
      rc |= ((ra >> 24) & 0xFF) <<  0;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //REV16
    case Op::rev16: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss(statusMsg, "rev16 r{},r{}\n", rd, rn);
      ra = read_register(rn);
      rc  = ((ra >>  0) & 0xFF) <<  8;
      rc |= ((ra >>  8) & 0xFF) <<  0;
      rc |= ((ra >> 16) & 0xFF) << 24;
      rc |= ((ra >> 24) & 0xFF) << 16;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //REVSH
    case Op::revsh: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss(statusMsg, "revsh r{},r{}\n", rd, rn);
      ra = read_register(rn);
      rc  = ((ra >> 0) & 0xFF) << 8;
      rc |= ((ra >> 8) & 0xFF) << 0;
      if(rc & 0x8000) rc |= 0xFFFF0000;
      else            rc &= 0x0000FFFF;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //ROR
    case Op::ror: {
      rd = (inst >> 0) & 0x7;
      rs = (inst >> 3) & 0x7;
      doDiss(statusMsg, "rors r{},r{}\n", rd, rs);
      rc = read_register(rd);
      ra = read_register(rs);
      ra &= 0xFF;
      if(ra == 0)
      {
      }
      else
      {
        ra &= 0x1F;
        if(ra == 0)
        {
          cFlag = rc & 0x80000000;
        }
        else
        {
          cFlag = rc & (1 << (ra-1));
          rb = rc << (32-ra);
          rc >>= ra;
          rc |= rb;
        }
      }
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      incICycles<COUNT>();
      return 0;
    }

    //SBC
    case Op::sbc: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "sbc r{},r{}\n", rd, rm);
      ra = read_register(rd);
      rb = read_register(rm);
      rc = ra - rb;
      if(!cFlag) --rc;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      if(cFlag) do_cvflag(ra, ~rb, 1);
      else      do_cvflag(ra, ~rb, 0);
      return 0;
    }

    //SETEND
    case Op::setend: {
      statusMsg << "setend not implemented\n";
      return 1;
    }

    //STMIA
    case Op::stmia: {
      rn = (inst >> 8) & 0x7;
    #ifdef THUMB_DISS
      statusMsg << "stmia r" << std::dec << rn << "!,{";
      for(ra=0,rb=0x01,rc=0;rb;rb=(rb<<1)&0xFF,++ra)
      {
        if(inst & rb)
        {
          if(rc) statusMsg << ",";
          statusMsg << "r" << std::dec << ra;
          rc++;
        }
      }
      statusMsg << "}\n";
    #endif
      bool first = true;

      sp = read_register(rn);
      for(ra = 0, rb = 0x01; rb; rb = (rb << 1) & 0xFF, ++ra)
      {
        if(inst & rb)
        {
          write32(sp, read_register(ra));
          if(first)
          {
            incNCycles<COUNT>(sp, AccessType::data);
            first = false;
          }
          else
          {
            incSCycles<COUNT>(sp, AccessType::data);
          }
          sp += 4;
        }
      }
      write_register<COUNT>(rn, sp);
      fetchTypeN<COUNT>();
      return 0;
    }

    //STR(1)
    case Op::str1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 2;
      doDiss(statusMsg, "str r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc = read_register(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return 0;
    }

    //STR(2)
    case Op::str2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "str r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read_register(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return 0;
    }

    //STR(3)
    case Op::str3: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss(statusMsg, "str r{},[SP,#0x{:02x}]\n", rd, rb);
      rb = read_register(13) + rb;
      //fprintf(stderr,"0x%08X\n",rb);
      rc = read_register(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return 0;
    }

    //STRB(1)
    case Op::strb1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss(statusMsg, "strb r{},[r{},#0x{:08x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc = read_register(rd);
      ra = read16(rb & (~1U));
      if(rb & 1)
      {
        ra &= 0x00FF;
        ra |= rc << 8;
      }
      else
      {
        ra &= 0xFF00;
        ra |= rc & 0x00FF;
      }
      write16(rb & (~1U), ra & 0xFFFF);
      incStrbCycles<COUNT>(rb);
      return 0;
    }

    //STRB(2)
    case Op::strb2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "strb r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read_register(rd);
      ra = read16(rb & (~1U));
      if(rb & 1)
      {
        ra &= 0x00FF;
        ra |= rc << 8;
      }
      else
      {
        ra &= 0xFF00;
        ra |= rc & 0x00FF;
      }
      write16(rb & (~1U), ra & 0xFFFF);
      incStrbCycles<COUNT>(rb);
      return 0;
    }

    //STRH(1)
    case Op::strh1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 1;
      doDiss(statusMsg, "strh r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = read_register(rn) + rb;
      rc=  read_register(rd);
      write16(rb, rc & 0xFFFF);
      incStrCycles<COUNT>(rb);
      return 0;
    }

    //STRH(2)
    case Op::strh2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "strh r{},[r{},r{}]\n", rd, rn, rm);
      rb = read_register(rn) + read_register(rm);
      rc = read_register(rd);
      write16(rb, rc & 0xFFFF);
      incStrCycles<COUNT>(rb);
      return 0;
    }

    //SUB(1)
    case Op::sub1: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rb = (inst >> 6) & 0x7;
      doDiss(statusMsg, "subs r{},r{},#0x{:02x}\n", rd, rn, rb);
      ra = read_register(rn);
      rc = ra - rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //SUB(2)
    case Op::sub2: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      doDiss(statusMsg, "subs r{},#0x{:02x}\n", rd, rb);
      ra = read_register(rd);
      rc = ra - rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //SUB(3)
    case Op::sub3: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss(statusMsg, "subs r{},r{},r{}\n", rd, rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra - rb;
      write_register<COUNT>(rd, rc);
      znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return 0;
    }

    //SUB(4)
    case Op::sub4: {
      rb = inst & 0x7F;
      rb <<= 2;
      doDiss(statusMsg, "sub SP,#0x{:02x}\n", rb);
      ra = read_register(13);
      ra -= rb;
      write_register<COUNT>(13, ra);
      return 0;
    }

    //SWI
    case Op::swi: { // never used
//      rb = inst & 0xFF;  // NOLINT(clang-analyzer-deadcode.DeadStores)
//      doDiss(statusMsg, "swi 0x{:02x}\n", rb);
//
//      if(rb == 0xCC)
//      {
//        write_register<COUNT>(0, cpsr);
//        return 0;
//      }
//      else
//      {
//#if defined(THUMB_DISS)
//        statusMsg << "\n\nswi 0x" << Base::HEX2 << rb << '\n';
//#endif
          return 1;
//      }
    }

    //SXTB
    case Op::sxtb: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "sxtb r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = ra & 0xFF;
      if(rc & 0x80)
        rc |= (~0U) << 8;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //SXTH
    case Op::sxth: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "sxth r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = ra & 0xFFFF;
      if(rc & 0x8000)
        rc |= (~0U) << 16;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //TST
    case Op::tst: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "tst r{},r{}\n", rn, rm);
      ra = read_register(rn);
      rb = read_register(rm);
      rc = ra & rb;
      znFlags = rc;
      return 0;
    }

    //UXTB
    case Op::uxtb: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "uxtb r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = ra & 0xFF;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    //UXTH
    case Op::uxth: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss(statusMsg, "uxth r{},r{}\n", rd, rm);
      ra = read_register(rm);
      rc = ra & 0xFFFF;
      write_register<COUNT>(rd, rc);
      return 0;
    }

    // Silence compiler
    case Op::numOps:
      break;

    case Op::invalid:
    default:
      break;
  }

  statusMsg << "invalid instruction " << Base::HEX8 << pc << " "
            << Base::HEX4 << inst << '\n';
  return 1;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Thumbulator::reset()
{
  reg_norm.fill(0);

  reg_norm[13] = cStack;              // SP
  reg_norm[14] = cBase;               // LR
  reg_norm[15] = (cStart + 2) & ~1U;  // PC (+2 for pipeline, always even)

  znFlags = cFlag = vFlag = 0;
  handler_mode = false;

  systick_ctrl = 0x00000004;
  systick_reload = 0x00000000;
  systick_count = 0x00000000;
  systick_calibrate = 0x00ABCDEF;

  // fxq: don't care about below so much (maybe to guess timing???)
  _stats.instructions = 0;
  statusMsg.str("");
#ifdef THUMB_STATS
  _stats.reads = _stats.writes
    = _stats.nCycles = _stats.sCycles = _stats.iCycles
    = _stats.branches = _stats.taken
    = _stats.mamPrefetchHits = _stats.mamPrefetchMisses
    = _stats.mamBranchHits = _stats.mamBranchMisses
    = _stats.mamDataHits = _stats.mamDataMisses = 0;
#endif
#ifdef THUMB_CYCLE_COUNT
  _totalCycles = 0;
  _nextFetchN = _fetchOpen = _fetchBX = false;
  _branchLine = _prefetchLine = _dataLine = _flashLine = NO_LINE;
#endif
#ifdef COUNT_OPS
  //memset(opCount, 0, sizeof(opCount));
#endif
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::ChipPropsType Thumbulator::setChipType(ChipType type)
{
  if(type == ChipType::AUTO)
  {
    if(_chipType != ChipType::AUTO)
      type = _chipType;
    else if(searchPattern(0x3016E5C0, 3)) // alternate bus location (standard = 0x3015E5C0)
      type = ChipType::LPC213x;
    else if(romSize <= 0x8000)            // LPC2104.. is always > 32K
      type = ChipType::LPC2101;
    else if(searchPattern(0x1026E3A0))    // 70 MHz pattern (60 MHZ = 0x1025E3A0)
      type = ChipType::LPC2104_OC;
    else
      type = ChipType::LPC2104;
  }

  ChipPropsType props = ChipProps[U32(type)];

  // The driver sets the Flash timing at startup (confirmed on hardware)
  if(const uInt32 cycles = driverFlashCycles(); cycles > 0)
    props.flashCycles = cycles;

  _chipType = type;
  _chipMHz = props.MHz;
#ifdef THUMB_CYCLE_COUNT
  _flashCycles = props.flashCycles;
  _flashBanks = props.flashBanks;
#endif

  setConsoleTiming(_consoleTiming);

  return props;
}

#ifdef THUMB_CYCLE_COUNT
// Notes:
// For exact cylce counting we have to
// - emulate the LPC21xx prefetch, branch and data buffers
// - differentiate between S and N cycles
// - simulation the pipeline (including stalls)

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
/*
  This simulates the MAM of the LPC2101_02_03. It has three 128-bits buffers:
  - prefetch buffer
  - branch trail buffer
  - data buffer

  Instruction prefetches are checking the prefetch and the branch trail buffer.
  - If a prefetch cannot be found in the two buffers a new line of 128 bits is read from memory
    and put into the prefetch buffer. This causes wait states.
  - If a branch target cannot be found in the two buffers a new line of 128 bits is read from
    memory and put into the branch trail buffer. This causes wait states.

  Data access is only checking and updating the data buffer.

  The function returns true in case of a buffer hit.
*/
void Thumbulator::startFetch(uInt32 addr)
{
  finishFetch();
  _fetchAddr = addr;
  _fetchOpen = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::finishFetch(bool discarded)
{
  if(!_fetchOpen)
    return;

  _fetchOpen = false;
  if(_nextFetchN)
  {
    _nextFetchN = false;
    fetchN(_fetchAddr, false);
  }
  else
    fetchS(_fetchAddr, discarded);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Thumbulator::fetchUnbuffered(uInt32 addr)
{
  if((addr & 0xC0000000) || mamcr == MamModeType::modeX)
    ++_totalCycles;
  else if(mamcr == MamModeType::mode0)
    _totalCycles += _flashCycles;
  else
    return false;

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::fetchN(uInt32 addr, bool isBranch)
{
  if(fetchUnbuffered(addr))
    return;

  const uInt32 line = addr >> FLASH_LINE_BITS;

  if(line == _branchLine || line == _prefetchLine)
  {
    // Partially enabled, the MAM mimics the timing of a Flash read
    thumbStat(_stats.mamBranchHits);
    _totalCycles += mamcr == MamModeType::mode2 ? 1 : _flashCycles;
  }
  else if(line == _flashLine)
  {
    // A branch only waits for the rest of a running prefetch
    const bool isRunning = isBranch && _flashReady > _totalCycles;

    thumbStat(_stats.mamBranchHits);
    captureLine(line, isRunning || mamcr == MamModeType::mode2 ? 1 : _flashCycles);
  }
  else
    readLine(line);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::fetchS(uInt32 addr, bool discarded)
{
  if(fetchUnbuffered(addr))
    return;

  const uInt32 line = addr >> FLASH_LINE_BITS;

  if(line == _branchLine || line == _prefetchLine)
  {
    thumbStat(_stats.mamPrefetchHits);
    ++_totalCycles;
    // Entering a buffered line starts the next prefetch
    if(_flashLine == NO_LINE && (addr & ((1U << FLASH_LINE_BITS) - 1)) == 0)
      startPrefetch(line + 1, _totalCycles);
  }
  else if(discarded && (line == _flashLine ? mamcr == MamModeType::mode1
                                           : _fetchBX && _flashLine == NO_LINE))
    // Partially enabled, unconditional branches do not wait for the prefetched
    // line; BX also does not wait if there is none (measured on hardware)
    ++_totalCycles;
  else if(line == _flashLine && _flashReady != _totalCycles + prefetchCycles())
  {
    thumbStat(_stats.mamPrefetchHits);
    captureLine(line, 1);
  }
  else
    // Not prefetched, or the prefetch would only start now
    readLine(line);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::accessData(uInt32 addr)
{
  if((addr & 0xF0000000) == 0xE0000000)
    _totalCycles += PERIPHERAL_CYCLES;
  else if(!fetchUnbuffered(addr))
  {
    const uInt32 line = addr >> FLASH_LINE_BITS;

    if(line == _dataLine)
    {
      thumbStat(_stats.mamDataHits);
      _totalCycles += mamcr == MamModeType::mode2 ? 1 : _flashCycles;
    }
    else
    {
      // Reading the Flash discards the prefetched line
      thumbStat(_stats.mamDataMisses);
      _totalCycles += _flashCycles;
      _dataLine = line;
      _flashLine = NO_LINE;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::readLine(uInt32 line)
{
  thumbStat(_stats.mamPrefetchMisses);
  _totalCycles += _flashCycles;
  _branchLine = line;
  startPrefetch(line + 1, _totalCycles);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::captureLine(uInt32 line, uInt32 minCycles)
{
  const uInt32 flashFree = std::max(_totalCycles, _flashReady);

  _totalCycles = std::max(_totalCycles + minCycles, _flashReady);
  _prefetchLine = line;
  startPrefetch(line + 1, flashFree);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::startPrefetch(uInt32 line, uInt32 cycle)
{
  if(line == _branchLine || line == _prefetchLine)
    _flashLine = NO_LINE;
  else
  {
    _flashLine = line;
    _flashReady = cycle + prefetchCycles();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doSCycles(uInt32 addr, AccessType accessType)
{
  thumbStat(_stats.sCycles);
  finishFetch();
  if(accessType == AccessType::branch)
    fetchS(addr);
  else
    accessData(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doNCycles(uInt32 addr, AccessType accessType)
{
  thumbStat(_stats.nCycles);
  finishFetch(accessType == AccessType::branch);
  if(accessType == AccessType::branch)
    fetchN(addr, true);
  else
    accessData(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doICycles(uInt32 m)
{
  thumbStat(_stats.iCycles);
  finishFetch();
  _totalCycles += m;
}

#endif  // THUMB_CYCLE_COUNT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Thumbulator::searchPattern(uInt32 pattern, uInt32 repeats) const
{
  // Note: The pattern is defined in 1-0-3-2 byte order!
  const uInt16 patternLo = pattern >> 16;
  const uInt16 patternHi = pattern & 0xffff;
  uInt32 count = 0;

  // The pattern is always aligned to 4
  for(uInt32 i = 0; i < romSize/2 - 2; i += 2)
  {
    if(rom[i] == patternLo && rom[i + 1] == patternHi && ++count == repeats)
      return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::driverFlashCycles() const
{
  // All drivers set up the MAM with the same instructions, in any registers:
  //   mov ra, #<cycles>; str ra, [rb, #4]; mov rc, #2; str rc, [rb]
  const uInt32 driverSize = std::min(romSize, U32(2_KB)) / 2;
  const auto word = [this](uInt32 i) {
    return U32(CONV_RAMROM(rom[i])) | (U32(CONV_RAMROM(rom[i + 1])) << 16);
  };

  for(uInt32 i = 0; i + 8 <= driverSize; i += 2)
    if((word(i)     & 0xFFFF0FF8) == 0xE3A00000 &&
       (word(i + 2) & 0xFFF00FFF) == 0xE5800004 &&
       (word(i + 4) & 0xFFFF0FFF) == 0xE3A00002 &&
       (word(i + 6) & 0xFFF00FFF) == 0xE5800000)
      return word(i) & 0x7;

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::MamModeType Thumbulator::driverMamMode() const
{
  // CDF drivers set the mode right before they call the C code at 0x800:
  //   mov r3, #<mode>; str r3, [r2]; mov lr, pc; mov pc, #0x800
  static constexpr std::array<uInt16, 8> pattern = {
    0x3000, 0xE3A0, 0x3000, 0xE582, 0xE00F, 0xE1A0, 0xFB02, 0xE3A0
  };
  const uInt32 driverSize = std::min(romSize, U32(2_KB)) / 2;

  for(uInt32 i = 0; i + pattern.size() <= driverSize; i += 2)
  {
    const uInt16 mode = CONV_RAMROM(rom[i]) & 0x3;
    bool found = (CONV_RAMROM(rom[i]) & ~0x3) == pattern[0];

    for(uInt32 j = 1; found && j < pattern.size(); ++j)
      found = CONV_RAMROM(rom[i + j]) == pattern[j];
    if(found)
      return static_cast<MamModeType>(mode);
  }
  // All other drivers fully enable the MAM at startup
  return MamModeType::mode2;
}
// NOLINTEND(bugprone-signed-bitwise)
